// SPDX-License-Identifier: GPL-2.0
/* Device files, platform devices, memory and I2C for Axera's driver objects. */

#include <linux/atomic.h>
#include <linux/capability.h>
#include <linux/cdev.h>
#include <linux/clk.h>
#include <linux/clk-provider.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/devfreq.h>
#include <linux/hrtimer.h>
#include <linux/i2c.h>
#include <linux/idr.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm_opp.h>
#include <linux/poll.h>
#include <linux/proc_fs.h>
#include <linux/reset.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/vmalloc.h>
#include <linux/workqueue.h>

#include "ax_osal.h"

int AX_OSAL_SYNC_waitqueue_init(struct ax_handle *h);
void AX_OSAL_SYNC_wait_destroy(struct ax_handle *h);

/* Device files: /dev/<name>, all with one major number as on the stock kernel. */

#define AX_MAJOR 218
#define AX_MINORS 2048

static const struct class ax_class = { .name = "ax_osal_class" };
static struct cdev ax_cdev;
static DEFINE_IDR(ax_devs);
static DEFINE_MUTEX(ax_devs_lock);

static int ax_open(struct inode *inode, struct file *file)
{
	struct ax_file *f;
	struct ax_dev *dev;
	int ret = 0;

	mutex_lock(&ax_devs_lock);
	dev = idr_find(&ax_devs, iminor(inode));
	mutex_unlock(&ax_devs_lock);
	if (!dev)
		return -ENODEV;
	f = kzalloc(sizeof(*f), GFP_KERNEL);
	if (!f)
		return -ENOMEM;
	f->dev = dev;
	f->f_flags = file->f_flags;
	f->file = file;
	file->private_data = f;
	if (dev->fops->open)
		ret = dev->fops->open(f);
	if (ret)
		kfree(f);
	return ret;
}

static int ax_release(struct inode *inode, struct file *file)
{
	struct ax_file *f = file->private_data;
	int ret = 0;

	if (f->dev->fops->release)
		ret = f->dev->fops->release(f);
	/* After a failure the driver may still use it. */
	if (!ret)
		kfree(f);
	return ret;
}

static ssize_t ax_read(struct file *file, char __user *buf, size_t size, loff_t *pos)
{
	struct ax_file *f = file->private_data;

	return f->dev->fops->read ? f->dev->fops->read(buf, size, (long *)pos, f) : 0;
}

static ssize_t ax_write(struct file *file, const char __user *buf, size_t size, loff_t *pos)
{
	struct ax_file *f = file->private_data;

	return f->dev->fops->write ? f->dev->fops->write(buf, size, (long *)pos, f) : 0;
}

static loff_t ax_llseek(struct file *file, loff_t offset, int whence)
{
	struct ax_file *f = file->private_data;

	return f->dev->fops->llseek ? (int)f->dev->fops->llseek(offset, whence, f) : 0;
}

static long ax_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct ax_file *f = file->private_data;

	return f->dev->fops->ioctl ? (int)f->dev->fops->ioctl(cmd, arg, f) : -1;
}

static __poll_t ax_poll(struct file *file, struct poll_table_struct *table)
{
	struct ax_file *f = file->private_data;
	struct ax_poll p = { .poll_table = table, .file = file, .wait = &f->dev->wait };

	return f->dev->fops->poll ? (__force __poll_t)f->dev->fops->poll(&p, f) : 0;
}

static int ax_mmap(struct file *file, struct vm_area_struct *vma)
{
	struct ax_file *f = file->private_data;
	struct ax_vm vm = { .vma = vma };

	if (!f->dev->fops->mmap)
		return -ENODEV;
	return f->dev->fops->mmap(&vm, vma->vm_start, vma->vm_end, vma->vm_pgoff, f);
}

static const struct file_operations ax_fops = {
	.owner = THIS_MODULE,
	.open = ax_open,
	.release = ax_release,
	.read = ax_read,
	.write = ax_write,
	.llseek = ax_llseek,
	.unlocked_ioctl = ax_ioctl,
	.poll = ax_poll,
	.mmap = ax_mmap,
};

struct ax_dev *AX_OSAL_DEV_createdev(const char *name)
{
	struct ax_dev *dev = kzalloc(sizeof(*dev), GFP_KERNEL);

	if (!dev)
		return NULL;
	strscpy(dev->name, name, sizeof(dev->name));
	dev->dev = dev;
	return dev;
}
EXPORT_SYMBOL(AX_OSAL_DEV_createdev);

int AX_OSAL_DEV_destroydev(struct ax_dev *dev)
{
	kfree(dev);
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_DEV_destroydev);

int AX_OSAL_DEV_device_register(struct ax_dev *dev)
{
	struct device *d;
	int minor;

	if (!dev || !dev->fops || AX_OSAL_SYNC_waitqueue_init(&dev->wait))
		return -1;
	mutex_lock(&ax_devs_lock);
	minor = idr_alloc(&ax_devs, dev, dev->minor, dev->minor ? dev->minor + 1 : AX_MINORS,
			  GFP_KERNEL);
	mutex_unlock(&ax_devs_lock);
	if (minor < 0)
		return minor;
	dev->minor = minor;
	d = device_create(&ax_class, NULL, MKDEV(AX_MAJOR, minor), dev, "%s", dev->name);
	if (IS_ERR(d)) {
		mutex_lock(&ax_devs_lock);
		idr_remove(&ax_devs, minor);
		mutex_unlock(&ax_devs_lock);
		return PTR_ERR(d);
	}
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_DEV_device_register);

void AX_OSAL_DEV_device_unregister(struct ax_dev *dev)
{
	if (!dev)
		return;
	device_destroy(&ax_class, MKDEV(AX_MAJOR, dev->minor));
	mutex_lock(&ax_devs_lock);
	idr_remove(&ax_devs, dev->minor);
	mutex_unlock(&ax_devs_lock);
	AX_OSAL_SYNC_wait_destroy(&dev->wait);
}
EXPORT_SYMBOL(AX_OSAL_DEV_device_unregister);

void AX_OSAL_DEV_poll_wait(struct ax_poll *table, struct ax_handle *wait)
{
	poll_wait(table->file, wait->p, table->poll_table);
}
EXPORT_SYMBOL(AX_OSAL_DEV_poll_wait);

/* Mappings */

void AX_OSAL_DEV_pgprot_cached(struct ax_vm *vm)
{
	pgprot_t *prot = &vm->vma->vm_page_prot;

	*prot = __pgprot(pgprot_val(*prot) | PTE_VALID | PTE_DIRTY | PTE_AF);
}
EXPORT_SYMBOL(AX_OSAL_DEV_pgprot_cached);

void AX_OSAL_DEV_pgprot_writecombine(struct ax_vm *vm)
{
	vm->vma->vm_page_prot = pgprot_writecombine(vm->vma->vm_page_prot);
}
EXPORT_SYMBOL(AX_OSAL_DEV_pgprot_writecombine);

/*
 * The physical memory that users without CAP_SYS_RAWIO may map: what Axera's libraries need.
 * This is two pages of registers, the pages of ax_os_mem and logctl and the CMM memory.
 */
static struct ax_os_mem_header *ax_os_mem_page;

static bool ax_mem_allowed(unsigned long pfn, unsigned long size)
{
	/* The CMM memory is ax_cmm's argument "cmmpool". */
	const unsigned long cmm = PHYS_PFN(0xA0000000UL), cmm_end = PHYS_PFN(0x140000000UL);

	if (capable(CAP_SYS_RAWIO))
		return true;
	if (pfn >= cmm)
		return pfn < cmm_end && PFN_UP(size) <= cmm_end - pfn;
	return size <= PAGE_SIZE &&
	       (pfn == PHYS_PFN(0x2250000) || pfn == PHYS_PFN(0x2340000) ||
		pfn == PHYS_PFN(virt_to_phys(ax_os_mem_page)) || pfn == ax_logctl_pfn());
}

int AX_OSAL_DEV_remap_pfn_range(struct ax_vm *vm, unsigned long addr, unsigned long pfn,
				unsigned long size)
{
	if (!size || !ax_mem_allowed(pfn, size))
		return -EPERM;
	return remap_pfn_range(vm->vma, addr, pfn, size, vm->vma->vm_page_prot);
}
EXPORT_SYMBOL(AX_OSAL_DEV_remap_pfn_range);

void __iomem *AX_OSAL_DEV_ioremap(unsigned long phys, unsigned long size)
{
	return ioremap(phys, size);
}
EXPORT_SYMBOL(AX_OSAL_DEV_ioremap);

void __iomem *AX_OSAL_DEV_ioremap_nocache(unsigned long phys, unsigned long size)
{
	return ioremap_wc(phys, size);
}
EXPORT_SYMBOL(AX_OSAL_DEV_ioremap_nocache);

void __iomem *AX_OSAL_DEV_ioremap_cache(unsigned long phys, unsigned long size)
{
	return ioremap_cache(phys, size);
}
EXPORT_SYMBOL(AX_OSAL_DEV_ioremap_cache);

void AX_OSAL_DEV_iounmap(void __iomem *addr)
{
	iounmap(addr);
}
EXPORT_SYMBOL(AX_OSAL_DEV_iounmap);

unsigned long AX_OSAL_DEV_copy_from_user(void *to, const void __user *from, unsigned long n)
{
	return copy_from_user(to, from, n);
}
EXPORT_SYMBOL(AX_OSAL_DEV_copy_from_user);

unsigned long AX_OSAL_DEV_copy_to_user(void __user *to, const void *from, unsigned long n)
{
	return copy_to_user(to, from, n);
}
EXPORT_SYMBOL(AX_OSAL_DEV_copy_to_user);

/* Bit 0 of the result tells that the mapping is cached. 0 is an error. */
unsigned long AX_OSAL_DEV_usr_virt_to_phys(unsigned long virt)
{
	struct follow_pfnmap_args args = { .address = virt };
	struct mm_struct *mm = current->mm;
	unsigned long phys = 0;
	struct page *page;

	if (!mm || (virt & 3) || virt >= TASK_SIZE)
		return 0;
	mmap_read_lock(mm);
	args.vma = vma_lookup(mm, virt);
	if (args.vma && !follow_pfnmap_start(&args)) {
		unsigned long attr = (pgprot_val(args.pgprot) & PTE_ATTRINDX_MASK) >> 2;

		phys = PFN_PHYS(args.pfn) | offset_in_page(virt);
		if (attr == MT_NORMAL || attr == MT_NORMAL_TAGGED)
			phys |= 1;
		follow_pfnmap_end(&args);
	}
	mmap_read_unlock(mm);
	if (!phys && get_user_pages_fast(virt, 1, 0, &page) == 1) {
		phys = page_to_phys(page) | offset_in_page(virt) | 1;
		put_page(page);
	}
	return phys;
}
EXPORT_SYMBOL(AX_OSAL_DEV_usr_virt_to_phys);

unsigned long AX_OSAL_DEV_kernel_virt_to_phys(void *virt)
{
	if (is_vmalloc_addr(virt))
		return PFN_PHYS(vmalloc_to_pfn(virt)) | offset_in_page(virt);
	return virt_addr_valid(virt) ? virt_to_phys(virt) : 0;
}
EXPORT_SYMBOL(AX_OSAL_DEV_kernel_virt_to_phys);

/* The kernel does not offer its own functions for this to modules. */
static unsigned long ax_cache_line(void)
{
	return 4UL << ((read_cpuid_cachetype() >> 16) & 15);
}

static void ax_clean_and_invalidate(unsigned long start, unsigned long end)
{
	unsigned long line = ax_cache_line();

	for (start &= ~(line - 1); start < end; start += line)
		asm volatile("dc civac, %0" : : "r" (start) : "memory");
	dsb(sy);
}

void AX_OSAL_DEV_flush_dcache_area(void *addr, unsigned long size)
{
	ax_clean_and_invalidate((unsigned long)addr, (unsigned long)addr + size);
}
EXPORT_SYMBOL(AX_OSAL_DEV_flush_dcache_area);

void AX_OSAL_DEV_invalidate_dcache_area(void *addr, int size)
{
	unsigned long line = ax_cache_line();
	unsigned long start = (unsigned long)addr, end = start + size;

	if (size <= 0)
		return;
	/* Write back the lines that are only partly in the area: others use the rest. */
	if (start & (line - 1))
		ax_clean_and_invalidate(start, start + 1);
	if (end & (line - 1))
		ax_clean_and_invalidate(end, end + 1);
	for (start &= ~(line - 1); start < end; start += line)
		asm volatile("dc ivac, %0" : : "r" (start) : "memory");
	dsb(sy);
}
EXPORT_SYMBOL(AX_OSAL_DEV_invalidate_dcache_area);

void *AX_OSAL_MEM_kmalloc(u32 size, unsigned int flag)
{
	return kmalloc(size, flag ? GFP_KERNEL : GFP_ATOMIC);
}
EXPORT_SYMBOL(AX_OSAL_MEM_kmalloc);

void *AX_OSAL_MEM_kzalloc(u32 size, unsigned int flag)
{
	return kzalloc(size, flag ? GFP_KERNEL : GFP_ATOMIC);
}
EXPORT_SYMBOL(AX_OSAL_MEM_kzalloc);

void AX_OSAL_MEM_kfree(const void *addr)
{
	kfree(addr);
}
EXPORT_SYMBOL(AX_OSAL_MEM_kfree);

void *AX_OSAL_MEM_vmalloc(u32 size)
{
	return vmalloc(size);
}
EXPORT_SYMBOL(AX_OSAL_MEM_vmalloc);

void AX_OSAL_MEM_vfree(const void *addr)
{
	vfree(addr);
}
EXPORT_SYMBOL(AX_OSAL_MEM_vfree);

int AX_OSAL_MEM_VirtAddrIsValid(unsigned long start, unsigned long end)
{
	struct vm_area_struct *vma;
	bool ok;

	mmap_read_lock(current->mm);
	vma = vma_lookup(current->mm, start);
	ok = vma && end > start && end <= vma->vm_end && (vma->vm_flags & VM_WRITE);
	mmap_read_unlock(current->mm);
	return ok ? 0 : -1;
}
EXPORT_SYMBOL(AX_OSAL_MEM_VirtAddrIsValid);

unsigned long AX_OSAL_MEM_AddrMmap(void *file, unsigned long addr, unsigned long len,
				   unsigned long prot, unsigned long flag, unsigned long offset)
{
	return vm_mmap(file, addr, len, prot, flag, offset);
}
EXPORT_SYMBOL(AX_OSAL_MEM_AddrMmap);

int AX_OSAL_MEM_AddrMunmap(unsigned long start, u32 size)
{
	return vm_munmap(start, size);
}
EXPORT_SYMBOL(AX_OSAL_MEM_AddrMunmap);

/* Interrupts */

int AX_OSAL_DEV_request_threaded_irq_ex(unsigned int irq, void *handler, void *thread_fn,
					unsigned long flags, const char *name, void *dev)
{
	return request_threaded_irq(irq, (irq_handler_t)handler, (irq_handler_t)thread_fn, flags,
				    name, dev);
}
EXPORT_SYMBOL(AX_OSAL_DEV_request_threaded_irq_ex);

int AX_OSAL_DEV_request_threaded_irq(unsigned int irq, void *handler, void *thread_fn,
				     const char *name, void *dev)
{
	return AX_OSAL_DEV_request_threaded_irq_ex(irq, handler, thread_fn, IRQF_SHARED, name,
						   dev);
}
EXPORT_SYMBOL(AX_OSAL_DEV_request_threaded_irq);

const void *AX_OSAL_DEV_free_irq(unsigned int irq, void *dev)
{
	return free_irq(irq, dev);
}
EXPORT_SYMBOL(AX_OSAL_DEV_free_irq);

void AX_OSAL_DEV_enable_irq(unsigned int irq)
{
	enable_irq(irq);
}
EXPORT_SYMBOL(AX_OSAL_DEV_enable_irq);

void AX_OSAL_DEV_disable_irq(unsigned int irq)
{
	disable_irq(irq);
}
EXPORT_SYMBOL(AX_OSAL_DEV_disable_irq);

void AX_OSAL_DEV_disable_irq_nosync(unsigned int irq)
{
	disable_irq_nosync(irq);
}
EXPORT_SYMBOL(AX_OSAL_DEV_disable_irq_nosync);

/* Platform devices */

struct ax_registered {
	struct platform_driver drv;
	struct ax_platform_driver *ax;
};

static struct ax_platform_driver *ax_driver(struct platform_device *pdev)
{
	return container_of(to_platform_driver(pdev->dev.driver), struct ax_registered, drv)->ax;
}

static int ax_probe(struct platform_device *pdev)
{
	int ret = ax_driver(pdev)->probe(pdev);

	/* The original ignores the result, and some drivers return an error but work. */
	if (ret)
		dev_warn(&pdev->dev, "probe returned %d\n", ret);
	return 0;
}

static void ax_remove(struct platform_device *pdev)
{
	if (ax_driver(pdev)->remove)
		ax_driver(pdev)->remove(pdev);
}

int AX_OSAL_DEV_platform_driver_register(void *p)
{
	struct ax_platform_driver *ax = p;
	struct ax_registered *r;

	if (!ax || !ax->probe)
		return -EINVAL;
	r = kzalloc(sizeof(*r), GFP_KERNEL);
	if (!r)
		return -ENOMEM;
	r->ax = ax;
	r->drv.probe = ax_probe;
	r->drv.remove = ax_remove;
	r->drv.driver.name = ax->name;
	r->drv.driver.of_match_table = ax->of_match_table;
	ax->registered = r;
	return platform_driver_register(&r->drv);
}
EXPORT_SYMBOL(AX_OSAL_DEV_platform_driver_register);

void AX_OSAL_DEV_platform_driver_unregister(void *p)
{
	struct ax_platform_driver *ax = p;
	struct ax_registered *r = ax->registered;

	if (!r)
		return;
	platform_driver_unregister(&r->drv);
	ax->registered = NULL;
	kfree(r);
}
EXPORT_SYMBOL(AX_OSAL_DEV_platform_driver_unregister);

/*
 * ax_avs registers its driver at the kernel itself, with a struct platform_driver of 4.19.
 * The kernel's structure has other members by now and its function one more argument, so
 * the kernel gets a driver of its own kind. prepare.py renames the calls to the functions
 * here.
 */
struct ax_old_platform_driver {
	int (*probe)(struct platform_device *pdev);
	int (*remove)(struct platform_device *pdev);
	void *shutdown, *suspend, *resume;
	struct {		/* struct device_driver */
		const char *name;
		void *bus, *owner, *mod_name;
		bool suppress_bind_attrs;
		int probe_type;
		const struct of_device_id *of_match_table;
		void *acpi_match_table, *probe, *remove, *shutdown, *suspend, *resume, *groups;
		void *pm, *coredump;
		void *p;	/* the kernel's own in 4.19; here what was registered */
	} driver;
	void *id_table;
	bool prevent_deferred_probe;
};
static_assert(offsetof(struct ax_old_platform_driver, driver.of_match_table) == 80);
static_assert(sizeof(struct ax_old_platform_driver) == 184);

struct ax_old_registered {
	struct platform_driver drv;
	struct ax_old_platform_driver *old;
};

static struct ax_old_platform_driver *ax_old_driver(struct platform_device *pdev)
{
	return container_of(to_platform_driver(pdev->dev.driver), struct ax_old_registered,
			    drv)->old;
}

static int ax_old_probe(struct platform_device *pdev)
{
	return ax_old_driver(pdev)->probe(pdev);
}

static void ax_old_remove(struct platform_device *pdev)
{
	if (ax_old_driver(pdev)->remove)
		ax_old_driver(pdev)->remove(pdev);
}

int ax_compat___platform_driver_register(struct ax_old_platform_driver *old,
					 struct module *owner)
{
	struct ax_old_registered *r;
	int ret;

	/* Nothing else is known to be used; better no driver than one that is half there. */
	if (!old->probe || old->shutdown || old->suspend || old->resume || old->driver.pm ||
	    old->driver.groups || old->id_table)
		return -EINVAL;
	r = kzalloc(sizeof(*r), GFP_KERNEL);
	if (!r)
		return -ENOMEM;
	r->old = old;
	r->drv.probe = ax_old_probe;
	r->drv.remove = ax_old_remove;
	r->drv.driver.name = old->driver.name;
	r->drv.driver.of_match_table = old->driver.of_match_table;
	ret = platform_driver_register(&r->drv);
	if (ret) {
		kfree(r);
		return ret;
	}
	old->driver.p = r;
	return 0;
}
EXPORT_SYMBOL(ax_compat___platform_driver_register);

void ax_compat_platform_driver_unregister(struct ax_old_platform_driver *old)
{
	struct ax_old_registered *r = old->driver.p;

	if (!r)
		return;
	platform_driver_unregister(&r->drv);
	old->driver.p = NULL;
	kfree(r);
}
EXPORT_SYMBOL(ax_compat_platform_driver_unregister);

static int ax_resource(struct resource *res, struct ax_resource *out)
{
	if (!res)
		return -EINVAL;
	memset(out, 0, sizeof(*out));
	out->start = res->start;
	out->end = res->end;
	out->flags = res->flags;
	out->desc = res->desc;
	if (res->name)
		strscpy(out->name, res->name, sizeof(out->name));
	return 0;
}

int AX_OSAL_DEV_platform_get_resource_byname(void *pdev, u32 type, const char *name,
					     struct ax_resource *out)
{
	return ax_resource(platform_get_resource_byname(pdev, type, name), out);
}
EXPORT_SYMBOL(AX_OSAL_DEV_platform_get_resource_byname);

int AX_OSAL_DEV_platform_get_resource(void *pdev, u32 type, u32 num, struct ax_resource *out)
{
	return ax_resource(platform_get_resource(pdev, type, num), out);
}
EXPORT_SYMBOL(AX_OSAL_DEV_platform_get_resource);

unsigned long AX_OSAL_DEV_resource_size(const struct ax_resource *res)
{
	return res->end - res->start + 1;
}
EXPORT_SYMBOL(AX_OSAL_DEV_resource_size);

int AX_OSAL_DEV_platform_get_irq(void *pdev, u32 num)
{
	return platform_get_irq(pdev, num);
}
EXPORT_SYMBOL(AX_OSAL_DEV_platform_get_irq);

int AX_OSAL_DEV_platform_irq_count(void *pdev)
{
	return platform_irq_count(pdev);
}
EXPORT_SYMBOL(AX_OSAL_DEV_platform_irq_count);

void *AX_OSAL_DEV_platform_get_drvdata(void *pdev)
{
	return platform_get_drvdata(pdev);
}
EXPORT_SYMBOL(AX_OSAL_DEV_platform_get_drvdata);

void AX_OSAL_DEV_platform_set_drvdata(void *pdev, void *data)
{
	platform_set_drvdata(pdev, data);
}
EXPORT_SYMBOL(AX_OSAL_DEV_platform_set_drvdata);

void *AX_OSAL_DEV_to_platform_device(void *dev)
{
	return to_platform_device((struct device *)dev);
}
EXPORT_SYMBOL(AX_OSAL_DEV_to_platform_device);

int AX_OSAL_DEV_of_property_read_string(struct platform_device *pdev, const char *name,
					const char **out)
{
	return of_property_read_string(pdev->dev.of_node, name, out);
}
EXPORT_SYMBOL(AX_OSAL_DEV_of_property_read_string);

bool AX_OSAL_DEV_of_property_read_bool(struct platform_device *pdev, const char *name)
{
	return of_property_present(pdev->dev.of_node, name);
}
EXPORT_SYMBOL(AX_OSAL_DEV_of_property_read_bool);

int AX_OSAL_DEV_of_property_read_u32(struct platform_device *pdev, const char *name, u32 *out)
{
	return of_property_read_u32(pdev->dev.of_node, name, out);
}
EXPORT_SYMBOL(AX_OSAL_DEV_of_property_read_u32);

/*
 * A block must keep its clock until the handler has answered its interrupt. ax_venc does not
 * wait for that: at the end of its probe it starts a command and stops the clock about
 * 300 us later. When the processor that takes the interrupt has interrupts off for longer
 * (one line to the serial console takes 8 ms), the handler finds the block stopped, reads
 * 0xdeadbeef from every register, cannot take the request back and is called without end.
 * So remember whose clock it is, and let the interrupts of that device come to rest before
 * the clock stops. When they do not within 100 ms, the clock stays on and the caller goes on;
 * a work stops the clock once they have.
 */
struct ax_clk_owner {
	struct list_head list;
	struct clk *clk;
	struct platform_device *pdev;
	struct delayed_work late;	/* stops the clock that could not stop in time */
	atomic_t owed;			/* stops that the driver asked for and "late" still owes */
	atomic_t on;			/* what the driver has switched on and not off again */
};

#define AX_CLK_IRQ_WAIT_MS	100	/* for all interrupts of a device together */
#define AX_CLK_LATE_POLL_MS	20

static LIST_HEAD(ax_clk_owners);
static DEFINE_SPINLOCK(ax_clk_owners_lock);

static unsigned int clk_irq_waits;
module_param(clk_irq_waits, uint, 0444);
MODULE_PARM_DESC(clk_irq_waits, "Times a clock waited for an interrupt before it stopped");

static unsigned int clk_late_stops;
module_param(clk_late_stops, uint, 0444);
MODULE_PARM_DESC(clk_late_stops,
		 "Times a clock stayed on after that wait, until the interrupt was answered");

static struct ax_clk_owner *ax_clk_owner_of(struct clk *clk)
{
	struct ax_clk_owner *owner, *found = NULL;

	spin_lock(&ax_clk_owners_lock);
	list_for_each_entry(owner, &ax_clk_owners, list) {
		if (owner->clk == clk) {
			found = owner;
			break;
		}
	}
	spin_unlock(&ax_clk_owners_lock);
	return found;
}

/*
 * True when no interrupt of the device waits for its handler and no handler runs. With "wait"
 * the pending ones get up to AX_CLK_IRQ_WAIT_MS to be taken. A handler that runs is always
 * waited for: it reads the block's registers.
 */
static bool ax_clk_irqs_at_rest(struct platform_device *pdev, bool wait)
{
	unsigned long end = jiffies + msecs_to_jiffies(AX_CLK_IRQ_WAIT_MS);
	int i, count = platform_irq_count(pdev);
	bool pending, waited = false;

	for (i = 0; i < count; i++) {
		int irq = platform_get_irq_optional(pdev, i);

		/* Without a handler the line stays as it is. */
		if (irq <= 0 || !irq_has_action(irq))
			continue;
		while (!irq_get_irqchip_state(irq, IRQCHIP_STATE_PENDING, &pending) && pending) {
			if (!wait || time_after(jiffies, end))
				return false;
			if (!waited) {
				waited = true;
				clk_irq_waits++;
			}
			usleep_range(50, 100);
		}
		synchronize_hardirq(irq);
	}
	return true;
}

/* The stops that are owed, unless the driver has switched the clock on again since. */
static void ax_clk_pay(struct ax_clk_owner *owner)
{
	while (atomic_dec_if_positive(&owner->owed) >= 0)
		clk_disable_unprepare(owner->clk);
}

static void ax_clk_stop_late(struct work_struct *work)
{
	struct ax_clk_owner *owner =
		container_of(to_delayed_work(work), struct ax_clk_owner, late);

	if (!atomic_read(&owner->owed))
		return;
	if (!ax_clk_irqs_at_rest(owner->pdev, false)) {
		schedule_delayed_work(&owner->late, msecs_to_jiffies(AX_CLK_LATE_POLL_MS));
		return;
	}
	ax_clk_pay(owner);
	dev_info_ratelimited(&owner->pdev->dev,
			     "the interrupt was answered, the clock is off now\n");
}

static void ax_clk_forget(void *data)
{
	struct ax_clk_owner *owner = data;

	cancel_delayed_work_sync(&owner->late);
	ax_clk_pay(owner);	/* the clock is given back next, with every stop done */
	spin_lock(&ax_clk_owners_lock);
	list_del(&owner->list);
	spin_unlock(&ax_clk_owners_lock);
}

void *AX_OSAL_DEV_devm_clk_get(struct platform_device *pdev, const char *id)
{
	struct clk *clk = devm_clk_get(&pdev->dev, id);
	struct ax_clk_owner *owner;

	if (IS_ERR_OR_NULL(clk))
		return clk;
	/* Without the entry the clock works as before, it only stops without the wait. */
	owner = devm_kzalloc(&pdev->dev, sizeof(*owner), GFP_KERNEL);
	if (!owner)
		return clk;
	owner->clk = clk;
	owner->pdev = pdev;
	INIT_DELAYED_WORK(&owner->late, ax_clk_stop_late);
	spin_lock(&ax_clk_owners_lock);
	list_add(&owner->list, &ax_clk_owners);
	spin_unlock(&ax_clk_owners_lock);
	if (devm_add_action(&pdev->dev, ax_clk_forget, owner))
		ax_clk_forget(owner);
	return clk;
}
EXPORT_SYMBOL(AX_OSAL_DEV_devm_clk_get);

int AX_OSAL_DEV_clk_enable(void *clk)
{
	return clk_enable(clk);
}
EXPORT_SYMBOL(AX_OSAL_DEV_clk_enable);

/* What the driver would see if every stop it asked for had been done already. */
bool AX_OSAL_DEV_clk_is_enabled(void *clk)
{
	struct ax_clk_owner *owner = ax_clk_owner_of(clk);

	if (owner && atomic_read(&owner->owed))
		return atomic_read(&owner->on) > 0;
	return __clk_is_enabled(clk);
}
EXPORT_SYMBOL(AX_OSAL_DEV_clk_is_enabled);

int AX_OSAL_DEV_clk_prepare_enable(void *clk)
{
	struct ax_clk_owner *owner = ax_clk_owner_of(clk);
	int ret;

	if (!owner)
		return clk_prepare_enable(clk);
	/* A clock that still runs for a stop that is owed stays on in place of that stop. */
	if (atomic_dec_if_positive(&owner->owed) < 0) {
		ret = clk_prepare_enable(clk);
		if (ret)
			return ret;
	}
	atomic_inc(&owner->on);
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_DEV_clk_prepare_enable);

void AX_OSAL_DEV_clk_disable_unprepare(void *clk)
{
	struct ax_clk_owner *owner = ax_clk_owner_of(clk);

	if (!owner) {
		clk_disable_unprepare(clk);
		return;
	}
	atomic_dec_if_positive(&owner->on);
	/* A caller of clk_disable_unprepare() may sleep. One that cannot gets no wait. */
	if (ax_clk_irqs_at_rest(owner->pdev, !in_atomic() && !irqs_disabled())) {
		clk_disable_unprepare(clk);
		return;
	}
	clk_late_stops++;
	dev_warn_ratelimited(&owner->pdev->dev,
			     "an interrupt is still pending, the clock stays on for it\n");
	atomic_inc(&owner->owed);
	schedule_delayed_work(&owner->late, msecs_to_jiffies(AX_CLK_LATE_POLL_MS));
}
EXPORT_SYMBOL(AX_OSAL_DEV_clk_disable_unprepare);

int AX_OSAL_DEV_clk_set_rate(void *clk, unsigned long rate)
{
	return clk_set_rate(clk, rate);
}
EXPORT_SYMBOL(AX_OSAL_DEV_clk_set_rate);

unsigned long AX_OSAL_DEV_clk_get_rate(void *clk)
{
	return clk_get_rate(clk);
}
EXPORT_SYMBOL(AX_OSAL_DEV_clk_get_rate);

void *AX_OSAL_DEV_devm_reset_control_get_optional(struct platform_device *pdev, const char *id,
						  int flag)
{
	return flag ? NULL : devm_reset_control_get_optional(&pdev->dev, id);
}
EXPORT_SYMBOL(AX_OSAL_DEV_devm_reset_control_get_optional);

int AX_OSAL_DEV_reset_control_assert(void *rst)
{
	return reset_control_assert(rst);
}
EXPORT_SYMBOL(AX_OSAL_DEV_reset_control_assert);

int AX_OSAL_DEV_reset_control_deassert(void *rst)
{
	return reset_control_deassert(rst);
}
EXPORT_SYMBOL(AX_OSAL_DEV_reset_control_deassert);

/*
 * Frequencies. A block whose node in the device tree is a cooling device (#cooling-cells)
 * gets devfreq, as on the stock kernel, and the thermal zone may lower its highest frequency.
 * The NPU is one. Its governor is "performance", not the "userspace" the driver asks for:
 * that one keeps the last frequency and would not go up again after the chip has cooled.
 * The other blocks stay at the rate that their drivers set at the start.
 */

int AX_OSAL_DEV_pm_opp_of_add_table(struct platform_device *pdev)
{
	return dev_pm_opp_of_add_table(&pdev->dev);
}
EXPORT_SYMBOL(AX_OSAL_DEV_pm_opp_of_add_table);

void AX_OSAL_DEV_pm_opp_of_remove_table(struct platform_device *pdev)
{
	dev_pm_opp_of_remove_table(&pdev->dev);
}
EXPORT_SYMBOL(AX_OSAL_DEV_pm_opp_of_remove_table);

int AX_OSAL_DEV_pm_opp_of_add(struct platform_device *pdev, unsigned long freq,
			      unsigned long volt)
{
	return dev_pm_opp_add(&pdev->dev, freq, volt);
}
EXPORT_SYMBOL(AX_OSAL_DEV_pm_opp_of_add);

void AX_OSAL_DEV_pm_opp_of_remove(struct platform_device *pdev, unsigned long freq)
{
	dev_pm_opp_remove(&pdev->dev, freq);
}
EXPORT_SYMBOL(AX_OSAL_DEV_pm_opp_of_remove);

int AX_OSAL_DEV_pm_opp_of_disable(struct platform_device *pdev, unsigned long freq)
{
	return dev_pm_opp_disable(&pdev->dev, freq);
}
EXPORT_SYMBOL(AX_OSAL_DEV_pm_opp_of_disable);

/* The blocks with devfreq and the drivers' functions for them. A few, never removed. */
#define AX_DEVFREQS 8

static struct {
	struct device *dev;
	struct ax_devfreq_profile *ax;
} ax_devfreqs[AX_DEVFREQS];
static DEFINE_SPINLOCK(ax_devfreqs_lock);

static struct ax_devfreq_profile *ax_devfreq_find(struct device *dev)
{
	struct ax_devfreq_profile *ax = NULL;
	int i;

	spin_lock(&ax_devfreqs_lock);
	for (i = 0; i < AX_DEVFREQS; i++) {
		if (ax_devfreqs[i].dev == dev) {
			ax = ax_devfreqs[i].ax;
			break;
		}
	}
	spin_unlock(&ax_devfreqs_lock);
	return ax;
}

static int ax_devfreq_target(struct device *dev, unsigned long *freq, u32 flags)
{
	struct ax_devfreq_profile *ax = ax_devfreq_find(dev);
	struct dev_pm_opp *opp;
	unsigned long volt;

	opp = devfreq_recommended_opp(dev, freq, flags);
	if (IS_ERR(opp))
		return PTR_ERR(opp);
	*freq = dev_pm_opp_get_freq(opp);
	volt = dev_pm_opp_get_voltage(opp);
	dev_pm_opp_put(opp);
	return ax->target(dev, *freq, volt);
}

static int ax_devfreq_get_dev_status(struct device *dev, struct devfreq_dev_status *stat)
{
	return 0;	/* as the stock kernel: no load figures */
}

static int ax_devfreq_get_cur_freq(struct device *dev, unsigned long *freq)
{
	*freq = ax_devfreq_find(dev)->get_cur_freq(dev);
	return 0;
}

int AX_OSAL_DEV_devm_devfreq_add_device(struct platform_device *pdev,
					struct ax_devfreq_profile *ax,
					const char *governor, void *data)
{
	struct device *dev = &pdev->dev;
	struct devfreq_dev_profile *profile;
	struct devfreq *df;
	int i;

	if (!of_property_present(dev->of_node, "#cooling-cells") || !ax->target ||
	    !ax->get_cur_freq) {
		dev_info(dev, "no frequency scaling (%s), start at %lu Hz\n", governor,
			 ax->initial_freq);
		return 0;
	}
	profile = devm_kzalloc(dev, sizeof(*profile), GFP_KERNEL);
	if (!profile)
		return -ENOMEM;
	spin_lock(&ax_devfreqs_lock);
	for (i = 0; i < AX_DEVFREQS && ax_devfreqs[i].dev; i++)
		;
	if (i < AX_DEVFREQS) {
		ax_devfreqs[i].dev = dev;
		ax_devfreqs[i].ax = ax;
	}
	spin_unlock(&ax_devfreqs_lock);
	if (i == AX_DEVFREQS)
		return -ENOSPC;

	profile->initial_freq = ax->initial_freq;
	profile->polling_ms = ax->polling_ms;
	profile->timer = ax->timer;
	profile->is_cooling_device = true;
	profile->target = ax_devfreq_target;
	profile->get_dev_status = ax_devfreq_get_dev_status;
	profile->get_cur_freq = ax_devfreq_get_cur_freq;
	/* devfreq makes its table from the OPPs; the drivers' table is not needed. */
	df = devm_devfreq_add_device(dev, profile, DEVFREQ_GOV_PERFORMANCE, NULL);
	if (IS_ERR(df)) {
		/* As before: the block keeps its rate. */
		dev_warn(dev, "no frequency scaling: devfreq failed (%ld)\n", PTR_ERR(df));
		return 0;
	}
	dev_info(dev, "frequency scaling (performance, not %s) from %lu Hz, cooling device\n",
		 governor, ax->initial_freq);
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_DEV_devm_devfreq_add_device);

/* The bandwidth limiter and the RISC-V core's mailbox do not exist here. */

int AX_OSAL_DEV_bwlimiter_register_with_clk(unsigned int sys, void *clk)
{
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_DEV_bwlimiter_register_with_clk);

int AX_OSAL_DEV_bwlimiter_register_with_val(unsigned int sys, unsigned int clk)
{
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_DEV_bwlimiter_register_with_val);

int AX_OSAL_DEV_bwlimiter_unregister(unsigned int sys, void *clk)
{
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_DEV_bwlimiter_unregister);

void AX_OSAL_mailbox_set_callback(void *callback, void *data)
{
}
EXPORT_SYMBOL(AX_OSAL_mailbox_set_callback);

int AX_OSAL_mailbox_send_message(unsigned int from, unsigned int to, void *message)
{
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_mailbox_send_message);

/* I2C: registers of 1 or 2 address bytes and 1 or 2 data bytes, high byte first */

int AX_OSAL_DEV_i2c_dev_init(void)
{
	return 0;
}
EXPORT_SYMBOL(AX_OSAL_DEV_i2c_dev_init);

void AX_OSAL_DEV_i2c_dev_exit(void)
{
}
EXPORT_SYMBOL(AX_OSAL_DEV_i2c_dev_exit);

static int ax_i2c(u8 bus, struct i2c_msg *msgs, int count)
{
	struct i2c_adapter *adapter = i2c_get_adapter(bus);
	int ret;

	if (!adapter)
		return -EIO;
	ret = i2c_transfer(adapter, msgs, count);
	i2c_put_adapter(adapter);
	return ret == count ? 0 : -EIO;
}

static int ax_put(u8 *buf, unsigned int value, unsigned int bytes)
{
	if (bytes == 1) {
		buf[0] = value;
		return 1;
	}
	buf[0] = value >> 8;
	buf[1] = value;
	return 2;
}

int AX_OSAL_DEV_i2c_write(u8 bus, u8 addr, u32 reg, u32 reg_bytes, u32 data, u32 data_bytes)
{
	u8 buf[4];
	struct i2c_msg msg = { .addr = addr, .buf = buf };

	msg.len = ax_put(buf, reg, reg_bytes);
	msg.len += ax_put(buf + msg.len, data, data_bytes);
	return ax_i2c(bus, &msg, 1);
}
EXPORT_SYMBOL(AX_OSAL_DEV_i2c_write);

int AX_OSAL_DEV_i2c_read(u8 bus, u8 addr, u32 reg, u32 reg_bytes, u32 *data, u32 data_bytes)
{
	u8 out[2], in[2] = {};
	struct i2c_msg msgs[2] = {
		{ .addr = addr, .buf = out },
		{ .addr = addr, .buf = in, .flags = I2C_M_RD, .len = data_bytes == 1 ? 1 : 2 },
	};
	int ret;

	msgs[0].len = ax_put(out, reg, reg_bytes);
	ret = ax_i2c(bus, msgs, 2);
	if (ret)
		return ret;
	*data = data_bytes == 1 ? in[0] : in[0] << 8 | in[1];
	return 2;	/* messages, as the original */
}
EXPORT_SYMBOL(AX_OSAL_DEV_i2c_read);

/* Files */

void *AX_OSAL_FS_filp_open(const char *name, int flags, int mode)
{
	struct file *file = filp_open(name, flags, mode);

	return IS_ERR(file) ? NULL : file;
}
EXPORT_SYMBOL(AX_OSAL_FS_filp_open);

void AX_OSAL_FS_filp_close(void *file)
{
	if (file)
		filp_close(file, NULL);
}
EXPORT_SYMBOL(AX_OSAL_FS_filp_close);

int AX_OSAL_FS_filp_write(char *buf, int len, void *p)
{
	struct file *file = p;

	return file ? kernel_write(file, buf, len, &file->f_pos) : -ENOENT;
}
EXPORT_SYMBOL(AX_OSAL_FS_filp_write);

int AX_OSAL_FS_filp_read(char *buf, int len, void *file)
{
	return 0;	/* as the original */
}
EXPORT_SYMBOL(AX_OSAL_FS_filp_read);

/* /proc/ax_proc */

static LIST_HEAD(ax_procs);
static DEFINE_MUTEX(ax_procs_lock);

static int ax_proc_show(struct seq_file *s, void *unused)
{
	struct ax_proc *proc = s->private;
	struct ax_proc copy = { .seqfile = s, .private_data = proc->private_data };

	if (proc->read)
		proc->read(&copy);
	return 0;
}

static int ax_proc_open(struct inode *inode, struct file *file)
{
	struct ax_proc *proc = pde_data(inode);

	if (proc->open)
		proc->open(proc);
	return single_open(file, ax_proc_show, proc);
}

static ssize_t ax_proc_write(struct file *file, const char __user *buf, size_t count,
			     loff_t *pos)
{
	struct ax_proc *proc = pde_data(file_inode(file));

	return proc->write ? proc->write(proc, buf, count, pos) : -ENOSYS;
}

static const struct proc_ops ax_proc_ops = {
	.proc_open = ax_proc_open,
	.proc_read = seq_read,
	.proc_write = ax_proc_write,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

static struct ax_proc *ax_proc_add(const char *name, struct ax_proc *parent, bool dir)
{
	struct ax_proc *proc = kzalloc(sizeof(*proc), GFP_KERNEL);
	struct proc_dir_entry *up = parent ? parent->entry : NULL;

	if (!proc)
		return NULL;
	strscpy(proc->name, name, sizeof(proc->name));
	proc->parent = parent;
	proc->entry = dir ? proc_mkdir_data(name, 0, up, proc) :
			    proc_create_data(name, 0644, up, &ax_proc_ops, proc);
	if (!proc->entry) {
		kfree(proc);
		return NULL;
	}
	mutex_lock(&ax_procs_lock);
	list_add_tail(&proc->node, &ax_procs);
	mutex_unlock(&ax_procs_lock);
	return proc;
}

struct ax_proc *AX_OSAL_DBG_create_proc_entry(const char *name, struct ax_proc *parent)
{
	return ax_proc_add(name, parent, false);
}
EXPORT_SYMBOL(AX_OSAL_DBG_create_proc_entry);

struct ax_proc *AX_OSAL_DBG_proc_mkdir(const char *name, struct ax_proc *parent)
{
	return ax_proc_add(name, parent, true);
}
EXPORT_SYMBOL(AX_OSAL_DBG_proc_mkdir);

void AX_OSAL_DBG_remove_proc_entry(const char *name, struct ax_proc *parent)
{
	struct ax_proc *proc, *found = NULL;

	if (!name)
		return;
	remove_proc_entry(name, parent ? parent->entry : NULL);
	mutex_lock(&ax_procs_lock);
	list_for_each_entry(proc, &ax_procs, node) {
		if (proc->parent == parent &&
		    !strncmp(proc->name, name, sizeof(proc->name) - 1)) {
			list_del(&proc->node);
			found = proc;
			break;
		}
	}
	mutex_unlock(&ax_procs_lock);
	kfree(found);
}
EXPORT_SYMBOL(AX_OSAL_DBG_remove_proc_entry);

void AX_OSAL_DBG_seq_printf(struct ax_proc *proc, const char *fmt, ...)
{
	va_list args;

	va_start(args, fmt);
	seq_vprintf(proc->seqfile, fmt, args);
	va_end(args);
}
EXPORT_SYMBOL(AX_OSAL_DBG_seq_printf);

int AX_OSAL_DBG_printk(const char *fmt, ...)
{
	va_list args;
	int ret;

	va_start(args, fmt);
	ret = vprintk(fmt, args);
	va_end(args);
	return ret;
}
EXPORT_SYMBOL(AX_OSAL_DBG_printk);

/*
 * Axera's libraries map some registers and buffers through /dev/mem. The kernel is
 * built without it, because the stock start scripts write to registers of blocks whose
 * clocks are off here. This one appears only with the vendor drivers. Like the real
 * one it gives root access to all memory; see ax_mem_allowed() for other users.
 *
 * The libraries also reach the CMM memory through it, which Linux does not manage. It is
 * RAM and must not be mapped like registers: memcpy of newer C libraries makes accesses
 * that end in SIGBUS there.
 */
#define AX_RAM_START 0x40000000UL

static int ax_mem_mmap(struct file *file, struct vm_area_struct *vma)
{
	unsigned long size = vma->vm_end - vma->vm_start;

	if (!ax_mem_allowed(vma->vm_pgoff, size))
		return -EPERM;
	if (vma->vm_pgoff < PHYS_PFN(AX_RAM_START))
		vma->vm_page_prot = pgprot_noncached(vma->vm_page_prot);
	else if (!pfn_is_map_memory(vma->vm_pgoff) || file->f_flags & O_DSYNC)
		vma->vm_page_prot = pgprot_writecombine(vma->vm_page_prot);
	return remap_pfn_range(vma, vma->vm_start, vma->vm_pgoff, size, vma->vm_page_prot);
}

static const struct file_operations ax_mem_fops = {
	.owner = THIS_MODULE,
	.mmap = ax_mem_mmap,
};

static struct miscdevice ax_mem = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "ax_mem",
	.nodename = "mem",
	.mode = 0600,
	.fops = &ax_mem_fops,
};

/*
 * Axera's libraries ask here for a page with the setting of their memory statistics and
 * map it through /dev/mem. Their allocation functions fail without it. There is one page
 * for all and it is never freed, so a mapping cannot outlive it. The statistics are off.
 */
#define AX_OS_MEM_GET_PAGE _IOWR('o' + 's' + 'm', 1, unsigned long)

struct ax_os_mem_header {
	u32 magic;
	u32 policy;		/* 0: no statistics */
	u32 modules;
	u32 reserved;
	/* 16 bytes for each module follow. */
};

static long ax_os_mem_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	unsigned long phys = virt_to_phys(ax_os_mem_page);

	if (cmd != AX_OS_MEM_GET_PAGE)
		return -ENOTTY;
	return copy_to_user((void __user *)arg, &phys, sizeof(phys)) ? -EFAULT : 0;
}

static const struct file_operations ax_os_mem_fops = {
	.owner = THIS_MODULE,
	.unlocked_ioctl = ax_os_mem_ioctl,
};

static struct miscdevice ax_os_mem = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "ax_os_mem",
	.mode = 0600,
	.fops = &ax_os_mem_fops,
};

/*
 * /dev/ax_hrtimer: short sleeps for libax_sys. Without it the library does not wait at all.
 * A signal ends the sleep early, as on the stock kernel.
 */
#define AX_HRTIMER_USLEEP	_IOWR('u', 1, unsigned long *)

static long ax_hrtimer_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	unsigned long us;
	ktime_t time;

	if (cmd != AX_HRTIMER_USLEEP)
		return -EINVAL;
	if (copy_from_user(&us, (void __user *)arg, sizeof(us)))
		return -EFAULT;
	time = us_to_ktime(min(us, (unsigned long)U32_MAX));
	set_current_state(TASK_INTERRUPTIBLE);
	schedule_hrtimeout(&time, HRTIMER_MODE_REL);
	return 0;
}

static const struct file_operations ax_hrtimer_fops = {
	.owner = THIS_MODULE,
	.unlocked_ioctl = ax_hrtimer_ioctl,
};

static struct miscdevice ax_hrtimer = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "ax_hrtimer",
	.mode = 0600,
	.fops = &ax_hrtimer_fops,
};

int ax_osal_dev_init(void)
{
	dev_t first = MKDEV(AX_MAJOR, 0);
	int ret;

	ax_os_mem_page = (void *)get_zeroed_page(GFP_KERNEL);
	if (!ax_os_mem_page)
		return -ENOMEM;
	ax_os_mem_page->magic = 0x4f534d4d;
	ax_os_mem_page->modules = 46;
	if (!proc_mkdir("ax_proc", NULL)) {
		ret = -ENOMEM;
		goto no_proc;
	}
	/* Before /dev/mem: its udev rule gives logctl to the group axera. */
	ret = ax_logctl_init();
	if (ret)
		goto no_logctl;
	ret = class_register(&ax_class);
	if (ret)
		goto no_class;
	ret = register_chrdev_region(first, AX_MINORS, "ax_osal");
	if (ret)
		goto no_region;
	cdev_init(&ax_cdev, &ax_fops);
	ret = cdev_add(&ax_cdev, first, AX_MINORS);
	if (ret)
		goto no_cdev;
	ret = misc_register(&ax_mem);
	if (ret)
		goto no_mem;
	ret = misc_register(&ax_os_mem);
	if (ret)
		goto no_os_mem;
	ret = misc_register(&ax_hrtimer);
	if (ret)
		goto no_hrtimer;
	return 0;

no_hrtimer:
	misc_deregister(&ax_os_mem);
no_os_mem:
	misc_deregister(&ax_mem);
no_mem:
	cdev_del(&ax_cdev);
no_cdev:
	unregister_chrdev_region(first, AX_MINORS);
no_region:
	class_unregister(&ax_class);
no_class:
	ax_logctl_exit();
no_logctl:
	remove_proc_entry("ax_proc", NULL);
no_proc:
	free_page((unsigned long)ax_os_mem_page);
	return ret;
}
