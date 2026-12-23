/* SPDX-License-Identifier: GPL-2.0 */
/*
 * What the osal_clk.c of kernel/6.18/axera_osal and kernel/7.3/axera_osal uses of the kernel,
 * for a test on the computer. tests/osal_clk.sh puts this file in place of every <linux/...>
 * header of that file.
 * Time passes only where the code under test sleeps or the test says so. The other side of
 * these functions is in test.c, which has one thread and one device, and in count.c, which
 * has a thread for each of several devices.
 */
#ifndef TESTS_OSAL_CLK_KMOCK_H_
#define TESTS_OSAL_CLK_KMOCK_H_

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

/*
 * The one option that the file asks for. With it the kernel counts preemption, and in_atomic()
 * sees a spinlock that is held. tests/osal_clk.sh builds the test with it and without it.
 */
#ifdef CONFIG_PREEMPT_COUNT
#define KMOCK_CONFIG_PREEMPT_COUNT 1
#else
#define KMOCK_CONFIG_PREEMPT_COUNT 0
#endif
#define IS_ENABLED(option) KMOCK_##option

#define HZ 250
#define msecs_to_jiffies(ms) ((unsigned long)(ms) * HZ / 1000)
typedef long long ktime_t;	/* nanoseconds */
ktime_t ktime_get(void);
#define ktime_add_ms(kt, ms) ((kt) + (ktime_t)(ms) * 1000000)
#define ktime_after(a, b) ((a) > (b))
void usleep_range(unsigned long min, unsigned long max);

#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))

struct list_head {
	struct list_head *next, *prev;
};
#define LIST_HEAD(name) struct list_head name = { &(name), &(name) }
#define list_for_each_entry(pos, head, member)                                   \
	for (pos = container_of((head)->next, __typeof__(*pos), member);         \
	     &pos->member != (head);                                             \
	     pos = container_of(pos->member.next, __typeof__(*pos), member))
static inline void list_add(struct list_head *entry, struct list_head *head)
{
	entry->next = head->next;
	entry->prev = head;
	head->next->prev = entry;
	head->next = entry;
}
static inline void list_del(struct list_head *entry)
{
	entry->prev->next = entry->next;
	entry->next->prev = entry->prev;
}

/*
 * A lock that is taken twice, or held where the kernel may sleep, fails the test. With
 * several threads it is the mutex that keeps the others out.
 */
typedef struct {
	bool held;
	pthread_mutex_t mutex;
} spinlock_t;
#define DEFINE_SPINLOCK(name) spinlock_t name = { false, PTHREAD_MUTEX_INITIALIZER }
void kmock_lock(spinlock_t *lock);
void kmock_unlock(spinlock_t *lock);
#define spin_lock_init(lock) \
	((lock)->held = false, (void)pthread_mutex_init(&(lock)->mutex, NULL))
#define spin_lock_irqsave(lock, flags) ((flags) = 0, kmock_lock(lock))
#define spin_unlock_irqrestore(lock, flags) ((void)(flags), kmock_unlock(lock))
bool in_atomic(void);
bool irqs_disabled(void);

struct work_struct {
	void (*func)(struct work_struct *work);
};
struct delayed_work {
	struct work_struct work;
	bool queued;
	unsigned long at;	/* microseconds */
};
#define INIT_DELAYED_WORK(dwork, fn) ((dwork)->work.func = (fn), (dwork)->queued = false)
#define to_delayed_work(w) container_of(w, struct delayed_work, work)
bool schedule_delayed_work(struct delayed_work *dwork, unsigned long delay);
bool cancel_delayed_work_sync(struct delayed_work *dwork);

struct device {
	int unused;
};
struct platform_device {
	struct device dev;
};
#define GFP_KERNEL 0
void *devm_kzalloc(struct device *dev, size_t size, int flags);
void devm_kfree(struct device *dev, const void *p);
int devm_add_action_or_reset(struct device *dev, void (*action)(void *), void *data);
void kmock_log(struct device *dev, const char *text);
#define dev_warn(dev, text) kmock_log(dev, text)
#define dev_warn_ratelimited(dev, text) kmock_log(dev, text)
#define dev_info_ratelimited(dev, text) kmock_log(dev, text)
int platform_irq_count(struct platform_device *pdev);
int platform_get_irq_optional(struct platform_device *pdev, unsigned int index);

enum irqchip_irq_state {
	IRQCHIP_STATE_PENDING,
};
int irq_get_irqchip_state(unsigned int irq, enum irqchip_irq_state which, bool *state);
bool irq_has_action(unsigned int irq);
bool synchronize_hardirq(unsigned int irq);

struct clk;
#define ERR_PTR(error) ((void *)(long)(error))
#define PTR_ERR(ptr) ((long)(ptr))
#define IS_ERR(ptr) ((unsigned long)(ptr) >= (unsigned long)-4095)
#define IS_ERR_OR_NULL(ptr) (!(ptr) || IS_ERR(ptr))
struct clk *devm_clk_get(struct device *dev, const char *id);
void devm_clk_put(struct device *dev, struct clk *clk);
int clk_enable(struct clk *clk);
int clk_prepare_enable(struct clk *clk);
void clk_disable_unprepare(struct clk *clk);
bool __clk_is_enabled(struct clk *clk);
int clk_set_rate(struct clk *clk, unsigned long rate);
unsigned long clk_get_rate(struct clk *clk);

/* A number that several processors may count at once. */
typedef struct {
	int counter;
} atomic_t;
#define ATOMIC_INIT(value) { (value) }
static inline void atomic_inc(atomic_t *v)
{
	__atomic_fetch_add(&v->counter, 1, __ATOMIC_SEQ_CST);
}
static inline int atomic_read(const atomic_t *v)
{
	return __atomic_load_n(&v->counter, __ATOMIC_SEQ_CST);
}

/*
 * A parameter of the module that has its own function for reading. A test reads it as
 * /sys/module/ax_osal/parameters does: kmock_param_read(&kmock_param_<name>).
 */
#define PAGE_SIZE 4096
struct kernel_param;
struct kernel_param_ops {
	int (*set)(const char *value, const struct kernel_param *kp);
	int (*get)(char *buffer, const struct kernel_param *kp);
};
struct kernel_param {
	const char *name;
	const struct kernel_param_ops *ops;
	void *arg;
};
#define module_param_cb(name, ops, arg, perm) \
	static const struct kernel_param kmock_param_##name __attribute__((unused)) = \
		{ #name, ops, arg }
__attribute__((format(printf, 3, 4)))
static inline int scnprintf(char *buffer, size_t size, const char *format, ...)
{
	va_list args;
	int n;

	va_start(args, format);
	n = vsnprintf(buffer, size, format, args);
	va_end(args);
	if (n < 0)
		return 0;
	return (size_t)n < size ? n : (int)size - 1;
}
/* The number that the parameter shows, or -1 when it is not one line with one number. */
static inline long kmock_param_read(const struct kernel_param *kp)
{
	char page[PAGE_SIZE];
	char *end;
	int n = kp->ops->get(page, kp);
	unsigned long value;

	if (n < 2 || n >= PAGE_SIZE || page[n - 1] != '\n' || page[n] != '\0')
		return -1;
	value = strtoul(page, &end, 10);
	return end == page + n - 1 ? (long)value : -1;
}
#define MODULE_PARM_DESC(name, text)
#define EXPORT_SYMBOL(name)

#endif  /* TESTS_OSAL_CLK_KMOCK_H_ */
