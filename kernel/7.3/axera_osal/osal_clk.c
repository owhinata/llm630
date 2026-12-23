// SPDX-License-Identifier: GPL-2.0
/* Clocks for Axera's driver objects. tests/osal_clk.sh runs this file on the computer. */

#include <linux/clk.h>
#include <linux/clk-provider.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/irqdesc.h>
#include <linux/jiffies.h>
#include <linux/ktime.h>
#include <linux/list.h>
#include <linux/module.h>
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
 * a work stops the clock once they have.
 *
 * The clock framework counts as before: every stop that the driver asks for is done once,
 * at once or later. "owed" are the stops that are still to be done. While there are some,
 * the clock runs although the driver has it off, and the driver is told that it is off.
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
};

#define AX_CLK_IRQ_WAIT_MS	100	/* for all interrupts of a device together */
#define AX_CLK_LATE_POLL_MS	20

static LIST_HEAD(ax_clk_owners);
static DEFINE_SPINLOCK(ax_clk_owners_lock);

static unsigned int clk_irq_waits;
module_param(clk_irq_waits, uint, 0444);
MODULE_PARM_DESC(clk_irq_waits, "Times a clock waited for an interrupt before it stopped");

static unsigned int clk_late_stops;
module_param(clk_late_stops, uint, 0444);
MODULE_PARM_DESC(clk_late_stops,
		 "Times a clock stayed on after that wait, until the interrupt was answered");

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
				clk_irq_waits++;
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
 */
static void ax_clk_stop_late(struct work_struct *work)
{
	struct ax_clk_owner *owner =
		container_of(to_delayed_work(work), struct ax_clk_owner, late);
	unsigned int i, stops;
	unsigned long flags;
	bool rest;

	spin_lock_irqsave(&owner->lock, flags);
	stops = owner->owed;
	owner->owed = 0;
	owner->taken = stops;
	spin_unlock_irqrestore(&owner->lock, flags);
	if (!stops)
		return;

	rest = ax_clk_irqs_at_rest(owner->pdev, false);
	for (i = 0; rest && i < stops; i++)
		clk_disable_unprepare(owner->clk);

	spin_lock_irqsave(&owner->lock, flags);
	if (!rest)
		owner->owed += stops;	/* back to where the driver can take them again */
	owner->taken = 0;
	spin_unlock_irqrestore(&owner->lock, flags);
	if (rest)
		dev_info_ratelimited(&owner->pdev->dev,
				     "the interrupt was answered, the clock is off now\n");
	else
		schedule_delayed_work(&owner->late, msecs_to_jiffies(AX_CLK_LATE_POLL_MS));
}

static void ax_clk_forget(void *data)
{
	struct ax_clk_owner *owner = data;
	unsigned int stops;
	unsigned long flags;

	cancel_delayed_work_sync(&owner->late);
	/* The clock is given back next, with every stop done. */
	spin_lock_irqsave(&owner->lock, flags);
	stops = owner->owed;
	owner->owed = 0;
	spin_unlock_irqrestore(&owner->lock, flags);
	while (stops--)
		clk_disable_unprepare(owner->clk);
	spin_lock_irqsave(&ax_clk_owners_lock, flags);
	list_del(&owner->list);
	spin_unlock_irqrestore(&ax_clk_owners_lock, flags);
}

void *AX_OSAL_DEV_devm_clk_get(struct platform_device *pdev, const char *id)
{
	struct clk *clk = devm_clk_get(&pdev->dev, id);
	struct ax_clk_owner *owner;
	unsigned long flags;

	if (IS_ERR_OR_NULL(clk))
		return clk;
	/* Without the entry the clock works as before, it only stops without the wait. */
	owner = devm_kzalloc(&pdev->dev, sizeof(*owner), GFP_KERNEL);
	if (!owner)
		return clk;
	owner->clk = clk;
	owner->pdev = pdev;
	spin_lock_init(&owner->lock);
	INIT_DELAYED_WORK(&owner->late, ax_clk_stop_late);
	spin_lock_irqsave(&ax_clk_owners_lock, flags);
	list_add(&owner->list, &ax_clk_owners);
	spin_unlock_irqrestore(&ax_clk_owners_lock, flags);
	if (devm_add_action(&pdev->dev, ax_clk_forget, owner))
		ax_clk_forget(owner);
	return clk;
}
EXPORT_SYMBOL(AX_OSAL_DEV_devm_clk_get);

int AX_OSAL_DEV_clk_enable(void *clk)
{
	return clk_enable(clk);
}
EXPORT_SYMBOL(AX_OSAL_DEV_clk_enable);

/* What the driver would see if every stop it asked for had been done already. */
bool AX_OSAL_DEV_clk_is_enabled(void *clk)
{
	struct ax_clk_owner *owner = ax_clk_owner_of(clk);
	unsigned int late = 0, on = 0;
	unsigned long flags;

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

	if (!owner)
		return clk_prepare_enable(clk);
	/* A clock that still runs for a stop that is owed stays on in place of that stop. */
	spin_lock_irqsave(&owner->lock, flags);
	kept = owner->owed > 0;
	if (kept)
		owner->owed--;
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

	if (!owner) {
		clk_disable_unprepare(clk);
		return;
	}
	spin_lock_irqsave(&owner->lock, flags);
	if (owner->on)
		owner->on--;
	spin_unlock_irqrestore(&owner->lock, flags);
	/* A caller of clk_disable_unprepare() may sleep. One that cannot gets no wait. */
	if (ax_clk_irqs_at_rest(owner->pdev, !in_atomic() && !irqs_disabled())) {
		clk_disable_unprepare(clk);
		return;
	}
	clk_late_stops++;
	dev_warn_ratelimited(&owner->pdev->dev,
			     "an interrupt is still pending, the clock stays on for it\n");
	spin_lock_irqsave(&owner->lock, flags);
	owner->owed++;
	spin_unlock_irqrestore(&owner->lock, flags);
	schedule_delayed_work(&owner->late, msecs_to_jiffies(AX_CLK_LATE_POLL_MS));
}
EXPORT_SYMBOL(AX_OSAL_DEV_clk_disable_unprepare);

int AX_OSAL_DEV_clk_set_rate(void *clk, unsigned long rate)
{
	return clk_set_rate(clk, rate);
}
EXPORT_SYMBOL(AX_OSAL_DEV_clk_set_rate);

unsigned long AX_OSAL_DEV_clk_get_rate(void *clk)
{
	return clk_get_rate(clk);
}
EXPORT_SYMBOL(AX_OSAL_DEV_clk_get_rate);
