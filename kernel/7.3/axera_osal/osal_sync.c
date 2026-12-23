// SPDX-License-Identifier: GPL-2.0
/* Locks, waiting, work, timers and threads for Axera's driver objects. */

#include <linux/atomic.h>
#include <linux/delay.h>
#include <linux/hrtimer.h>
#include <linux/kthread.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/percpu.h>
#include <linux/prefetch.h>
#include <linux/rtmutex.h>
#include <linux/sched/clock.h>
#include <linux/sched/signal.h>
#include <linux/semaphore.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/srcu.h>
#include <linux/timekeeping.h>
#include <linux/wait.h>
#include <linux/workqueue.h>
#include <uapi/linux/sched/types.h>

#include "ax_osal.h"

static void *ax_new(struct ax_handle *h, size_t size)
{
	if (!h)
		return NULL;
	h->p = kzalloc(size, in_atomic() || irqs_disabled() ? GFP_ATOMIC : GFP_KERNEL);
	return h->p;
}

static void ax_delete(struct ax_handle *h)
{
	if (!h)
		return;
	kfree(h->p);
	h->p = NULL;
}

static long ax_ticks_to_jiffies(unsigned long ticks)
{
	if (ticks >= INT_MAX)
		return MAX_SCHEDULE_TIMEOUT;
	return DIV_ROUND_UP(ticks * HZ, AX_HZ);
}

/* Semaphores */

int AX_OSAL_SYNC_sema_init(struct ax_handle *h, int val)
{
	struct semaphore *s = ax_new(h, sizeof(*s));

	if (!s)
		return -1;
	sema_init(s, val);
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_SYNC_sema_init);

int AX_OSAL_SYNC_sema_down(struct ax_handle *h)
{
	down(h->p);
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_SYNC_sema_down);

int AX_OSAL_SYNC_sema_down_interruptible(struct ax_handle *h)
{
	return down_interruptible(h->p);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_sema_down_interruptible);

int AX_OSAL_SYNC_sema_down_timeout(struct ax_handle *h, long timeout)
{
	return down_timeout(h->p, ax_ticks_to_jiffies(timeout));
}
EXPORT_SYMBOL(AX_OSAL_SYNC_sema_down_timeout);

void AX_OSAL_SYNC_sema_up(struct ax_handle *h)
{
	up(h->p);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_sema_up);

void AX_OSAL_SYNC_sema_destroy(struct ax_handle *h)
{
	ax_delete(h);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_sema_destroy);

/*
 * ax_cmm, ax_venc and ax_jenc have semaphores of their own and call down() and up() of the
 * kernel. Their code makes a struct semaphore of 4.19: a lock, the count and a list of those
 * who wait. Linux 7 has a pointer to the first of them in place of the list, so its
 * functions must not get these. prepare.py renames the calls to the functions here.
 */
struct ax_old_semaphore {
	raw_spinlock_t lock;
	unsigned int count;
	struct list_head wait_list;
};
static_assert(sizeof(struct ax_old_semaphore) == 24);
static_assert(offsetof(struct ax_old_semaphore, wait_list) == 8);

struct ax_old_waiter {
	struct list_head list;
	struct task_struct *task;
	bool up;
};

static int ax_old_down(struct ax_old_semaphore *sem, unsigned int state)
{
	struct ax_old_waiter waiter = { .task = current };
	unsigned long flags;
	int ret = 0;

	might_sleep();
	raw_spin_lock_irqsave(&sem->lock, flags);
	if (sem->count > 0) {
		sem->count--;
		goto out;
	}
	list_add_tail(&waiter.list, &sem->wait_list);
	for (;;) {
		if (signal_pending_state(state, current)) {
			list_del(&waiter.list);
			ret = -EINTR;
			break;
		}
		__set_current_state(state);
		raw_spin_unlock_irq(&sem->lock);
		schedule();
		raw_spin_lock_irq(&sem->lock);
		if (waiter.up)	/* ax_compat_up() took it from the list */
			break;
	}
out:
	raw_spin_unlock_irqrestore(&sem->lock, flags);
	return ret;
}

void ax_compat_down(struct ax_old_semaphore *sem)
{
	ax_old_down(sem, TASK_UNINTERRUPTIBLE);
}
EXPORT_SYMBOL(ax_compat_down);

int ax_compat_down_interruptible(struct ax_old_semaphore *sem)
{
	return ax_old_down(sem, TASK_INTERRUPTIBLE);
}
EXPORT_SYMBOL(ax_compat_down_interruptible);

void ax_compat_up(struct ax_old_semaphore *sem)
{
	struct ax_old_waiter *waiter;
	unsigned long flags;

	raw_spin_lock_irqsave(&sem->lock, flags);
	if (list_empty(&sem->wait_list)) {
		sem->count++;
	} else {
		waiter = list_first_entry(&sem->wait_list, struct ax_old_waiter, list);
		list_del(&waiter->list);
		waiter->up = true;
		wake_up_process(waiter->task);
	}
	raw_spin_unlock_irqrestore(&sem->lock, flags);
}
EXPORT_SYMBOL(ax_compat_up);

/* Mutexes */

int AX_OSAL_SYNC_mutex_init(struct ax_handle *h)
{
	struct mutex *m = ax_new(h, sizeof(*m));

	if (!m)
		return -1;
	mutex_init(m);
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_SYNC_mutex_init);

int AX_OSAL_SYNC_mutex_lock(struct ax_handle *h)
{
	mutex_lock(h->p);
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_SYNC_mutex_lock);

int AX_OSAL_SYNC_mutex_lock_interruptible(struct ax_handle *h)
{
	return mutex_lock_interruptible(h->p);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_mutex_lock_interruptible);

int AX_OSAL_SYNC_mutex_trylock(struct ax_handle *h)
{
	return mutex_trylock(h->p);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_mutex_trylock);

void AX_OSAL_SYNC_mutex_unlock(struct ax_handle *h)
{
	mutex_unlock(h->p);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_mutex_unlock);

void AX_OSAL_SYNC_mutex_destroy(struct ax_handle *h)
{
	ax_delete(h);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_mutex_destroy);

int AX_OSAL_SYNC_rt_mutex_init(struct ax_handle *h)
{
	struct rt_mutex *m = ax_new(h, sizeof(*m));

	if (!m)
		return -1;
	rt_mutex_init(m);
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_SYNC_rt_mutex_init);

void AX_OSAL_SYNC_rt_mutex_lock(struct ax_handle *h)
{
	rt_mutex_lock(h->p);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_rt_mutex_lock);

void AX_OSAL_SYNC_rt_mutex_unlock(struct ax_handle *h)
{
	rt_mutex_unlock(h->p);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_rt_mutex_unlock);

void AX_OSAL_SYNC_rt_mutex_destroy(struct ax_handle *h)
{
	ax_delete(h);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_rt_mutex_destroy);

/* Spinlocks */

int AX_OSAL_SYNC_spin_lock_init(struct ax_handle *h)
{
	spinlock_t *l = ax_new(h, sizeof(*l));

	if (!l)
		return -1;
	spin_lock_init(l);
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_SYNC_spin_lock_init);

void AX_OSAL_SYNC_spin_lock(struct ax_handle *h)
{
	spin_lock((spinlock_t *)h->p);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_spin_lock);

void AX_OSAL_SYNC_spin_unlock(struct ax_handle *h)
{
	spin_unlock((spinlock_t *)h->p);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_spin_unlock);

void AX_OSAL_SYNC_spin_lock_irqsave(struct ax_handle *h, u32 *flags)
{
	unsigned long f;

	spin_lock_irqsave((spinlock_t *)h->p, f);
	*flags = f;
}
EXPORT_SYMBOL(AX_OSAL_SYNC_spin_lock_irqsave);

void AX_OSAL_SYNC_spin_unlock_irqrestore(struct ax_handle *h, u32 *flags)
{
	unsigned long f = *flags;

	spin_unlock_irqrestore((spinlock_t *)h->p, f);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_spin_unlock_irqrestore);

void AX_OSAL_SYNC_spinLock_destory(struct ax_handle *h)
{
	ax_delete(h);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_spinLock_destory);

/* Atomics */

int AX_OSAL_SYNC_atomic_init(struct ax_handle *h)
{
	return ax_new(h, sizeof(atomic_t)) ? 0 : -1;
}
EXPORT_SYMBOL(AX_OSAL_SYNC_atomic_init);

int AX_OSAL_SYNC_atomic_read(struct ax_handle *h)
{
	return atomic_read((atomic_t *)h->p);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_atomic_read);

void AX_OSAL_SYNC_atomic_set(struct ax_handle *h, int val)
{
	atomic_set((atomic_t *)h->p, val);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_atomic_set);

int AX_OSAL_SYNC_atomic_inc_return(struct ax_handle *h)
{
	return atomic_inc_return((atomic_t *)h->p);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_atomic_inc_return);

int AX_OSAL_SYNC_atomic_dec_return(struct ax_handle *h)
{
	return atomic_dec_return((atomic_t *)h->p);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_atomic_dec_return);

int AX_OSAL_SYNC_atomic_cmpxchg(struct ax_handle *h, int old, int new)
{
	return atomic_cmpxchg((atomic_t *)h->p, old, new);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_atomic_cmpxchg);

bool AX_OSAL_SYNC_atomic_try_cmpxchg(struct ax_handle *h, int *old, int new)
{
	return atomic_try_cmpxchg((atomic_t *)h->p, old, new);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_atomic_try_cmpxchg);

void AX_OSAL_SYNC_atomic_destroy(struct ax_handle *h)
{
	ax_delete(h);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_atomic_destroy);

void AX_OSAL_SYNC_mb(void)
{
	mb();
}
EXPORT_SYMBOL(AX_OSAL_SYNC_mb);

void AX_OSAL_SYNC_rmb(void)
{
	rmb();
}
EXPORT_SYMBOL(AX_OSAL_SYNC_rmb);

void AX_OSAL_SYNC_wmb(void)
{
	wmb();
}
EXPORT_SYMBOL(AX_OSAL_SYNC_wmb);

/* SRCU, per-CPU counters, prefetching */

int AX_OSAL_init_srcu_struct(struct ax_handle *h)
{
	struct srcu_struct *s = ax_new(h, sizeof(*s));

	if (!s)
		return -1;
	if (init_srcu_struct(s)) {
		ax_delete(h);
		return -1;
	}
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_init_srcu_struct);

void AX_OSAL_cleanup_srcu_struct(struct ax_handle *h)
{
	if (!h || !h->p)
		return;
	cleanup_srcu_struct(h->p);
	ax_delete(h);
}
EXPORT_SYMBOL(AX_OSAL_cleanup_srcu_struct);

int AX_OSAL_srcu_read_lock(struct ax_handle *h)
{
	return h && h->p ? srcu_read_lock((struct srcu_struct *)h->p) : -1;
}
EXPORT_SYMBOL(AX_OSAL_srcu_read_lock);

void AX_OSAL_srcu_read_unlock(struct ax_handle *h, int idx)
{
	if (h && h->p)
		srcu_read_unlock((struct srcu_struct *)h->p, idx);
}
EXPORT_SYMBOL(AX_OSAL_srcu_read_unlock);

void AX_OSAL_synchronize_srcu(struct ax_handle *h)
{
	if (h && h->p)
		synchronize_srcu(h->p);
}
EXPORT_SYMBOL(AX_OSAL_synchronize_srcu);

unsigned int __percpu *AX_OSAL_alloc_percpu_u32(void)
{
	return alloc_percpu(unsigned int);
}
EXPORT_SYMBOL(AX_OSAL_alloc_percpu_u32);

unsigned int *AX_OSAL_this_cpu_ptr_u32(unsigned int __percpu *ptr)
{
	return this_cpu_ptr(ptr);
}
EXPORT_SYMBOL(AX_OSAL_this_cpu_ptr_u32);

unsigned int *AX_OSAL_per_cpu_ptr_u32(unsigned int __percpu *ptr, int cpu)
{
	return per_cpu_ptr(ptr, cpu);
}
EXPORT_SYMBOL(AX_OSAL_per_cpu_ptr_u32);

void AX_OSAL_free_percpu_u32(unsigned int __percpu *ptr)
{
	free_percpu(ptr);
}
EXPORT_SYMBOL(AX_OSAL_free_percpu_u32);

void AX_OSAL_prefetch(void *addr)
{
	prefetch(addr);
}
EXPORT_SYMBOL(AX_OSAL_prefetch);

void AX_OSAL_prefetchw(void *addr)
{
	prefetchw(addr);
}
EXPORT_SYMBOL(AX_OSAL_prefetchw);

/*
 * Wait queues. The objects contain the loops that call the __AX_OSAL_SYNC_wait_*
 * functions until the condition holds; each call sleeps at most once.
 */

int AX_OSAL_SYNC_waitqueue_init(struct ax_handle *h)
{
	wait_queue_head_t *wq = ax_new(h, sizeof(*wq));

	if (!wq)
		return -1;
	init_waitqueue_head(wq);
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_SYNC_waitqueue_init);

void AX_OSAL_SYNC_wait_destroy(struct ax_handle *h)
{
	ax_delete(h);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_wait_destroy);

void AX_OSAL_SYNC_wakeup(struct ax_handle *h, void *key)
{
	if (h->p)
		wake_up_all((wait_queue_head_t *)h->p);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_wakeup);

void AX_OSAL_SYNC_wake_up_interruptible(struct ax_handle *h, void *key)
{
	if (h->p)
		wake_up_interruptible((wait_queue_head_t *)h->p);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_wake_up_interruptible);

void AX_OSAL_SYNC_wake_up_interruptible_all(struct ax_handle *h, void *key)
{
	if (h->p)
		wake_up_interruptible_all((wait_queue_head_t *)h->p);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_wake_up_interruptible_all);

static long ax_jiffies_to_ticks(unsigned long j)
{
	return j >= INT_MAX ? INT_MAX : DIV_ROUND_UP(j * AX_HZ, HZ);
}

/* Returns the rest of the timeout, or -ERESTARTSYS after a signal. */
static long ax_wait(struct ax_handle *h, int (*func)(void *), void *param,
		    int state, long timeout, bool *met)
{
	wait_queue_head_t *wq = h ? h->p : NULL;
	DEFINE_WAIT(wait);
	long ret = timeout;

	*met = false;
	if (!wq)
		return -1;
	prepare_to_wait(wq, &wait, state);
	if (func && func(param)) {
		*met = true;
	} else {
		if (!signal_pending_state(state, current))
			ret = schedule_timeout(timeout);
		if (signal_pending_state(state, current))
			ret = -ERESTARTSYS;
	}
	finish_wait(wq, &wait);
	return ret;
}

unsigned int __AX_OSAL_SYNC_wait_uninterruptible(struct ax_handle *h, int (*func)(void *),
						 void *param)
{
	bool met;
	long ret = ax_wait(h, func, param, TASK_UNINTERRUPTIBLE, MAX_SCHEDULE_TIMEOUT, &met);

	return ret < 0 ? ret : 0;
}
EXPORT_SYMBOL(__AX_OSAL_SYNC_wait_uninterruptible);

unsigned int __AX_OSAL_SYNC_wait_interruptible(struct ax_handle *h, int (*func)(void *),
					       void *param)
{
	bool met;
	long ret = ax_wait(h, func, param, TASK_INTERRUPTIBLE, MAX_SCHEDULE_TIMEOUT, &met);

	/* -2 tells the loop that the condition already holds. */
	return met ? -2 : ret < 0 ? ret : 0;
}
EXPORT_SYMBOL(__AX_OSAL_SYNC_wait_interruptible);

unsigned int __AX_OSAL_SYNC_wait_uninterruptible_timeout(struct ax_handle *h,
							 int (*func)(void *), void *param,
							 unsigned long timeout)
{
	bool met;
	long ret = ax_wait(h, func, param, TASK_UNINTERRUPTIBLE, ax_ticks_to_jiffies(timeout),
			   &met);

	return met ? timeout : ret < 0 ? ret : ax_jiffies_to_ticks(ret);
}
EXPORT_SYMBOL(__AX_OSAL_SYNC_wait_uninterruptible_timeout);

unsigned int __AX_OSAL_SYNC_wait_interruptible_timeout(struct ax_handle *h,
						       int (*func)(void *), void *param,
						       unsigned long timeout)
{
	bool met;
	long ret = ax_wait(h, func, param, TASK_INTERRUPTIBLE, ax_ticks_to_jiffies(timeout),
			   &met);

	return met ? timeout : ret < 0 ? ret : ax_jiffies_to_ticks(ret);
}
EXPORT_SYMBOL(__AX_OSAL_SYNC_wait_interruptible_timeout);

/* Work */

struct ax_work_item {
	struct delayed_work work;
	struct ax_work *owner;
};

static void ax_work_run(struct work_struct *w)
{
	struct ax_work_item *item = container_of(to_delayed_work(w), struct ax_work_item, work);

	if (item->owner->func)
		item->owner->func(item->owner);
}

int AX_OSAL_SYNC_init_delayed_work(struct ax_work *work, void (*func)(struct ax_work *))
{
	struct ax_work_item *item = kzalloc(sizeof(*item), GFP_ATOMIC);

	if (!item)
		return -1;
	INIT_DELAYED_WORK(&item->work, ax_work_run);
	item->owner = work;
	work->work = item;
	work->func = func;
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_SYNC_init_delayed_work);

int AX_OSAL_SYNC_init_work(struct ax_work *work, void (*func)(struct ax_work *))
{
	return AX_OSAL_SYNC_init_delayed_work(work, func);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_init_work);

int AX_OSAL_SYNC_schedule_delayed_work(struct ax_work *work, unsigned long delay)
{
	struct ax_work_item *item = work ? work->work : NULL;

	return item ? schedule_delayed_work(&item->work, ax_ticks_to_jiffies(delay)) : 0;
}
EXPORT_SYMBOL(AX_OSAL_SYNC_schedule_delayed_work);

int AX_OSAL_SYNC_schedule_work(struct ax_work *work)
{
	return AX_OSAL_SYNC_schedule_delayed_work(work, 0);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_schedule_work);

int AX_OSAL_SYNC_cancel_delayed_work(struct ax_work *work)
{
	struct ax_work_item *item = work ? work->work : NULL;

	return item ? cancel_delayed_work(&item->work) : 0;
}
EXPORT_SYMBOL(AX_OSAL_SYNC_cancel_delayed_work);

int AX_OSAL_SYNC_cancel_delayed_work_sync(struct ax_work *work)
{
	struct ax_work_item *item = work ? work->work : NULL;

	return item ? cancel_delayed_work_sync(&item->work) : 0;
}
EXPORT_SYMBOL(AX_OSAL_SYNC_cancel_delayed_work_sync);

void AX_OSAL_SYNC_destroy_delayed_work(struct ax_work *work)
{
	struct ax_work_item *item = work ? work->work : NULL;

	if (!item)
		return;
	/* A work may destroy itself; then it must not wait for its own end. */
	if (current_work() == &item->work.work)
		cancel_delayed_work(&item->work);
	else
		cancel_delayed_work_sync(&item->work);
	work->work = NULL;
	kfree(item);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_destroy_delayed_work);

void AX_OSAL_SYNC_destroy_work(struct ax_work *work)
{
	AX_OSAL_SYNC_destroy_delayed_work(work);
}
EXPORT_SYMBOL(AX_OSAL_SYNC_destroy_work);

/* Timers */

static void ax_timer_run(struct timer_list *t)
{
	struct ax_timer *timer = container_of(t, struct ax_timer, timer);

	if (timer->function)
		timer->function((void *)timer->data);
}

struct ax_timer *AX_OSAL_TMR_alloc_timers(void (*function)(void *), unsigned long data)
{
	struct ax_timer *timer = kzalloc(sizeof(*timer), GFP_KERNEL);

	if (timer) {
		timer->function = function;
		timer->data = data;
	}
	return timer;
}
EXPORT_SYMBOL(AX_OSAL_TMR_alloc_timers);

int AX_OSAL_TMR_init_timers(struct ax_timer *timer)
{
	if (!timer)
		return -1;
	timer_setup(&timer->timer, ax_timer_run, 0);
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_TMR_init_timers);

unsigned int AX_OSAL_TMR_mod_timer(struct ax_timer *timer, unsigned long ms)
{
	if (!timer || !timer->function || !ms)
		return -1;
	return mod_timer(&timer->timer, jiffies + msecs_to_jiffies(ms));
}
EXPORT_SYMBOL(AX_OSAL_TMR_mod_timer);

unsigned int AX_OSAL_TMR_del_timer(struct ax_timer *timer)
{
	return timer ? timer_delete(&timer->timer) : -1;
}
EXPORT_SYMBOL(AX_OSAL_TMR_del_timer);

int AX_OSAL_TMR_destory_timer(struct ax_timer *timer)
{
	if (timer) {
		timer_delete_sync(&timer->timer);
		kfree(timer);
	}
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_TMR_destory_timer);

struct ax_hrtimer {
	struct hrtimer timer;
	ktime_t delay;
	int (*function)(void *data);
	void *data;
};

static enum hrtimer_restart ax_hrtimer_run(struct hrtimer *t)
{
	struct ax_hrtimer *timer = container_of(t, struct ax_hrtimer, timer);

	if (!timer->function(timer->data))
		return HRTIMER_NORESTART;
	hrtimer_forward_now(t, timer->delay);
	return HRTIMER_RESTART;
}

void *AX_OSAL_DEV_hrtimer_alloc(unsigned long us, int (*function)(void *), void *data)
{
	struct ax_hrtimer *timer = kzalloc(sizeof(*timer), GFP_KERNEL);

	if (!timer)
		return NULL;
	hrtimer_setup(&timer->timer, ax_hrtimer_run, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	timer->delay = us_to_ktime(us);
	timer->function = function;
	timer->data = data;
	return timer;
}
EXPORT_SYMBOL(AX_OSAL_DEV_hrtimer_alloc);

int AX_OSAL_DEV_hrtimer_start(void *p)
{
	struct ax_hrtimer *timer = p;

	if (!timer)
		return -1;
	hrtimer_start(&timer->timer, timer->delay, HRTIMER_MODE_REL);
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_DEV_hrtimer_start);

int AX_OSAL_DEV_hrtimer_stop(void *p)
{
	struct ax_hrtimer *timer = p;

	if (timer)
		hrtimer_try_to_cancel(&timer->timer);
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_DEV_hrtimer_stop);

void AX_OSAL_DEV_hrtimer_destroy(void *p)
{
	struct ax_hrtimer *timer = p;

	if (!timer)
		return;
	hrtimer_cancel(&timer->timer);
	kfree(timer);
}
EXPORT_SYMBOL(AX_OSAL_DEV_hrtimer_destroy);

/* Time */

long AX_OSAL_DEV_usleep(unsigned long us)
{
	usleep_range(us, us + us / 16 + 5);
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_DEV_usleep);

unsigned long AX_OSAL_TM_msleep(unsigned int ms)
{
	msleep(ms);
	return ms;
}
EXPORT_SYMBOL(AX_OSAL_TM_msleep);

void AX_OSAL_TM_udelay(unsigned int us)
{
	if (us >= 1000)
		mdelay(us / 1000);
	udelay(us % 1000);
}
EXPORT_SYMBOL(AX_OSAL_TM_udelay);

void AX_OSAL_TM_mdelay(unsigned int ms)
{
	mdelay(ms);
}
EXPORT_SYMBOL(AX_OSAL_TM_mdelay);

long AX_OSAL_TM_msecs_to_jiffies(long ms)
{
	return ms < 0 ? INT_MAX : DIV_ROUND_UP(ms * AX_HZ, 1000);
}
EXPORT_SYMBOL(AX_OSAL_TM_msecs_to_jiffies);

unsigned int AX_OSAL_TM_jiffies_to_msecs(unsigned long j)
{
	return j * 1000 / AX_HZ;
}
EXPORT_SYMBOL(AX_OSAL_TM_jiffies_to_msecs);

u64 AX_OSAL_TM_sched_clock(void)
{
	return sched_clock();
}
EXPORT_SYMBOL(AX_OSAL_TM_sched_clock);

u64 AX_OSAL_TM_get_microseconds(void)
{
	return div_u64(sched_clock(), 1000);
}
EXPORT_SYMBOL(AX_OSAL_TM_get_microseconds);

void AX_OSAL_TM_do_gettimeofday(long *tv)	/* seconds, microseconds */
{
	struct timespec64 now;

	ktime_get_real_ts64(&now);
	tv[0] = now.tv_sec;
	tv[1] = now.tv_nsec / 1000;
}
EXPORT_SYMBOL(AX_OSAL_TM_do_gettimeofday);

void AX_OSAL_TM_ktime_get_real_ts64(struct timespec64 *ts)
{
	ktime_get_real_ts64(ts);
}
EXPORT_SYMBOL(AX_OSAL_TM_ktime_get_real_ts64);

/* Threads */

struct ax_handle *AX_OSAL_TASK_kthread_run(int (*thread)(void *), void *data, const char *name)
{
	struct ax_handle *h = kzalloc(sizeof(*h), GFP_KERNEL);
	struct task_struct *task;

	if (!h)
		return NULL;
	task = kthread_run(thread, data, "%s", name);
	if (IS_ERR(task)) {
		kfree(h);
		return NULL;
	}
	h->p = task;
	return h;
}
EXPORT_SYMBOL(AX_OSAL_TASK_kthread_run);

struct ax_handle *AX_OSAL_TASK_kthread_create_ex(int (*thread)(void *), void *data,
						 const char *name, int priority)
{
	return AX_OSAL_TASK_kthread_run(thread, data, name);
}
EXPORT_SYMBOL(AX_OSAL_TASK_kthread_create_ex);

int AX_OSAL_TASK_kthread_stop(struct ax_handle *h, unsigned int stop)
{
	if (!h)
		return -1;
	if (stop)
		kthread_stop(h->p);
	kfree(h);
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_TASK_kthread_stop);

bool AX_OSAL_TASK_kthread_should_stop(void)
{
	return kthread_should_stop();
}
EXPORT_SYMBOL(AX_OSAL_TASK_kthread_should_stop);

void AX_OSAL_TASK_schedule(void)
{
	schedule();
}
EXPORT_SYMBOL(AX_OSAL_TASK_schedule);

void AX_OSAL_set_current_state(int state)
{
	set_current_state(state);
}
EXPORT_SYMBOL(AX_OSAL_set_current_state);

int AX_OSAL_sched_setscheduler(struct ax_handle *h, int policy, const int *priority)
{
	struct sched_attr attr = {
		.size = sizeof(attr),
		.sched_policy = policy,
		.sched_priority = *priority,
	};

	return sched_setattr_nocheck(h->p, &attr);
}
EXPORT_SYMBOL(AX_OSAL_sched_setscheduler);

void AX_OSAL_get_current(struct ax_current *c)
{
	c->pid = current->pid;
	c->tgid = current->tgid;
	c->mm = current->mm;
	memcpy(c->comm, current->comm, sizeof(c->comm));
}
EXPORT_SYMBOL(AX_OSAL_get_current);
