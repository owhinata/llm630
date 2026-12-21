/* SPDX-License-Identifier: GPL-2.0 */
/*
 * The data that Axera's driver objects share with the OSAL. The objects are built
 * against this layout, so it must not change.
 */
#ifndef _AX_OSAL_H
#define _AX_OSAL_H

#include <linux/fs.h>
#include <linux/list.h>
#include <linux/timer.h>
#include <linux/types.h>

/* The objects were built for HZ=100; all their waiting times are in these ticks. */
#define AX_HZ 100

struct ax_handle {		/* locks, semaphores, atomics, wait queues, SRCU, tasks */
	void *p;
};

struct ax_work {
	void *work;
	void (*func)(struct ax_work *work);
};

struct ax_timer {
	struct timer_list timer;
	void (*function)(void *data);
	long data;
};

struct ax_current {
	pid_t pid;
	pid_t tgid;
	void *mm;
	char comm[16];
};

struct ax_resource {
	u64 start;
	u64 end;
	char name[32];
	u64 flags;
	u64 desc;
};

struct ax_platform_driver {
	int (*probe)(void *pdev);
	int (*remove)(void *pdev);
	void (*shutdown)(void *pdev);
	int (*pm[6])(void *pdev);	/* not used: this board does not suspend */
	const char *name;
	const struct of_device_id *of_match_table;
	void *registered;
};

struct ax_poll {
	void *poll_table;
	void *file;
	void *wait;
};

struct ax_vm {
	struct vm_area_struct *vma;
};

struct ax_fops {
	int (*open)(void *priv);
	int (*read)(char __user *buf, int size, long *offset, void *priv);
	int (*write)(const char __user *buf, int size, long *offset, void *priv);
	long (*llseek)(long offset, int whence, void *priv);
	int (*release)(void *priv);
	long (*ioctl)(unsigned int cmd, unsigned long arg, void *priv);
	unsigned int (*poll)(struct ax_poll *poll, void *priv);
	int (*mmap)(struct ax_vm *vm, unsigned long start, unsigned long end,
		    unsigned long pgoff, void *priv);
};

struct ax_dev {
	char name[48];
	void *dev;
	int minor;
	struct ax_fops *fops;
	void *pmops;
	void *private_data;
	struct ax_poll poll;
	struct ax_handle wait;
};

struct ax_file {
	struct ax_dev *dev;
	void *data;
	struct ax_poll table;
	int ref;
	unsigned int f_flags;
	struct file *file;
};

struct ax_proc {
	char name[50];
	void *entry;
	int (*open)(struct ax_proc *proc);
	int (*read)(struct ax_proc *proc);
	int (*write)(struct ax_proc *proc, const char __user *buf, int count, long long *pos);
	void *private_data;
	void *seqfile;
	struct list_head node;
	struct ax_proc *parent;
};

struct ax_devfreq_profile {
	unsigned long initial_freq;
	int polling_ms;
	int timer;
	bool is_cooling_device;
	int (*target)(void *dev, unsigned long rate, unsigned long volt);
	int (*get_dev_status)(void *dev, void *stat);
	unsigned long (*get_cur_freq)(void *dev);
	void (*exit)(void *dev);
	unsigned long *freq_table;
	int max_state;
};

int ax_osal_dev_init(void);
int ax_logctl_init(void);
void ax_logctl_exit(void);
unsigned long ax_logctl_pfn(void);
bool ax_logctl_wanted(int id, int level);

#endif
