// SPDX-License-Identifier: GPL-2.0
/*
 * Clocks for Axera's driver objects. tests/osal_clk.sh runs this file on the computer.
 * kernel/6.18 and kernel/7.3 have the same file.
 */

#include <linux/atomic.h>
#include <linux/clk.h>
#include <linux/clk-provider.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/irqdesc.h>
#include <linux/jiffies.h>
#include <linux/ktime.h>
#include <linux/list.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/platform_device.h>
#include <linux/preempt.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/workqueue.h>

/*
 * A block must keep its clock until the handler has answered its interrupt. ax_venc does not
 * wait for that: at the end of its probe it starts a command and stops the clock about
 * 300 us later. When the processor that takes the interrupt has interrupts off for longer
 * (one line to the serial console takes 8 ms), the handler finds the block stopped, reads
 * 0xdeadbeef from every register, cannot take the request back and is called without end.
 * So remember whose clock it is, and let the interrupts of that device come to rest before
 * the clock stops. When they do not within 100 ms, the clock stays on and the caller goes on;
 * a work stops the clock once they have. A caller that cannot sleep leaves all of it to that
 * work: finding the interrupts of a device and stopping a clock both take a mutex. A kernel
 * that does not count preemption cannot tell who may sleep, so there every caller does.
 *
 * The clock framework counts as before: every stop that the driver asks for is done once,
 * at once or later. "owed" are the stops that are still to be done. While there are some,
 * the clock runs although the driver has it off, and the driver is told that it is off.
 *
 * A driver gets a clock only together with this entry, so the functions below find none only
 * for NULL, which the clock framework takes for a clock that is not there.
 */
struct ax_clk_owner {
	struct list_head list;
	struct clk *clk;
	struct platform_device *pdev;
	struct delayed_work late;	/* does the stops that could not be done in time */
	spinlock_t lock;		/* for the three numbers below */
	unsigned int on;		/* what the driver has switched on and not off again */
	unsigned int owed;		/* stops that the driver asked for and nobody has done */
	unsigned int taken;		/* stops that "late" has taken from "owed" to do them */
	bool unseen;			/* a stop in "owed" came without a look at the interrupts */
	bool warned;			/* the log has a pending interrupt, and not yet its end */
};

#define AX_CLK_IRQ_WAIT_MS	100	/* for all interrupts of a device together */
#define AX_CLK_LATE_POLL_MS	20

static LIST_HEAD(ax_clk_owners);
static DEFINE_SPINLOCK(ax_clk_owners_lock);

/*
 * The counters are the module's, for the clocks of all devices, and two of those may stop on
 * two processors at once. /sys/module/ax_osal/parameters shows them.
 */
static int ax_clk_count_get(char *buffer, const struct kernel_param *kp)
{
	const atomic_t *count = kp->arg;

	return scnprintf(buffer, PAGE_SIZE, "%u\n", (unsigned int)atomic_read(count));
}

static const struct kernel_param_ops ax_clk_count_ops = {
	.get = ax_clk_count_get,
};

static atomic_t clk_irq_waits = ATOMIC_INIT(0);
module_param_cb(clk_irq_waits, &ax_clk_count_ops, &clk_irq_waits, 0444);
MODULE_PARM_DESC(clk_irq_waits, "Times a clock waited for an interrupt before it stopped");

static atomic_t clk_late_stops = ATOMIC_INIT(0);
module_param_cb(clk_late_stops, &ax_clk_count_ops, &clk_late_stops, 0444);
MODULE_PARM_DESC(clk_late_stops,
		 "Times a clock stayed on for a pending interrupt, until the interrupt was answered");

static atomic_t clk_atomic_stops = ATOMIC_INIT(0);
module_param_cb(clk_atomic_stops, &ax_clk_count_ops, &clk_atomic_stops, 0444);
MODULE_PARM_DESC(clk_atomic_stops,
		 "Times a stop was left to the work, as the caller could not sleep or might not");

static struct ax_clk_owner *ax_clk_owner_of(struct clk *clk)
{
	struct ax_clk_owner *owner, *found = NULL;
	unsigned long flags;

	spin_lock_irqsave(&ax_clk_owners_lock, flags);
	list_for_each_entry(owner, &ax_clk_owners, list) {
		if (owner->clk == clk) {
			found = owner;
			break;
		}
	}
	spin_unlock_irqrestore(&ax_clk_owners_lock, flags);
	return found;
}

/*
 * True when no interrupt of the device waits for its handler and no handler runs. With "wait"
 * the pending ones get up to AX_CLK_IRQ_WAIT_MS to be taken. A handler that runs is always
 * waited for: it reads the block's registers. The time is not taken from jiffies: the processor
 * that counts them may be the one that has interrupts off, and they jump when it goes on.
 * May sleep without "wait" too: platform_get_irq_optional() takes the mutex of the domain.
 */
static bool ax_clk_irqs_at_rest(struct platform_device *pdev, bool wait)
{
	ktime_t end = ktime_add_ms(ktime_get(), AX_CLK_IRQ_WAIT_MS);
	int i, count = platform_irq_count(pdev);
	bool pending, waited = false;

	for (i = 0; i < count; i++) {
		int irq = platform_get_irq_optional(pdev, i);

		/* Without a handler the line stays as it is. */
		if (irq <= 0 || !irq_has_action(irq))
			continue;
		while (!irq_get_irqchip_state(irq, IRQCHIP_STATE_PENDING, &pending) && pending) {
			if (!wait || ktime_after(ktime_get(), end))
				return false;
			if (!waited) {
				waited = true;
				atomic_inc(&clk_irq_waits);
			}
			usleep_range(50, 100);
		}
		synchronize_hardirq(irq);
	}
	return true;
}

/*
 * The work takes the stops that are owed when it starts, and only then looks at the
 * interrupts. A stop that the driver asks for after that belongs to a later command, whose
 * interrupt this look may be too early to see: it stays in "owed" for the next run. A driver
 * that switches the clock on meanwhile finds nothing owed and counts up in the clock framework,
 * so the stops done here cannot stop the clock under it.
 *
 * For a stop whose caller did not look at the interrupts, the look here is the first one. When
 * it finds one pending, the stop is late from now on, as it is for a caller that has waited.
 */
static void ax_clk_stop_late(struct work_struct *work)
{
	struct ax_clk_owner *owner =
		container_of(to_delayed_work(work), struct ax_clk_owner, late);
	unsigned int i, stops;
	unsigned long flags;
	bool rest, unseen, late = false, warned = false;

	spin_lock_irqsave(&owner->lock, flags);
	stops = owner->owed;
	owner->owed = 0;
	owner->taken = stops;
	unseen = owner->unseen;
	owner->unseen = false;
	if (!stops)
		owner->warned = false;	/* the driver has the clock on again */
	spin_unlock_irqrestore(&owner->lock, flags);
	if (!stops)
		return;

	rest = ax_clk_irqs_at_rest(owner->pdev, false);
	for (i = 0; rest && i < stops; i++)
		clk_disable_unprepare(owner->clk);

	spin_lock_irqsave(&owner->lock, flags);
	if (rest) {
		warned = owner->warned;
		owner->warned = false;
	} else {
		owner->owed += stops;	/* back to where the driver can take them again */
		late = unseen && !owner->warned;
		if (late)
			owner->warned = true;
	}
	owner->taken = 0;
	spin_unlock_irqrestore(&owner->lock, flags);
	if (late) {
		atomic_inc(&clk_late_stops);
		dev_warn_ratelimited(&owner->pdev->dev,
				     "an interrupt is still pending, the clock stays on for it\n");
	}
	if (!rest)
		schedule_delayed_work(&owner->late, msecs_to_jiffies(AX_CLK_LATE_POLL_MS));
	else if (warned)
		/* Not "the clock is off": the driver may have it on again by now. */
		dev_info_ratelimited(&owner->pdev->dev,
				     "the interrupt was answered, the stop that was put off is done\n");
}

static void ax_clk_forget(void *data)
{
	struct ax_clk_owner *owner = data;
	unsigned int stops;
	unsigned long flags;

	cancel_delayed_work_sync(&owner->late);
	spin_lock_irqsave(&owner->lock, flags);
	stops = owner->owed;
	owner->owed = 0;
	spin_unlock_irqrestore(&owner->lock, flags);
	/*
	 * The clock is given back next, so the stops that are owed cannot be put off again. The
	 * interrupts get their time once more. One that is pending even then and still has its
	 * handler would find the block stopped: the clock stays on for good.
	 */
	if (stops && !ax_clk_irqs_at_rest(owner->pdev, true)) {
		dev_warn(&owner->pdev->dev,
			 "an interrupt is still pending at the end, the clock is left on\n");
		stops = 0;
	}
	while (stops--)
		clk_disable_unprepare(owner->clk);
	spin_lock_irqsave(&ax_clk_owners_lock, flags);
	list_del(&owner->list);
	spin_unlock_irqrestore(&ax_clk_owners_lock, flags);
}

/*
 * Without its entry a clock would stop at once, with an interrupt pending or where the caller
 * cannot sleep. So a clock whose entry cannot be made is given back, and the driver gets the
 * error, as it does when devm_clk_get() itself has no memory.
 */
void *AX_OSAL_DEV_devm_clk_get(struct platform_device *pdev, const char *id)
{
	struct clk *clk = devm_clk_get(&pdev->dev, id);
	struct ax_clk_owner *owner;
	unsigned long flags;
	int ret;

	if (IS_ERR_OR_NULL(clk))
		return clk;
	owner = devm_kzalloc(&pdev->dev, sizeof(*owner), GFP_KERNEL);
	if (!owner) {
		devm_clk_put(&pdev->dev, clk);
		return ERR_PTR(-ENOMEM);
	}
	owner->clk = clk;
	owner->pdev = pdev;
	spin_lock_init(&owner->lock);
	INIT_DELAYED_WORK(&owner->late, ax_clk_stop_late);
	spin_lock_irqsave(&ax_clk_owners_lock, flags);
	list_add(&owner->list, &ax_clk_owners);
	spin_unlock_irqrestore(&ax_clk_owners_lock, flags);
	/* On an error ax_clk_forget() has run already: the entry is off the list. */
	ret = devm_add_action_or_reset(&pdev->dev, ax_clk_forget, owner);
	if (ret) {
		devm_kfree(&pdev->dev, owner);
		devm_clk_put(&pdev->dev, clk);
		return ERR_PTR(ret);
	}
	return clk;
}
EXPORT_SYMBOL(AX_OSAL_DEV_devm_clk_get);

/*
 * ax_npu and ax_vo look only for NULL in what AX_OSAL_DEV_devm_clk_get() gives them and go on
 * with an error. The clock framework would follow such a pointer, so every function here
 * refuses it.
 */
int AX_OSAL_DEV_clk_enable(void *clk)
{
	if (IS_ERR(clk))
		return PTR_ERR(clk);
	return clk_enable(clk);
}
EXPORT_SYMBOL(AX_OSAL_DEV_clk_enable);

/* What the driver would see if every stop it asked for had been done already. */
bool AX_OSAL_DEV_clk_is_enabled(void *clk)
{
	struct ax_clk_owner *owner = ax_clk_owner_of(clk);
	unsigned int late = 0, on = 0;
	unsigned long flags;

	if (IS_ERR(clk))
		return false;
	if (owner) {
		spin_lock_irqsave(&owner->lock, flags);
		late = owner->owed + owner->taken;
		on = owner->on;
		spin_unlock_irqrestore(&owner->lock, flags);
	}
	return late ? on > 0 : __clk_is_enabled(clk);
}
EXPORT_SYMBOL(AX_OSAL_DEV_clk_is_enabled);

int AX_OSAL_DEV_clk_prepare_enable(void *clk)
{
	struct ax_clk_owner *owner = ax_clk_owner_of(clk);
	unsigned long flags;
	bool kept;
	int ret;

	if (IS_ERR(clk))
		return PTR_ERR(clk);
	if (!owner)
		return clk_prepare_enable(clk);
	/* A clock that still runs for a stop that is owed stays on in place of that stop. */
	spin_lock_irqsave(&owner->lock, flags);
	kept = owner->owed > 0;
	if (kept) {
		owner->owed--;
		/*
		 * With the last stop taken back, the next one that is put off is a new one: it
		 * is counted and logged for itself. The work may be at stops that it has taken;
		 * what the log has said is about those then.
		 */
		if (!owner->owed) {
			owner->unseen = false;
			if (!owner->taken)
				owner->warned = false;
		}
	}
	owner->on++;
	spin_unlock_irqrestore(&owner->lock, flags);
	if (kept)
		return 0;

	ret = clk_prepare_enable(clk);
	if (ret) {
		spin_lock_irqsave(&owner->lock, flags);
		owner->on--;
		spin_unlock_irqrestore(&owner->lock, flags);
	}
	return ret;
}
EXPORT_SYMBOL(AX_OSAL_DEV_clk_prepare_enable);

void AX_OSAL_DEV_clk_disable_unprepare(void *clk)
{
	struct ax_clk_owner *owner = ax_clk_owner_of(clk);
	unsigned long flags;
	bool sleeps;

	if (IS_ERR(clk))
		return;
	if (!owner) {
		clk_disable_unprepare(clk);
		return;
	}
	/*
	 * A caller of clk_disable_unprepare() may sleep. One that cannot gets neither the look
	 * at the interrupts nor the stop here: the work does both, as soon as it can run.
	 * in_atomic() sees a spinlock only where the kernel counts preemption (kernel/7.3).
	 * Where it does not (PREEMPT_NONE, kernel/6.18), a caller that holds one with
	 * interrupts on looks like one that may sleep. So no caller is taken for one that
	 * may sleep there, and the work does every stop.
	 */
	sleeps = IS_ENABLED(CONFIG_PREEMPT_COUNT) && !in_atomic() && !irqs_disabled();
	spin_lock_irqsave(&owner->lock, flags);
	if (owner->on)
		owner->on--;
	spin_unlock_irqrestore(&owner->lock, flags);
	if (sleeps && ax_clk_irqs_at_rest(owner->pdev, true)) {
		clk_disable_unprepare(clk);
		return;
	}
	spin_lock_irqsave(&owner->lock, flags);
	owner->owed++;
	if (sleeps)
		owner->warned = true;
	else
		owner->unseen = true;
	spin_unlock_irqrestore(&owner->lock, flags);
	if (sleeps) {
		atomic_inc(&clk_late_stops);
		dev_warn_ratelimited(&owner->pdev->dev,
				     "an interrupt is still pending, the clock stays on for it\n");
	} else {
		atomic_inc(&clk_atomic_stops);
	}
	schedule_delayed_work(&owner->late, sleeps ? msecs_to_jiffies(AX_CLK_LATE_POLL_MS) : 0);
}
EXPORT_SYMBOL(AX_OSAL_DEV_clk_disable_unprepare);

int AX_OSAL_DEV_clk_set_rate(void *clk, unsigned long rate)
{
	if (IS_ERR(clk))
		return PTR_ERR(clk);
	return clk_set_rate(clk, rate);
}
EXPORT_SYMBOL(AX_OSAL_DEV_clk_set_rate);

unsigned long AX_OSAL_DEV_clk_get_rate(void *clk)
{
	if (IS_ERR(clk))
		return 0;
	return clk_get_rate(clk);
}
EXPORT_SYMBOL(AX_OSAL_DEV_clk_get_rate);
