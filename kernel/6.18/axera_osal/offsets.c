// SPDX-License-Identifier: GPL-2.0
/* Tells prepare.py where this kernel keeps a task's number. */

#include <linux/sched.h>

static const u32 offsets[] __used __section(".ax_offsets") = {
	offsetof(struct task_struct, pid),
};
