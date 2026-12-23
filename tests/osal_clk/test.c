// SPDX-License-Identifier: GPL-2.0
/*
 * Runs the osal_clk.c of kernel/6.18/axera_osal or kernel/7.3/axera_osal on the computer:
 * tests/osal_clk.sh builds this file.
 *
 * The device of the test has one clock and up to two interrupts. The test plays the driver
 * (it switches the clock on and off and starts commands, which raise an interrupt), the
 * processor (it answers an interrupt at a time that the test sets) and the workqueue.
 * Three things must never happen, whatever a test looks at: the clock stops while an interrupt
 * of the device is pending and has its handler, the code calls what may sleep with a spinlock
 * held or where the caller cannot sleep, and a message says that the clock is off while it runs.
 *
 * Whether a caller can sleep and whether the kernel can tell are two things here. A caller
 * that holds a spinlock cannot sleep on any kernel, but in_atomic() says so only where the
 * kernel counts preemption (CONFIG_PREEMPT_COUNT). The test is built with that option and
 * without it, and on both kernels the code must not sleep under such a caller.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kmock.h"
#include OSAL_CLK_C

#define US_PER_JIFFY (1000000 / HZ)
#define NEVER 0
#define IRQS 2

struct clk {
	bool got;	/* the device has it */
	int count;	/* starts without their stop, as the clock framework counts them */
	int fail;	/* what the next clk_prepare_enable() returns */
};

static unsigned long now;	/* microseconds */
static struct {
	bool action, pending;
	unsigned long answer_at;	/* when the handler runs; NEVER: when the test says so */
} irqs[IRQS + 1];
static int irq_count;
static struct clk the_clk;
static struct platform_device the_pdev;
static struct delayed_work *late;	/* the work that the code under test last queued */
static void (*after_look)(void);	/* runs once, when a look at an interrupt found it at rest */
static int locks_held, sleeps, messages;

/* Who calls the code under test. Only the first may sleep. */
enum { MAY_SLEEP, HOLDS_LOCK, IRQS_OFF };
static const char *const callers[] = { "may sleep", "holds a spinlock", "has interrupts off" };
static int caller;

#define COUNTS IS_ENABLED(CONFIG_PREEMPT_COUNT)
static void *memory[4];
static bool no_memory;		/* devm_kzalloc() fails */
static int no_action;		/* what devm_add_action_or_reset() fails with */
static void (*action)(void *);
static void *action_data;

static const char *name;
static int tests, failed, bad;

static void fail(const char *format, ...)
{
	va_list args;

	bad++;
	printf("not ok - %s: ", name);
	va_start(args, format);
	vprintf(format, args);
	va_end(args);
	printf("\n");
}

#define CHECK(condition, ...)                  \
	do {                                   \
		if (!(condition))              \
			fail(__VA_ARGS__);     \
	} while (0)

/* The kernel's side. */

static void answer(int irq)
{
	if (!irqs[irq].pending)
		return;
	CHECK(the_clk.count > 0, "the handler of interrupt %d ran with the clock off", irq);
	irqs[irq].pending = false;
}

static void pass(unsigned long us)
{
	int irq;

	now += us;
	for (irq = 1; irq <= IRQS; irq++) {
		if (irqs[irq].answer_at != NEVER && now >= irqs[irq].answer_at)
			answer(irq);
	}
}

ktime_t ktime_get(void) { return (ktime_t)now * 1000; }

/* For what takes a mutex or waits in the kernel. */
static void may_sleep(const char *what)
{
	CHECK(!locks_held, "%s with a spinlock held", what);
	CHECK(caller == MAY_SLEEP, "%s where the caller cannot sleep", what);
}

void usleep_range(unsigned long min, unsigned long max)
{
	(void)min;
	may_sleep("usleep_range()");
	sleeps++;
	pass(max);
}

void kmock_lock(spinlock_t *lock)
{
	CHECK(!lock->held, "a spinlock taken twice");
	lock->held = true;
	locks_held++;
}

void kmock_unlock(spinlock_t *lock)
{
	CHECK(lock->held, "a spinlock given back that was not held");
	lock->held = false;
	locks_held--;
}

/*
 * What the kernel can tell of the caller. A spinlock that is held shows only where the kernel
 * counts preemption; interrupts that are off show everywhere.
 */
bool in_atomic(void) { return COUNTS && caller != MAY_SLEEP; }
bool irqs_disabled(void) { return caller == IRQS_OFF; }

bool schedule_delayed_work(struct delayed_work *dwork, unsigned long delay)
{
	late = dwork;
	if (dwork->queued)
		return false;
	dwork->queued = true;
	dwork->at = now + delay * US_PER_JIFFY;
	return true;
}

bool cancel_delayed_work_sync(struct delayed_work *dwork)
{
	bool was = dwork->queued;

	may_sleep("cancel_delayed_work_sync()");
	dwork->queued = false;
	return was;
}

void *devm_kzalloc(struct device *dev, size_t size, int flags)
{
	size_t i;

	(void)dev;
	(void)flags;
	may_sleep("devm_kzalloc()");
	for (i = 0; !no_memory && i < sizeof(memory) / sizeof(memory[0]); i++) {
		if (!memory[i])
			return memory[i] = calloc(1, size);
	}
	return NULL;
}

void devm_kfree(struct device *dev, const void *p)
{
	size_t i;

	(void)dev;
	for (i = 0; i < sizeof(memory) / sizeof(memory[0]); i++) {
		if (memory[i] && memory[i] == p) {
			free(memory[i]);
			memory[i] = NULL;
			return;
		}
	}
	fail("devm_kfree() of what devm_kzalloc() did not give");
}

/* As in the kernel: when the action cannot be kept, it runs at once. */
int devm_add_action_or_reset(struct device *dev, void (*fn)(void *), void *data)
{
	(void)dev;
	may_sleep("devm_add_action_or_reset()");
	if (no_action) {
		fn(data);
		return no_action;
	}
	action = fn;
	action_data = data;
	return 0;
}

void kmock_log(struct device *dev, const char *text)
{
	(void)dev;
	CHECK(!locks_held, "a message with a spinlock held");
	CHECK(!strstr(text, "is off") || the_clk.count == 0,
	      "a message says that the clock is off while it has %d starts", the_clk.count);
	messages++;
}

/* Finding an interrupt of a device takes the mutex of its domain. */
int platform_irq_count(struct platform_device *pdev)
{
	(void)pdev;
	may_sleep("platform_irq_count()");
	return irq_count;
}

int platform_get_irq_optional(struct platform_device *pdev, unsigned int index)
{
	(void)pdev;
	may_sleep("platform_get_irq_optional()");
	return index + 1;
}

int irq_get_irqchip_state(unsigned int irq, enum irqchip_irq_state which, bool *state)
{
	(void)which;
	*state = irqs[irq].pending;
	return 0;
}

bool irq_has_action(unsigned int irq) { return irqs[irq].action; }

bool synchronize_hardirq(unsigned int irq)
{
	void (*hook)(void) = after_look;

	(void)irq;
	after_look = NULL;
	if (hook)
		hook();
	return true;
}

struct clk *devm_clk_get(struct device *dev, const char *id)
{
	(void)dev;
	(void)id;
	may_sleep("devm_clk_get()");
	the_clk.got = true;
	return &the_clk;
}

/* The clock framework follows what it gets: only the clock of the test will do. */
static bool is_clock(struct clk *clk, const char *what)
{
	CHECK(clk == &the_clk, "%s got %p, which is not the clock", what, (void *)clk);
	CHECK(clk != &the_clk || the_clk.got, "%s got the clock after it was given back", what);
	return clk == &the_clk;
}

void devm_clk_put(struct device *dev, struct clk *clk)
{
	(void)dev;
	if (!is_clock(clk, "devm_clk_put()"))
		return;
	CHECK(clk->count == 0, "the clock was given back with %d starts", clk->count);
	clk->got = false;
}

int clk_enable(struct clk *clk)
{
	if (!is_clock(clk, "clk_enable()"))
		return -EINVAL;
	clk->count++;
	return 0;
}

int clk_prepare_enable(struct clk *clk)
{
	may_sleep("clk_prepare_enable()");
	if (!is_clock(clk, "clk_prepare_enable()"))
		return -EINVAL;
	if (clk->fail)
		return clk->fail;
	clk->count++;
	return 0;
}

void clk_disable_unprepare(struct clk *clk)
{
	int irq;

	may_sleep("clk_disable_unprepare()");
	if (!is_clock(clk, "clk_disable_unprepare()"))
		return;
	if (clk->count == 0) {
		fail("the clock was stopped more often than started");
		return;
	}
	if (--clk->count)
		return;
	for (irq = 1; irq <= irq_count; irq++)
		CHECK(!(irqs[irq].action && irqs[irq].pending),
		      "the clock stopped while interrupt %d was pending", irq);
}

bool __clk_is_enabled(struct clk *clk)
{
	return is_clock(clk, "__clk_is_enabled()") && clk->count > 0;
}

int clk_set_rate(struct clk *clk, unsigned long rate)
{
	(void)rate;
	return is_clock(clk, "clk_set_rate()") ? 0 : -EINVAL;
}

unsigned long clk_get_rate(struct clk *clk)
{
	return is_clock(clk, "clk_get_rate()") ? 24000000 : 0;
}

/* The test's side. */

/* The counters, as reading the parameters of the module gives them. */
static unsigned int shown(const struct kernel_param *kp)
{
	long value = kmock_param_read(kp);

	CHECK(value >= 0, "the parameter %s does not read as one number", kp->name);
	return value;
}

#define irq_waits() shown(&kmock_param_clk_irq_waits)
#define late_stops() shown(&kmock_param_clk_late_stops)
#define atomic_stops() shown(&kmock_param_clk_atomic_stops)

static void *clk;	/* what the driver got from AX_OSAL_DEV_devm_clk_get() */
static unsigned int waits, lates, atomics;
static int left_on;	/* starts of the clock that are to be left at the end */
static char title[160];

static bool queued(void) { return late && late->queued; }

/* True when the code under test can tell that this caller may sleep. */
static bool known(int who) { return COUNTS && who == MAY_SLEEP; }

static const char *named(const char *format, int who)
{
	snprintf(title, sizeof(title), format, callers[who]);
	return title;
}

/* A test starts with a device that has its interrupts and not yet its clock. */
static void prepare(const char *what, int interrupts)
{
	int irq;

	name = what;
	bad = 0;
	memset(irqs, 0, sizeof(irqs));
	memset(&the_clk, 0, sizeof(the_clk));
	irq_count = interrupts;
	for (irq = 1; irq <= interrupts; irq++)
		irqs[irq].action = true;
	late = NULL;
	after_look = NULL;
	caller = MAY_SLEEP;
	sleeps = 0;
	messages = 0;
	no_memory = false;
	no_action = 0;
	left_on = 0;
	waits = irq_waits();
	lates = late_stops();
	atomics = atomic_stops();
}

static void begin(const char *what, int interrupts)
{
	prepare(what, interrupts);
	clk = AX_OSAL_DEV_devm_clk_get(&the_pdev, "clk");
	CHECK(clk == &the_clk && action, "the clock has no entry");
}

/*
 * The driver is gone and the clock is given back. Its interrupts are free before that, unless
 * the handlers stay: a driver may have asked for them before it asked for the clock.
 */
static void release(bool handlers_stay)
{
	int irq;

	for (irq = 1; irq <= IRQS && !handlers_stay; irq++)
		irqs[irq].action = false;
	if (action)
		action(action_data);
	action = NULL;
}

static void end(void)
{
	size_t i;

	release(false);
	the_clk.got = false;
	CHECK(the_clk.count == left_on, "%d starts of the clock are left at the end, not %d",
	      the_clk.count, left_on);
	CHECK(!queued(), "the work is still queued at the end");
	CHECK(!locks_held, "a spinlock is held at the end");
	CHECK(ax_clk_owners.next == &ax_clk_owners, "the clock still has its entry at the end");
	for (i = 0; i < sizeof(memory) / sizeof(memory[0]); i++) {
		free(memory[i]);
		memory[i] = NULL;
	}
	tests++;
	if (bad)
		failed++;
	else
		printf("ok %d - %s\n", tests, name);
}

/* A command of the driver: its interrupt comes at once and is answered "after" microseconds. */
static void command(int irq, unsigned long after)
{
	CHECK(the_clk.count > 0, "the test started a command with the clock off");
	irqs[irq].pending = true;
	irqs[irq].answer_at = after == NEVER ? NEVER : now + after;
}

/* Runs the work when its time has come. False: it is not queued. */
static bool run_late(void)
{
	if (!queued())
		return false;
	if (late->at > now)
		pass(late->at - now);
	late->queued = false;
	late->work.func(&late->work);
	return true;
}

#define ON() AX_OSAL_DEV_clk_prepare_enable(clk)
#define OFF() AX_OSAL_DEV_clk_disable_unprepare(clk)
#define SEEN() AX_OSAL_DEV_clk_is_enabled(clk)

static void off_as(int who)
{
	caller = who;
	OFF();
	caller = MAY_SLEEP;
}

/*
 * The first review of PR #19: a caller that holds a spinlock looks like one that may sleep
 * where the kernel does not count preemption. Finding out whether an interrupt is pending and
 * stopping the clock both may sleep, so there neither is done before the work runs.
 */
static void at_rest(int who)
{
	begin(named("a caller that %s, no interrupt is pending: the clock stops without a wait", who),
	      1);
	CHECK(ON() == 0 && the_clk.count == 1 && SEEN(), "the clock is not on");
	off_as(who);
	CHECK(!SEEN(), "the driver is told that the clock is on");
	if (known(who)) {
		CHECK(the_clk.count == 0 && !late, "the clock is not off, or the work was queued");
		CHECK(atomic_stops() == atomics, "the stop is counted as left to the work");
	} else {
		CHECK(the_clk.count == 1, "the clock was stopped under a caller that may not sleep");
		CHECK(queued() && late->at == now, "the work is not queued for now");
		CHECK(atomic_stops() == atomics + 1, "the stop is not counted as left to the work");
		CHECK(run_late() && the_clk.count == 0 && !queued(), "the work did not stop the clock");
	}
	CHECK(sleeps == 0 && irq_waits() == waits && late_stops() == lates, "it waited");
	CHECK(messages == 0, "%d messages", messages);
	end();
}

static void short_wait(void)
{
	unsigned long start;

	begin("a caller that may sleep, an interrupt is answered after 5 ms: the stop waits for it", 1);
	ON();
	command(1, 5000);
	start = now;
	OFF();
	CHECK(the_clk.count == 0 && !SEEN(), "the clock is not off");
	CHECK(now - start >= 5000 && now - start < 6000, "it waited %lu us", now - start);
	CHECK(irq_waits() == waits + 1 && late_stops() == lates, "the counters are wrong");
	CHECK(!late, "the work was queued");
	end();
}

static void long_wait(void)
{
	unsigned long start;
	int runs = 0;

	begin("a caller that may sleep, an interrupt is answered after 300 ms: the clock stays on until then",
	      1);
	ON();
	command(1, 300000);
	start = now;
	OFF();
	CHECK(now - start >= 100000 && now - start < 110000, "it waited %lu us", now - start);
	CHECK(the_clk.count == 1, "the clock is off with the interrupt pending");
	CHECK(!SEEN(), "the driver is told that the clock is on");
	CHECK(irq_waits() == waits + 1 && late_stops() == lates + 1, "the counters are wrong");
	while (irqs[1].pending && run_late()) {
		runs++;
		CHECK(the_clk.count == (irqs[1].pending ? 1 : 0), "run %d of the work: clock %d",
		      runs, the_clk.count);
	}
	CHECK(runs >= 9 && runs <= 11, "the work ran %d times in 200 ms", runs);
	CHECK(the_clk.count == 0 && !SEEN() && !queued(), "the clock is not off at the end");
	CHECK(late_stops() == lates + 1, "the late stop is counted more than once");
	CHECK(messages == 2, "%d messages, not one for the wait and one for its end", messages);
	end();
}

/*
 * A stop that the caller leaves to the work without a look at the interrupts: the work's first
 * look is where the stop is found to be late.
 */
static void left_to_work(int who)
{
	unsigned long start;
	int runs = 0;

	begin(named("a caller that %s, an interrupt is answered after 300 ms: the work waits for it",
		    who), 1);
	ON();
	command(1, 300000);
	start = now;
	off_as(who);
	CHECK(now == start && sleeps == 0, "the caller waited");
	CHECK(the_clk.count == 1 && !SEEN() && atomic_stops() == atomics + 1,
	      "the stop is not left to the work");
	CHECK(irq_waits() == waits && late_stops() == lates && messages == 0,
	      "the caller looked at the interrupt");
	CHECK(queued() && late->at == now, "the work is not queued for now");
	while (irqs[1].pending && run_late()) {
		runs++;
		CHECK(the_clk.count == (irqs[1].pending ? 1 : 0), "run %d of the work: clock %d",
		      runs, the_clk.count);
		CHECK(late_stops() == lates + 1, "run %d of the work: %u late stops", runs,
		      late_stops() - lates);
	}
	CHECK(runs >= 15 && runs <= 17, "the work ran %d times in 300 ms", runs);
	CHECK(the_clk.count == 0 && !SEEN() && !queued(), "the clock is not off at the end");
	CHECK(sleeps == 0 && irq_waits() == waits, "a wait is counted");
	CHECK(messages == 2, "%d messages, not one for the interrupt and one for its end", messages);
	end();
}

static void on_again(int who)
{
	begin(named("a caller that %s, then on again while the stop is owed: the clock stays on", who),
	      1);
	ON();
	command(1, NEVER);
	off_as(who);
	CHECK(the_clk.count == 1 && !SEEN(), "the stop is not owed");
	CHECK(ON() == 0 && the_clk.count == 1 && SEEN(), "the clock is not on once");
	answer(1);
	CHECK(run_late() && the_clk.count == 1 && SEEN(), "the work stopped the driver's clock");
	CHECK(!queued(), "the work goes on without a stop to do");
	CHECK(messages == (known(who) ? 1 : 0), "%d messages, although the work had no stop to do",
	      messages);
	off_as(who);
	if (!known(who))
		CHECK(run_late(), "the second stop was not left to the work");
	CHECK(the_clk.count == 0 && !SEEN() && !queued(), "the clock is not off");
	end();
}

/*
 * The second review of PR #19: a stop is late for interrupt A. The driver takes the stop back
 * by switching the clock on, before the work has run again, and asks for a stop once more
 * while a new interrupt B is pending. That is another late stop, with a message of its own.
 * A later look that finds B still pending is not one more.
 */
static void late_again(int who)
{
	begin(named("a caller that %s, a late stop is taken back and asked again: two late stops",
		    who), 1);
	ON();
	command(1, NEVER);
	off_as(who);
	if (!known(who))
		CHECK(run_late(), "the first stop was not left to the work");
	CHECK(late_stops() == lates + 1 && messages == 1,
	      "%u late stops and %d messages for interrupt A", late_stops() - lates, messages);
	answer(1);
	CHECK(ON() == 0 && the_clk.count == 1 && SEEN(), "the clock is not on once");
	command(1, NEVER);
	off_as(who);
	CHECK(run_late() && the_clk.count == 1 && !SEEN(), "the second stop is not owed");
	CHECK(late_stops() == lates + 2 && messages == 2,
	      "%u late stops and %d messages after interrupt B", late_stops() - lates, messages);
	CHECK(run_late() && the_clk.count == 1, "the clock stopped while B was pending");
	CHECK(late_stops() == lates + 2 && messages == 2,
	      "%u late stops and %d messages after one more look at B", late_stops() - lates,
	      messages);
	answer(1);
	CHECK(run_late() && the_clk.count == 0 && !queued(), "the clock is not off at the end");
	CHECK(messages == 3, "%d messages, not two late stops and one end", messages);
	end();
}

/* Two stops that are left to the work while one interrupt is pending are one late stop. */
static void two_stops_one_interrupt(void)
{
	begin("two stops are left to the work while one interrupt is pending: one late stop", 1);
	ON();
	ON();
	command(1, NEVER);
	off_as(HOLDS_LOCK);
	CHECK(run_late() && the_clk.count == 2 && SEEN(), "the first stop is not owed");
	off_as(HOLDS_LOCK);
	CHECK(run_late() && the_clk.count == 2 && !SEEN(), "the second stop is not owed");
	CHECK(atomic_stops() == atomics + 2, "%u stops left to the work",
	      atomic_stops() - atomics);
	CHECK(late_stops() == lates + 1 && messages == 1, "%u late stops and %d messages",
	      late_stops() - lates, messages);
	answer(1);
	CHECK(run_late() && the_clk.count == 0 && !queued(), "the clock is not off at the end");
	CHECK(messages == 2, "%d messages, not one late stop and one end", messages);
	end();
}

/*
 * The second review of PR #18: the work has seen that the first interrupt was answered. Before
 * it does the stop, the driver switches the clock on, starts a command and switches it off,
 * and that command's interrupt is still pending. The third review: the work's message about
 * the first stop comes while the clock runs for the second.
 */
static void on_and_off_after_the_look(void)
{
	ON();
	command(1, NEVER);
	OFF();
}

static void stop_asked_after_the_look(void)
{
	begin("on and off again just after the work's look: the clock stays on for the new interrupt",
	      1);
	ON();
	command(1, NEVER);
	OFF();
	answer(1);
	after_look = on_and_off_after_the_look;
	CHECK(run_late(), "the work was not queued");
	CHECK(!after_look, "the work did not look at the interrupt");
	CHECK(irqs[1].pending && the_clk.count == 1, "the clock has %d starts", the_clk.count);
	CHECK(!SEEN(), "the driver is told that the clock is on");
	CHECK(run_late() && the_clk.count == 1, "the work stopped the clock while it was pending");
	/* A caller that waits counts each of its two stops; the work counts the one it found. */
	CHECK(late_stops() == lates + (known(MAY_SLEEP) ? 2 : 1), "%u late stops",
	      late_stops() - lates);
	answer(1);
	CHECK(run_late() && the_clk.count == 0 && !queued(), "the clock is not off at the end");
	end();
}

static void two_interrupts(void)
{
	unsigned long start;

	begin("two interrupts are pending: the clock stays on until both are answered", 2);
	ON();
	command(1, NEVER);
	command(2, NEVER);
	start = now;
	OFF();
	if (known(MAY_SLEEP)) {
		CHECK(now - start >= 100000 && now - start < 110000,
		      "the two had %lu us together, not 100 ms", now - start);
		CHECK(irq_waits() == waits + 1, "the wait is not counted once");
	}
	CHECK(the_clk.count == 1, "the stop is not owed once");
	answer(1);
	CHECK(run_late() && the_clk.count == 1, "the clock is off with interrupt 2 pending");
	answer(2);
	CHECK(run_late() && the_clk.count == 0, "the clock is not off at the end");
	end();
}

static void started_twice(void)
{
	begin("started twice, one stop owed: the second stop is done, the clock stays on", 1);
	ON();
	ON();
	command(1, NEVER);
	OFF();
	CHECK(the_clk.count == 2 && SEEN(), "the clock is not on for the driver");
	answer(1);
	OFF();
	if (known(MAY_SLEEP))
		CHECK(the_clk.count == 1, "the driver's last stop is not done");
	CHECK(!SEEN(), "the driver is told that the clock is on");
	CHECK(run_late() && the_clk.count == 0 && !queued(), "the clock is not off at the end");
	end();
}

static void device_goes(void)
{
	begin("the device goes away while a stop is owed, its handlers are gone: the stop is done then",
	      1);
	ON();
	command(1, NEVER);
	OFF();
	CHECK(the_clk.count == 1 && queued(), "the stop is not owed");
	end();
}

/*
 * The first review of PR #19 asked what becomes of a stop that is owed when the device goes
 * before the work has run. A handler that is still there must not find the block stopped.
 */
static void device_goes_with_its_handler(void)
{
	bool waited = known(MAY_SLEEP);
	unsigned long start;

	begin("the device goes away while a stop is owed, its handler is still there: the interrupt gets its time",
	      1);
	ON();
	command(1, waited ? 150000 : 50000);
	OFF();
	CHECK(the_clk.count == 1 && queued(), "the stop is not owed");
	start = now;
	release(true);
	CHECK(now - start > 40000 && now >= irqs[1].answer_at && now < irqs[1].answer_at + 1000,
	      "the release waited %lu us, not until the interrupt was answered", now - start);
	CHECK(the_clk.count == 0 && !queued(), "the clock is not off after the release");
	CHECK(irq_waits() == waits + (waited ? 2 : 1), "the wait of the release is not counted");
	end();
}

static void device_goes_with_a_pending_interrupt(void)
{
	unsigned long start;
	int before;

	begin("the device goes away with a handler whose interrupt stays pending: the clock is left on",
	      1);
	ON();
	command(1, NEVER);
	OFF();
	CHECK(the_clk.count == 1 && queued(), "the stop is not owed");
	start = now;
	before = messages;
	release(true);
	CHECK(now - start >= 100000 && now - start < 110000, "the release waited %lu us",
	      now - start);
	CHECK(the_clk.count == 1, "the clock was stopped with the interrupt pending");
	CHECK(messages == before + 1, "%d messages about the clock that is left on",
	      messages - before);
	CHECK(!queued(), "the work is queued after the release");
	left_on = 1;
	end();
}

static void start_fails(void)
{
	begin("the clock cannot start: nothing is counted", 1);
	the_clk.fail = -5;
	CHECK(ON() == -5 && the_clk.count == 0, "the error is lost");
	the_clk.fail = 0;
	ON();
	command(1, NEVER);
	OFF();
	CHECK(!SEEN(), "the driver is told that the clock is on");
	answer(1);
	CHECK(run_late() && the_clk.count == 0, "the clock is not off at the end");
	end();
}

/*
 * The fourth review of PR #18: a clock without its entry stops at once, whatever the caller
 * and the interrupts are. The driver must not get one. ax_npu and ax_vo go on with the error
 * that they get in its place, so the test does too.
 */
static void no_clock_for_the_driver(int error)
{
	CHECK(IS_ERR(clk) && PTR_ERR(clk) == error, "the driver got %p, not the error %d",
	      clk, error);
	CHECK(!the_clk.got, "the clock was not given back");
	CHECK(!action && ax_clk_owners.next == &ax_clk_owners && !memory[0], "an entry is left");
	CHECK(ON() != 0 && the_clk.count == 0, "an error was switched on");
	if (the_clk.count)
		command(1, NEVER);
	off_as(HOLDS_LOCK);
	CHECK(!late, "the work was queued");
	if (IS_ERR(clk)) {
		CHECK(AX_OSAL_DEV_clk_enable(clk) == error && !SEEN(), "an error counts as on");
		CHECK(AX_OSAL_DEV_clk_set_rate(clk, 1) == error && !AX_OSAL_DEV_clk_get_rate(clk),
		      "an error has a rate");
	}
}

static void no_memory_for_the_entry(void)
{
	prepare("no memory for the entry: the driver gets the error and no clock", 1);
	no_memory = true;
	clk = AX_OSAL_DEV_devm_clk_get(&the_pdev, "clk");
	no_clock_for_the_driver(-ENOMEM);
	end();
}

static void no_release_for_the_entry(void)
{
	prepare("the release of the entry cannot be kept: the driver gets the error and no clock",
		1);
	no_action = -ENOMEM;
	clk = AX_OSAL_DEV_devm_clk_get(&the_pdev, "clk");
	no_clock_for_the_driver(-ENOMEM);
	end();
}

int main(void)
{
	int who;

	printf("# %s\n", COUNTS ?
	       "a kernel that counts preemption: it can tell a caller that may sleep" :
	       "a kernel that does not count preemption: every stop is left to the work");
	for (who = MAY_SLEEP; who <= IRQS_OFF; who++)
		at_rest(who);
	if (COUNTS) {
		short_wait();
		long_wait();
	}
	for (who = MAY_SLEEP; who <= IRQS_OFF; who++) {
		if (!known(who))
			left_to_work(who);
	}
	on_again(MAY_SLEEP);
	on_again(HOLDS_LOCK);
	late_again(MAY_SLEEP);
	late_again(HOLDS_LOCK);
	two_stops_one_interrupt();
	stop_asked_after_the_look();
	two_interrupts();
	started_twice();
	device_goes();
	device_goes_with_its_handler();
	device_goes_with_a_pending_interrupt();
	start_fails();
	no_memory_for_the_entry();
	no_release_for_the_entry();
	if (failed) {
		printf("# %d of %d tests failed\n", failed, tests);
		return 1;
	}
	printf("# %d tests passed\n", tests);
	return 0;
}
