/* SPDX-License-Identifier: GPL-2.0 */
/*
 * What the osal_clk.c of kernel/6.18/axera_osal and kernel/7.3/axera_osal uses of the kernel,
 * for a test on the computer. tests/osal_clk.sh puts this file in place of every <linux/...>
 * header of that file.
 * There is one thread, and time passes only where the code under test sleeps or the test
 * says so. test.c has the other side of these functions.
 */
#ifndef TESTS_OSAL_CLK_KMOCK_H_
#define TESTS_OSAL_CLK_KMOCK_H_

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>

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

/* A lock that is taken twice, or held where the kernel may sleep, fails the test. */
typedef struct {
	bool held;
} spinlock_t;
#define DEFINE_SPINLOCK(name) spinlock_t name
void kmock_lock(spinlock_t *lock);
void kmock_unlock(spinlock_t *lock);
#define spin_lock_init(lock) ((lock)->held = false)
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

#define module_param(name, type, perm)
#define MODULE_PARM_DESC(name, text)
#define EXPORT_SYMBOL(name)

#endif  /* TESTS_OSAL_CLK_KMOCK_H_ */
