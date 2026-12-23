// SPDX-License-Identifier: GPL-2.0
/*
 * Runs kernel/7.3/axera_osal/osal_clk.c on the computer: tests/osal_clk.sh builds this file.
 *
 * The device of the test has one clock and up to two interrupts. The test plays the driver
 * (it switches the clock on and off and starts commands, which raise an interrupt), the
 * processor (it answers an interrupt at a time that the test sets) and the workqueue.
 * Three things must never happen, whatever a test looks at: the clock stops while an interrupt
 * of the device is pending, the code calls what may sleep with a spinlock held or where the
 * caller cannot sleep, and a message says that the clock is off while it runs.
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
static bool atomic;
static int locks_held, sleeps, messages;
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
	CHECK(!atomic, "%s where the caller cannot sleep", what);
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

bool in_atomic(void) { return atomic; }
bool irqs_disabled(void) { return false; }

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

static void *clk;	/* what the driver got from AX_OSAL_DEV_devm_clk_get() */
static unsigned int waits, lates, atomics;

static bool queued(void) { return late && late->queued; }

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
	atomic = false;
	sleeps = 0;
	messages = 0;
	no_memory = false;
	no_action = 0;
	waits = clk_irq_waits;
	lates = clk_late_stops;
	atomics = clk_atomic_stops;
}

static void begin(const char *what, int interrupts)
{
	prepare(what, interrupts);
	clk = AX_OSAL_DEV_devm_clk_get(&the_pdev, "clk");
	CHECK(clk == &the_clk && action, "the clock has no entry");
}

/* The driver is gone: its interrupts are free, then the clock is given back. */
static void end(void)
{
	size_t i;
	int irq;

	for (irq = 1; irq <= IRQS; irq++)
		irqs[irq].action = false;
	if (action)
		action(action_data);
	action = NULL;
	the_clk.got = false;
	CHECK(the_clk.count == 0, "%d starts of the clock are left at the end", the_clk.count);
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

static void no_interrupt(void)
{
	begin("no interrupt is pending: the clock stops at once", 1);
	CHECK(ON() == 0 && the_clk.count == 1 && SEEN(), "the clock is not on");
	OFF();
	CHECK(the_clk.count == 0 && !SEEN(), "the clock is not off");
	CHECK(sleeps == 0 && clk_irq_waits == waits && clk_late_stops == lates, "it waited");
	CHECK(!late && messages == 0, "the work was queued, or there are %d messages", messages);
	end();
}

static void short_wait(void)
{
	unsigned long start;

	begin("an interrupt is answered after 5 ms: the stop waits for it", 1);
	ON();
	command(1, 5000);
	start = now;
	OFF();
	CHECK(the_clk.count == 0 && !SEEN(), "the clock is not off");
	CHECK(now - start >= 5000 && now - start < 6000, "it waited %lu us", now - start);
	CHECK(clk_irq_waits == waits + 1 && clk_late_stops == lates, "the counters are wrong");
	CHECK(!late, "the work was queued");
	end();
}

static void long_wait(void)
{
	unsigned long start;
	int runs = 0;

	begin("an interrupt is answered after 300 ms: the clock stays on until then", 1);
	ON();
	command(1, 300000);
	start = now;
	OFF();
	CHECK(now - start >= 100000 && now - start < 110000, "it waited %lu us", now - start);
	CHECK(the_clk.count == 1, "the clock is off with the interrupt pending");
	CHECK(!SEEN(), "the driver is told that the clock is on");
	CHECK(clk_irq_waits == waits + 1 && clk_late_stops == lates + 1, "the counters are wrong");
	while (irqs[1].pending && run_late()) {
		runs++;
		CHECK(the_clk.count == (irqs[1].pending ? 1 : 0), "run %d of the work: clock %d",
		      runs, the_clk.count);
	}
	CHECK(runs >= 9 && runs <= 11, "the work ran %d times in 200 ms", runs);
	CHECK(the_clk.count == 0 && !SEEN() && !queued(), "the clock is not off at the end");
	CHECK(messages == 2, "%d messages, not one for the wait and one for its end", messages);
	end();
}

static void on_again(void)
{
	begin("the driver switches on again while a stop is owed: the clock stays on", 1);
	ON();
	command(1, NEVER);
	OFF();
	CHECK(the_clk.count == 1 && !SEEN(), "the stop is not owed");
	CHECK(ON() == 0 && the_clk.count == 1 && SEEN(), "the clock is not on once");
	answer(1);
	CHECK(run_late() && the_clk.count == 1 && SEEN(), "the work stopped the driver's clock");
	CHECK(!queued(), "the work goes on without a stop to do");
	CHECK(messages == 1, "%d messages, although the work had no stop to do", messages);
	OFF();
	CHECK(the_clk.count == 0 && !SEEN(), "the clock is not off");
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
	CHECK(clk_late_stops == lates + 2, "the second stop was not put off");
	CHECK(run_late() && the_clk.count == 1, "the work stopped the clock while it was pending");
	answer(1);
	CHECK(run_late() && the_clk.count == 0 && !queued(), "the clock is not off at the end");
	end();
}

static void two_interrupts(void)
{
	unsigned long start;

	begin("two interrupts are pending: they have 100 ms together", 2);
	ON();
	command(1, NEVER);
	command(2, NEVER);
	start = now;
	OFF();
	CHECK(now - start >= 100000 && now - start < 110000, "it waited %lu us", now - start);
	CHECK(the_clk.count == 1 && clk_irq_waits == waits + 1, "the stop is not owed once");
	answer(1);
	CHECK(run_late() && the_clk.count == 1, "the clock is off with interrupt 2 pending");
	answer(2);
	CHECK(run_late() && the_clk.count == 0, "the clock is not off at the end");
	end();
}

static void cannot_sleep(void)
{
	begin("a caller that cannot sleep, an interrupt is pending: the work waits for it", 1);
	ON();
	command(1, NEVER);
	atomic = true;
	OFF();
	atomic = false;
	CHECK(sleeps == 0 && clk_irq_waits == waits && clk_late_stops == lates, "it waited");
	CHECK(the_clk.count == 1 && !SEEN() && clk_atomic_stops == atomics + 1,
	      "the stop is not left to the work");
	CHECK(run_late() && the_clk.count == 1, "the work stopped the clock while it was pending");
	answer(1);
	CHECK(run_late() && the_clk.count == 0 && !queued(), "the clock is not off at the end");
	CHECK(messages == 0, "%d messages", messages);
	end();
}

/*
 * The third review of PR #18: the caller cannot sleep and no interrupt is pending. Finding
 * that out and stopping the clock both may sleep, so neither is done before the work runs.
 */
static void cannot_sleep_at_rest(void)
{
	begin("a caller that cannot sleep, no interrupt is pending: the work does the stop", 1);
	ON();
	atomic = true;
	OFF();
	atomic = false;
	CHECK(the_clk.count == 1, "the clock was stopped where the caller cannot sleep");
	CHECK(!SEEN(), "the driver is told that the clock is on");
	CHECK(queued() && late->at == now, "the work is not queued for now");
	CHECK(clk_atomic_stops == atomics + 1 && clk_irq_waits == waits && clk_late_stops == lates,
	      "the counters are wrong");
	CHECK(run_late() && the_clk.count == 0 && !queued(), "the work did not stop the clock");
	CHECK(sleeps == 0 && messages == 0, "it waited, or there are %d messages", messages);
	end();
}

static void cannot_sleep_on_again(void)
{
	begin("a caller that cannot sleep, then on again before the work: the clock stays on", 1);
	ON();
	atomic = true;
	OFF();
	atomic = false;
	CHECK(ON() == 0 && the_clk.count == 1 && SEEN(), "the clock is not on once");
	CHECK(run_late() && the_clk.count == 1 && !queued(), "the work stopped the driver's clock");
	OFF();
	CHECK(the_clk.count == 0 && !SEEN() && !queued(), "the clock is not off");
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
	CHECK(the_clk.count == 1 && !SEEN(), "the driver's last stop is not done");
	CHECK(run_late() && the_clk.count == 0, "the clock is not off at the end");
	end();
}

static void device_goes(void)
{
	begin("the device goes away while a stop is owed: the stop is done then", 1);
	ON();
	command(1, NEVER);
	OFF();
	CHECK(the_clk.count == 1 && queued(), "the stop is not owed");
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
	atomic = true;
	OFF();
	atomic = false;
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
	no_interrupt();
	short_wait();
	long_wait();
	on_again();
	stop_asked_after_the_look();
	two_interrupts();
	cannot_sleep();
	cannot_sleep_at_rest();
	cannot_sleep_on_again();
	started_twice();
	device_goes();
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
