// SPDX-License-Identifier: GPL-2.0
/*
 * Runs the osal_clk.c of kernel/6.18/axera_osal or kernel/7.3/axera_osal on the computer with
 * several devices at once: tests/osal_clk.sh builds this file with the thread sanitizer.
 *
 * The counters of the module are for the clocks of all devices. Here each device has a thread
 * that plays its driver, its processor and its workqueue, and all threads stop their clocks
 * at the same time. At the end the counters must show every stop of every device. The
 * sanitizer fails the test when two threads get at the same memory with neither a lock nor an
 * atomic operation, also when no count was lost in this run.
 *
 * test.c has the cases; this file only has the one sequence that makes every counter count.
 */
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "kmock.h"
#include OSAL_CLK_C

#define DEVICES 4
#define ROUNDS 2000
#define COUNTS IS_ENABLED(CONFIG_PREEMPT_COUNT)

struct clk {
	int count;	/* starts without their stop, as the clock framework counts them */
};

struct board {
	struct platform_device pdev;
	struct clk clk;
	void *handle;			/* what the driver got from AX_OSAL_DEV_devm_clk_get() */
	bool pending;			/* its one interrupt, which keeps its handler */
	unsigned long now;		/* microseconds */
	struct delayed_work *late;
	void (*action)(void *);
	void *action_data;
	void *memory;
	int messages;
	pthread_t thread;
};

static struct board boards[DEVICES];
static _Thread_local struct board *mine;	/* the device that this thread plays */
static _Thread_local bool holds_lock;		/* the driver calls with a spinlock held */
static _Thread_local int locks_held;
static atomic_t bad = ATOMIC_INIT(0);
static pthread_mutex_t output = PTHREAD_MUTEX_INITIALIZER;
static pthread_barrier_t the_end;	/* where the devices wait to go away together */

static void fail(const char *format, ...)
{
	va_list args;

	atomic_inc(&bad);
	pthread_mutex_lock(&output);
	printf("not ok - device %d: ", mine ? (int)(mine - boards) : -1);
	va_start(args, format);
	vprintf(format, args);
	va_end(args);
	printf("\n");
	pthread_mutex_unlock(&output);
}

#define CHECK(condition, ...)                  \
	do {                                   \
		if (!(condition))              \
			fail(__VA_ARGS__);     \
	} while (0)

/*
 * The test cannot go on without one of its threads: the others would wait for it where they
 * go away together, and the main thread would wait for them. The program ends at once.
 */
static void needs(int error, const char *what)
{
	if (!error)
		return;
	fflush(stdout);
	fprintf(stderr, "count: %s: %s\n", what, strerror(error));
	_exit(1);
}

/* The kernel's side. Every function gets at the device of its own thread only. */

static struct board *board_of(struct device *dev)
{
	struct board *board = container_of(container_of(dev, struct platform_device, dev),
					   struct board, pdev);

	CHECK(board == mine, "the device of another thread");
	return board;
}

static struct board *board_of_clk(struct clk *clk, const char *what)
{
	struct board *board = container_of(clk, struct board, clk);

	CHECK(board == mine, "%s got %p, which is not the clock of this device", what,
	      (void *)clk);
	return board == mine ? board : NULL;
}

static void may_sleep(const char *what)
{
	CHECK(!locks_held, "%s with a spinlock held", what);
	CHECK(!holds_lock, "%s where the caller cannot sleep", what);
}

ktime_t ktime_get(void) { return (ktime_t)mine->now * 1000; }

void usleep_range(unsigned long min, unsigned long max)
{
	(void)min;
	may_sleep("usleep_range()");
	mine->now += max;
}

void kmock_lock(spinlock_t *lock)
{
	pthread_mutex_lock(&lock->mutex);
	lock->held = true;
	locks_held++;
}

void kmock_unlock(spinlock_t *lock)
{
	lock->held = false;
	locks_held--;
	pthread_mutex_unlock(&lock->mutex);
}

bool in_atomic(void) { return COUNTS && holds_lock; }
bool irqs_disabled(void) { return false; }

bool schedule_delayed_work(struct delayed_work *dwork, unsigned long delay)
{
	(void)delay;
	mine->late = dwork;
	if (dwork->queued)
		return false;
	dwork->queued = true;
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
	struct board *board = board_of(dev);

	(void)flags;
	may_sleep("devm_kzalloc()");
	CHECK(!board->memory, "a second entry for one clock");
	return board->memory = calloc(1, size);
}

void devm_kfree(struct device *dev, const void *p)
{
	(void)dev;
	(void)p;
	fail("devm_kfree(), although nothing fails here");
}

int devm_add_action_or_reset(struct device *dev, void (*fn)(void *), void *data)
{
	struct board *board = board_of(dev);

	may_sleep("devm_add_action_or_reset()");
	board->action = fn;
	board->action_data = data;
	return 0;
}

void kmock_log(struct device *dev, const char *text)
{
	(void)text;
	CHECK(!locks_held, "a message with a spinlock held");
	board_of(dev)->messages++;
}

int platform_irq_count(struct platform_device *pdev)
{
	board_of(&pdev->dev);
	may_sleep("platform_irq_count()");
	return 1;
}

int platform_get_irq_optional(struct platform_device *pdev, unsigned int index)
{
	(void)index;
	may_sleep("platform_get_irq_optional()");
	return board_of(&pdev->dev) - boards + 1;
}

int irq_get_irqchip_state(unsigned int irq, enum irqchip_irq_state which, bool *state)
{
	(void)which;
	CHECK(&boards[irq - 1] == mine, "the interrupt of another device");
	*state = mine->pending;
	return 0;
}

bool irq_has_action(unsigned int irq)
{
	(void)irq;
	return true;
}

bool synchronize_hardirq(unsigned int irq)
{
	(void)irq;
	return true;
}

struct clk *devm_clk_get(struct device *dev, const char *id)
{
	(void)id;
	may_sleep("devm_clk_get()");
	return &board_of(dev)->clk;
}

void devm_clk_put(struct device *dev, struct clk *clk)
{
	(void)dev;
	(void)clk;
	fail("devm_clk_put(), although nothing fails here");
}

int clk_enable(struct clk *clk)
{
	(void)clk;
	fail("clk_enable(), which the driver of this test does not call");
	return -EINVAL;
}

int clk_prepare_enable(struct clk *clk)
{
	may_sleep("clk_prepare_enable()");
	if (!board_of_clk(clk, "clk_prepare_enable()"))
		return -EINVAL;
	clk->count++;
	return 0;
}

void clk_disable_unprepare(struct clk *clk)
{
	struct board *board = board_of_clk(clk, "clk_disable_unprepare()");

	may_sleep("clk_disable_unprepare()");
	if (!board)
		return;
	CHECK(clk->count > 0, "the clock was stopped more often than started");
	clk->count--;
	CHECK(clk->count || !board->pending, "the clock stopped while the interrupt was pending");
}

bool __clk_is_enabled(struct clk *clk)
{
	return board_of_clk(clk, "__clk_is_enabled()") && clk->count > 0;
}

int clk_set_rate(struct clk *clk, unsigned long rate)
{
	(void)rate;
	return board_of_clk(clk, "clk_set_rate()") ? 0 : -EINVAL;
}

unsigned long clk_get_rate(struct clk *clk)
{
	return board_of_clk(clk, "clk_get_rate()") ? 24000000 : 0;
}

/* The test's side. */

static void run_late(void)
{
	struct delayed_work *late = mine->late;

	CHECK(late && late->queued, "the work is not queued");
	if (!late || !late->queued)
		return;
	late->queued = false;
	late->work.func(&late->work);
}

/* A command of the driver, and a stop that the driver asks for with a spinlock held. */
static void stop_with_the_interrupt_pending(void)
{
	CHECK(AX_OSAL_DEV_clk_prepare_enable(mine->handle) == 0 && mine->clk.count == 1,
	      "the clock is not on once");
	mine->pending = true;
	holds_lock = true;
	AX_OSAL_DEV_clk_disable_unprepare(mine->handle);
	holds_lock = false;
	CHECK(mine->clk.count == 1, "the clock stopped under a caller that cannot sleep");
}

/*
 * What one device does while the others do the same. A round counts one stop that is left to
 * the work and one late stop. The end counts one more stop that is left to the work and one
 * wait: the device goes away with its interrupt pending, and its clock is left on. A device
 * counts only one wait, so all devices go away at the same moment.
 */
static void *device(void *arg)
{
	int round;

	mine = arg;
	for (round = 0; round < ROUNDS; round++) {
		stop_with_the_interrupt_pending();
		run_late();
		CHECK(mine->clk.count == 1, "the work stopped the clock with the interrupt pending");
		mine->pending = false;
		run_late();
		CHECK(mine->clk.count == 0, "the work did not stop the clock");
	}
	stop_with_the_interrupt_pending();
	round = pthread_barrier_wait(&the_end);
	needs(round == PTHREAD_BARRIER_SERIAL_THREAD ? 0 : round, "pthread_barrier_wait()");
	mine->action(mine->action_data);
	CHECK(mine->clk.count == 1, "the clock was stopped at the end with the interrupt pending");
	CHECK(mine->messages == 2 * ROUNDS + 1, "%d messages, not %d", mine->messages,
	      2 * ROUNDS + 1);
	return NULL;
}

static void shows(const struct kernel_param *kp, long expected)
{
	long value = kmock_param_read(kp);

	CHECK(value == expected, "%s shows %ld, not %ld", kp->name, value, expected);
}

int main(void)
{
	int i;

	for (i = 0; i < DEVICES; i++) {
		mine = &boards[i];
		mine->handle = AX_OSAL_DEV_devm_clk_get(&mine->pdev, "clk");
		CHECK(mine->handle == &mine->clk && mine->action, "the clock has no entry");
	}
	mine = NULL;
	needs(pthread_barrier_init(&the_end, NULL, DEVICES), "pthread_barrier_init()");
	for (i = 0; i < DEVICES; i++)
		needs(pthread_create(&boards[i].thread, NULL, device, &boards[i]),
		      "pthread_create()");
	for (i = 0; i < DEVICES; i++)
		needs(pthread_join(boards[i].thread, NULL), "pthread_join()");
	shows(&kmock_param_clk_atomic_stops, DEVICES * (ROUNDS + 1));
	shows(&kmock_param_clk_late_stops, DEVICES * ROUNDS);
	shows(&kmock_param_clk_irq_waits, DEVICES);
	CHECK(ax_clk_owners.next == &ax_clk_owners, "a clock still has its entry at the end");
	for (i = 0; i < DEVICES; i++)
		free(boards[i].memory);
	if (atomic_read(&bad)) {
		printf("# the test with %d devices at once failed\n", DEVICES);
		return 1;
	}
	printf("ok - %d devices stop their clocks at once: the counters show all %d stops\n",
	       DEVICES, DEVICES * (ROUNDS + 1));
	return 0;
}
