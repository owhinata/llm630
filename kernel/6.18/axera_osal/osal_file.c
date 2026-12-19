// SPDX-License-Identifier: GPL-2.0
/*
 * Device files for Axera's video and JPEG encoders. These two drivers register their files
 * at the kernel itself, so their code has the layouts of 4.19's structures in it. They get
 * such structures here, with the few members that they use.
 */

#include <linux/bitops.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/io.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/poll.h>
#include <linux/slab.h>

/* struct file */
struct ax_old_file {
	u8 unused0[192];
	void *private_data;
	u8 unused1[56];
	struct file *file;	/* ours, after the end of the old structure */
};
static_assert(offsetof(struct ax_old_file, private_data) == 192);

/* struct vm_area_struct */
struct ax_old_vma {
	unsigned long vm_start;
	unsigned long vm_end;
	u8 unused0[56];
	u64 vm_page_prot;
	u8 unused1[64];
	const void *vm_ops;
	unsigned long vm_pgoff;
	struct ax_old_file *vm_file;
	u8 unused2[64];
	struct vm_area_struct *vma;	/* ours */
};
static_assert(offsetof(struct ax_old_vma, vm_page_prot) == 72);
static_assert(offsetof(struct ax_old_vma, vm_ops) == 144);
static_assert(offsetof(struct ax_old_vma, vm_pgoff) == 152);

/* struct file_operations */
struct ax_old_fops {
	void *unused0[8];
	__poll_t (*poll)(struct ax_old_file *file, poll_table *table);
	long (*unlocked_ioctl)(struct ax_old_file *file, unsigned int cmd, unsigned long arg);
	void *compat_ioctl;
	int (*mmap)(struct ax_old_file *file, struct ax_old_vma *vma);
	unsigned long mmap_supported_flags;
	int (*open)(struct inode *inode, struct ax_old_file *file);
	void *flush;
	int (*release)(struct inode *inode, struct ax_old_file *file);
};
static_assert(offsetof(struct ax_old_fops, release) == 120);

static const struct ax_old_fops *ax_old_fops[CHRDEV_MAJOR_MAX];

static const struct ax_old_fops *ax_fops_of(struct file *file)
{
	return ax_old_fops[imajor(file_inode(file))];
}

static int ax_old_open(struct inode *inode, struct file *file)
{
	const struct ax_old_fops *fops = ax_fops_of(file);
	struct ax_old_file *old;
	int ret = 0;

	if (!fops)
		return -ENODEV;
	old = kzalloc(sizeof(*old), GFP_KERNEL);
	if (!old)
		return -ENOMEM;
	old->file = file;
	file->private_data = old;
	if (fops->open)
		ret = fops->open(inode, old);
	if (ret)
		kfree(old);
	return ret;
}

static int ax_old_release(struct inode *inode, struct file *file)
{
	const struct ax_old_fops *fops = ax_fops_of(file);
	int ret = 0;

	if (fops->release)
		ret = fops->release(inode, file->private_data);
	kfree(file->private_data);
	return ret;
}

static long ax_old_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	const struct ax_old_fops *fops = ax_fops_of(file);

	return fops->unlocked_ioctl ? fops->unlocked_ioctl(file->private_data, cmd, arg) : -ENOTTY;
}

struct ax_old_poll {
	poll_table table;	/* what the driver calls */
	poll_table *real;
};

static void ax_old_poll_wait(struct file *old, wait_queue_head_t *head, poll_table *table)
{
	struct ax_old_poll *p = container_of(table, struct ax_old_poll, table);

	poll_wait(((struct ax_old_file *)old)->file, head, p->real);
}

static __poll_t ax_old_poll(struct file *file, poll_table *table)
{
	const struct ax_old_fops *fops = ax_fops_of(file);
	struct ax_old_poll p = { .real = table };

	if (!fops->poll)
		return DEFAULT_POLLMASK;
	init_poll_funcptr(&p.table, ax_old_poll_wait);
	p.table._key = table ? table->_key : ~(__poll_t)0;
	return fops->poll(file->private_data, &p.table);
}

static int ax_old_mmap(struct file *file, struct vm_area_struct *vma)
{
	const struct ax_old_fops *fops = ax_fops_of(file);
	struct ax_old_vma old = {
		.vm_start = vma->vm_start,
		.vm_end = vma->vm_end,
		.vm_page_prot = pgprot_val(vma->vm_page_prot),
		.vm_pgoff = vma->vm_pgoff,
		.vm_file = file->private_data,
		.vma = vma,
	};

	/* The vm_ops that the driver sets are empty. */
	return fops->mmap ? fops->mmap(file->private_data, &old) : -ENODEV;
}

static const struct file_operations ax_old_file_ops = {
	.owner = THIS_MODULE,
	.open = ax_old_open,
	.release = ax_old_release,
	.unlocked_ioctl = ax_old_ioctl,
	.poll = ax_old_poll,
	.mmap = ax_old_mmap,
};

int ax_compat___register_chrdev(unsigned int major, unsigned int first, unsigned int count,
				const char *name, const struct ax_old_fops *fops)
{
	int ret = __register_chrdev(major, first, count, name, &ax_old_file_ops);

	if (ret >= 0)
		ax_old_fops[major ? major : ret] = fops;
	return ret;
}
EXPORT_SYMBOL(ax_compat___register_chrdev);

/*
 * The old protection bits choose memory types by numbers that mean others now. The encoders
 * map only their registers.
 */
int ax_compat_remap_pfn_range(struct ax_old_vma *old, unsigned long at, unsigned long pfn,
			      unsigned long size, u64 prot)
{
	struct vm_area_struct *vma = old->vma;

	if (pfn_valid(pfn))
		return -EINVAL;
	return io_remap_pfn_range(vma, at, pfn, size, pgprot_noncached(vma->vm_page_prot));
}
EXPORT_SYMBOL(ax_compat_remap_pfn_range);

struct class *ax_compat___class_create(struct module *owner, const char *name, void *key)
{
	return class_create(name);
}
EXPORT_SYMBOL(ax_compat___class_create);

void ax_compat___iounmap(void __iomem *addr)
{
	iounmap(addr);
}
EXPORT_SYMBOL(ax_compat___iounmap);

unsigned long ax_compat_find_next_bit(const unsigned long *map, unsigned long size,
				      unsigned long from)
{
	return find_next_bit(map, size, from);
}
EXPORT_SYMBOL(ax_compat_find_next_bit);

unsigned long ax_compat_find_next_zero_bit(const unsigned long *map, unsigned long size,
					   unsigned long from)
{
	return find_next_zero_bit(map, size, from);
}
EXPORT_SYMBOL(ax_compat_find_next_zero_bit);
