// SPDX-License-Identifier: GPL-2.0
/* Tells prepare.py where this kernel keeps what Axera's objects read from a task. */

#include <linux/sched.h>

static const u32 offsets[] __used __section(".ax_offsets") = {
	offsetof(struct task_struct, pid),
	offsetof(struct task_struct, tgid),
	offsetof(struct task_struct, thread_info.preempt.count),
};
