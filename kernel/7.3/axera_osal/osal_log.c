// SPDX-License-Identifier: GPL-2.0
/*
 * /proc/ax_proc/logctl: how much Axera's drivers and libraries write to the log, for each
 * of their modules. Axera's 4.19 kernel has it (fs/proc/axlogctl.c, kernel/printk/ax_printk.c);
 * this one keeps its interface.
 *
 * Everything is in one page. libax_sys gets its physical address with an ioctl, maps it
 * through /dev/mem and the first program fills in the names and levels of
 * /etc/ax_syslog.conf. The drivers' messages (ax_printk) are compared with the kernel levels;
 * the libraries compare theirs with the user levels. People read and change it with cat and
 * echo, and so do libax_ae, libax_awb and libax_af.
 *
 * Unlike 4.19 the page has no kernel addresses: programs can read it.
 */

#include <linux/io.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>

#include "ax_osal.h"

static int log_level = 4;
module_param(log_level, int, 0444);
/* Until the first program reads /etc/ax_syslog.conf */
MODULE_PARM_DESC(log_level, "Most detailed level of the messages (3: errors, 7: all)");

/* The layout of 4.19, which the libraries use. */
struct axlogctl_mem_cfg {
	unsigned long phyaddr;
	unsigned long kviraddr;		/* 0 here */
	unsigned long klvladdr;		/* 0 here */
	unsigned long uviraddr;		/* written by the libraries */
	unsigned long ulvladdr;		/* written by the libraries */
	unsigned long mem_size;
	unsigned char ulog_state;	/* 0: off, 1: on */
	unsigned char klog_state;
	unsigned char level_min;
	unsigned char level_max;
	unsigned char ulog_target;	/* see targets[] */
	unsigned char max_id;
	char config[128];
};

struct axlog_lvl_info {
	char name[12];
	unsigned char id;
	unsigned char level;		/* user */
	unsigned char klevel;		/* kernel */
};

#define AX_LOGCTL_GET_MEM_CFG _IOWR('L', 0, struct axlogctl_mem_cfg *)
#define AX_LOG_MAX_ID 255

static const char *const targets[] = { NULL, "console", "file", "null" };

static struct axlogctl_mem_cfg *cfg;
static struct axlog_lvl_info *levels;
static DEFINE_MUTEX(logctl_lock);

/* For ax_mem_allowed(): the page that programs may map. */
unsigned long ax_logctl_pfn(void)
{
	return cfg ? PHYS_PFN(virt_to_phys(cfg)) : ULONG_MAX;
}

bool ax_logctl_wanted(int id, int level)
{
	if (!cfg)
		return level <= log_level;
	if (!READ_ONCE(cfg->klog_state) || id < 0 || id >= READ_ONCE(cfg->max_id))
		return false;
	return level <= READ_ONCE(levels[id].klevel);
}

static int logctl_show(struct seq_file *s, void *unused)
{
	unsigned char target = cfg->ulog_target;
	int i;

	seq_puts(s, "*************  Axera log control ************\n");
	seq_puts(s, "Usage:\n");
	seq_puts(s, "  echo [ulog/klog] [id] [level] > /proc/ax_proc/logctl\n");
	seq_puts(s, "  ulog: user log klog: kernel log\n");
	seq_printf(s, "       id: [0-%u, all] level: [0-7])\n", cfg->max_id - 1);
	seq_puts(s, "  echo ulog/klog [on, off] > /proc/ax_proc/logctl\n");
	seq_puts(s, "  echo ulog [file, console, null] > /proc/ax_proc/logctl(user log only)\n");
	seq_puts(s, "--------------------------------------------\n");
	seq_printf(s, "  klog_state:  %s\n", cfg->klog_state ? "on" : "off");
	seq_printf(s, "  ulog_state:  %s\n", cfg->ulog_state ? "on" : "off");
	if (target > 0 && target < ARRAY_SIZE(targets))
		seq_printf(s, "  ulog_target: %s\n", targets[target]);
	seq_puts(s, "--------------------------------------------\n");
	/* libax_ae reads its level as the third word of the line with its id. */
	seq_printf(s, "  %8s  %4s  %8s  %8s\n", "module", "id", "level(U)", "level(K)");
	for (i = 0; i < cfg->max_id; i++) {
		char name[sizeof(levels[i].name) + 1];

		strscpy(name, levels[i].name, sizeof(name));
		if (name[0])
			seq_printf(s, "  %8s  %4u  %4u  %8u\n", name, levels[i].id,
				   levels[i].level, levels[i].klevel);
	}
	return 0;
}

static int logctl_open(struct inode *inode, struct file *file)
{
	return single_open(file, logctl_show, NULL);
}

static int set_state(bool user, const char *word)
{
	unsigned char *state = user ? &cfg->ulog_state : &cfg->klog_state;
	int i;

	if (!strcmp(word, "on") || !strcmp(word, "off")) {
		WRITE_ONCE(*state, word[1] == 'n');
		return 0;
	}
	for (i = 1; user && i < ARRAY_SIZE(targets); i++) {
		if (!strcmp(word, targets[i])) {
			WRITE_ONCE(cfg->ulog_target, i);
			return 0;
		}
	}
	return -EINVAL;
}

static int set_level(bool user, const char *which, unsigned int level)
{
	unsigned int id, first, last;

	if (level > 7)
		return -EINVAL;
	if (!strcmp(which, "all")) {
		first = 0;
		last = cfg->max_id;
	} else if (!kstrtouint(which, 10, &id) && id < cfg->max_id) {
		first = id;
		last = id + 1;
	} else {
		return -EINVAL;
	}
	for (id = first; id < last; id++)
		WRITE_ONCE(*(user ? &levels[id].level : &levels[id].klevel), level);
	return 0;
}

/* "ulog on", "klog off", "ulog console", "ulog 42 5", "klog all 3" */
static ssize_t logctl_write(struct file *file, const char __user *buf, size_t count,
			    loff_t *pos)
{
	char line[64], type[8], which[8];
	unsigned int level;
	int words, ret;
	bool user;

	if (count >= sizeof(line))
		return -EINVAL;
	if (copy_from_user(line, buf, count))
		return -EFAULT;
	line[count] = '\0';
	words = sscanf(line, "%7s %7s %u", type, which, &level);
	if (words < 2 || (strcmp(type, "ulog") && strcmp(type, "klog")))
		return -EINVAL;
	user = type[0] == 'u';
	mutex_lock(&logctl_lock);
	ret = words == 2 ? set_state(user, which) : set_level(user, which, level);
	mutex_unlock(&logctl_lock);
	return ret ? ret : count;
}

static long logctl_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	if (cmd != AX_LOGCTL_GET_MEM_CFG)
		return -ENOTTY;
	return copy_to_user((void __user *)arg, cfg, sizeof(*cfg)) ? -EFAULT : 0;
}

static const struct proc_ops logctl_ops = {
	.proc_open = logctl_open,
	.proc_read = seq_read,
	.proc_write = logctl_write,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
	.proc_ioctl = logctl_ioctl,
};

/*
 * Makes the page and /proc/ax_proc/logctl. The page is never freed, so a mapping cannot
 * outlive it. udev gives the file to the group axera (rootfs/files/etc/udev/rules.d).
 */
int ax_logctl_init(void)
{
	int level = clamp(log_level, 0, 7), i;

	BUILD_BUG_ON(sizeof(struct axlogctl_mem_cfg) != 0xb8);
	BUILD_BUG_ON(sizeof(struct axlog_lvl_info) != 15);
	BUILD_BUG_ON(sizeof(struct axlogctl_mem_cfg) +
		     (AX_LOG_MAX_ID + 1) * sizeof(struct axlog_lvl_info) > PAGE_SIZE);

	cfg = (void *)get_zeroed_page(GFP_KERNEL);
	if (!cfg)
		return -ENOMEM;
	levels = (void *)(cfg + 1);
	cfg->phyaddr = virt_to_phys(cfg);
	cfg->mem_size = PAGE_SIZE;
	cfg->ulog_state = 1;
	cfg->klog_state = 1;
	cfg->level_max = 7;
	cfg->ulog_target = 1;		/* console */
	cfg->max_id = AX_LOG_MAX_ID;
	strscpy(cfg->config, "/etc/ax_syslog.conf", sizeof(cfg->config));
	for (i = 0; i <= AX_LOG_MAX_ID; i++) {
		levels[i].level = level;
		levels[i].klevel = level;
	}
	if (!proc_create("ax_proc/logctl", 0644, NULL, &logctl_ops)) {
		free_page((unsigned long)cfg);
		cfg = NULL;
		return -ENOMEM;
	}
	return 0;
}

void ax_logctl_exit(void)
{
	remove_proc_entry("ax_proc/logctl", NULL);
}
