// SPDX-License-Identifier: GPL-2.0
/*
 * Strings and divisions for Axera's driver objects, and functions of Axera's 4.19 kernel
 * or of old kernels that the objects call directly. prepare.py renames the latter to
 * ax_compat_*.
 */

#include <linux/cpumask.h>
#include <linux/delay.h>
#include <linux/interrupt.h>
#include <linux/kernel.h>
#include <linux/math64.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/refcount.h>
#include <linux/reset.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/vmalloc.h>

#include "ax_osal.h"

void *AX_OSAL_LIB_memcpy(void *to, const void *from, int n)
{
	return memcpy(to, from, n);
}
EXPORT_SYMBOL(AX_OSAL_LIB_memcpy);

void *AX_OSAL_LIB_memset(void *p, int c, int n)
{
	return memset(p, c, n);
}
EXPORT_SYMBOL(AX_OSAL_LIB_memset);

char *AX_OSAL_LIB_strcpy(char *to, const char *from)
{
	return strcpy(to, from);
}
EXPORT_SYMBOL(AX_OSAL_LIB_strcpy);

/* What strncpy() did, which the kernel no longer has: n bytes, zeros after the string. */
char *AX_OSAL_LIB_strncpy(char *to, const char *from, int n)
{
	int i = 0;

	for (; i < n && from[i]; i++)
		to[i] = from[i];
	for (; i < n; i++)
		to[i] = 0;
	return to;
}
EXPORT_SYMBOL(AX_OSAL_LIB_strncpy);

int AX_OSAL_LIB_strlcpy(char *to, const char *from, int n)
{
	if (n > 0)
		strscpy(to, from, n);
	return strlen(from);
}
EXPORT_SYMBOL(AX_OSAL_LIB_strlcpy);

char *AX_OSAL_LIB_strcat(char *to, const char *from)
{
	return strcat(to, from);
}
EXPORT_SYMBOL(AX_OSAL_LIB_strcat);

char *AX_OSAL_LIB_strncat(char *to, const char *from, int n)
{
	return strncat(to, from, n);
}
EXPORT_SYMBOL(AX_OSAL_LIB_strncat);

int AX_OSAL_LIB_strcmp(const char *a, const char *b)
{
	return strcmp(a, b);
}
EXPORT_SYMBOL(AX_OSAL_LIB_strcmp);

int AX_OSAL_LIB_strncmp(const char *a, const char *b, int n)
{
	return strncmp(a, b, n);
}
EXPORT_SYMBOL(AX_OSAL_LIB_strncmp);

int AX_OSAL_LIB_strlen(const char *s)
{
	return strlen(s);
}
EXPORT_SYMBOL(AX_OSAL_LIB_strlen);

char *AX_OSAL_LIB_strsep(char **s, const char *ct)
{
	return strsep(s, ct);
}
EXPORT_SYMBOL(AX_OSAL_LIB_strsep);

char *AX_OSAL_LIB_strstr(const char *a, const char *b)
{
	return strstr(a, b);
}
EXPORT_SYMBOL(AX_OSAL_LIB_strstr);

unsigned long AX_OSAL_LIB_simple_strtoul(const char *s, char **end, unsigned int base)
{
	return simple_strtoul(s, end, base);
}
EXPORT_SYMBOL(AX_OSAL_LIB_simple_strtoul);

int AX_OSAL_LIB_vsnprintf(char *buf, int size, const char *fmt, va_list args)
{
	return vsnprintf(buf, size, fmt, args);
}
EXPORT_SYMBOL(AX_OSAL_LIB_vsnprintf);

int AX_OSAL_LIB_snprintf(char *buf, int size, const char *fmt, ...)
{
	va_list args;
	int ret;

	va_start(args, fmt);
	ret = vsnprintf(buf, size, fmt, args);
	va_end(args);
	return ret;
}
EXPORT_SYMBOL(AX_OSAL_LIB_snprintf);

int AX_OSAL_LIB_sprintf(char *buf, const char *fmt, ...)
{
	va_list args;
	int ret;

	va_start(args, fmt);
	ret = vsprintf(buf, fmt, args);
	va_end(args);
	return ret;
}
EXPORT_SYMBOL(AX_OSAL_LIB_sprintf);

u64 AX_OSAL_LIB_div_u64(u64 a, unsigned int b)
{
	return div_u64(a, b);
}
EXPORT_SYMBOL(AX_OSAL_LIB_div_u64);

s64 AX_OSAL_LIB_div_s64(s64 a, int b)
{
	return div_s64(a, b);
}
EXPORT_SYMBOL(AX_OSAL_LIB_div_s64);

u64 AX_OSAL_LIB_div64_u64(u64 a, u64 b)
{
	return div64_u64(a, b);
}
EXPORT_SYMBOL(AX_OSAL_LIB_div64_u64);

s64 AX_OSAL_LIB_LIB_div64_s64(s64 a, s64 b)
{
	return div64_s64(a, b);
}
EXPORT_SYMBOL(AX_OSAL_LIB_LIB_div64_s64);

u64 AX_OSAL_LIB_div_u64_rem(u64 a, unsigned int b)
{
	return a % b;
}
EXPORT_SYMBOL(AX_OSAL_LIB_div_u64_rem);

/* Functions that the objects call directly */

int ax_compat_printk(const char *fmt, ...)
{
	va_list args;
	int ret;

	va_start(args, fmt);
	ret = vprintk(fmt, args);
	va_end(args);
	return ret;
}
EXPORT_SYMBOL(ax_compat_printk);

int ax_compat_ax_printk(int id, const char *tag, int level, const char *fmt, ...)
{
	struct va_format v = { .fmt = fmt };
	va_list args;

	if (!ax_logctl_wanted(id, level))
		return 0;
	va_start(args, fmt);
	v.va = &args;
	if (level <= 3)
		pr_err("[%s] %pV", tag, &v);
	else if (level == 4)
		pr_warn("[%s] %pV", tag, &v);
	else
		pr_info("[%s] %pV", tag, &v);
	va_end(args);
	return 0;
}
EXPORT_SYMBOL(ax_compat_ax_printk);

void *ax_compat_ax_os_mem_kmalloc(int id, size_t size, u32 flag)
{
	return kmalloc(size, flag ? GFP_KERNEL : GFP_ATOMIC);
}
EXPORT_SYMBOL(ax_compat_ax_os_mem_kmalloc);

void *ax_compat_ax_os_mem_kzalloc(int id, size_t size, u32 flag)
{
	return kzalloc(size, flag ? GFP_KERNEL : GFP_ATOMIC);
}
EXPORT_SYMBOL(ax_compat_ax_os_mem_kzalloc);

void ax_compat_ax_os_mem_kfree(int id, const void *addr)
{
	kfree(addr);
}
EXPORT_SYMBOL(ax_compat_ax_os_mem_kfree);

void *ax_compat_ax_os_mem_vmalloc(int id, size_t size)
{
	return vmalloc(size);
}
EXPORT_SYMBOL(ax_compat_ax_os_mem_vmalloc);

void ax_compat_ax_os_mem_vfree(int id, const void *addr)
{
	vfree(addr);
}
EXPORT_SYMBOL(ax_compat_ax_os_mem_vfree);

long ax_compat_ax_usleep(unsigned long us)
{
	usleep_range(us, us + us / 16 + 5);
	return 0;
}
EXPORT_SYMBOL(ax_compat_ax_usleep);

/* For measurements of the suspend time, the RISC-V core and the boot picture */
#define AX_NOTHING(name)	\
	long name(void);	\
	long name(void)		\
	{			\
		return 0;	\
	}			\
	EXPORT_SYMBOL(name)

AX_NOTHING(ax_compat_ax_sys_sleeptimestamp);
AX_NOTHING(ax_compat_ax_free_isp_image_mem);
AX_NOTHING(ax_compat_ax_riscv_entry_sleep);
AX_NOTHING(ax_compat_ax_riscv_release_mem);
AX_NOTHING(ax_compat_module_put);
AX_NOTHING(ax_compat___modver_version_show);

/* All objects of this kind are built in, so they have no module to count. */
bool ax_compat_try_module_get(struct module *module)
{
	return true;
}
EXPORT_SYMBOL(ax_compat_try_module_get);

/*
 * ax_cmm asks for CAP_SYS_RAWIO when its file is opened. The file's permissions decide
 * instead, and ax_mem_allowed() limits what the mappings can reach.
 */
bool ax_compat_capable(int cap)
{
	return true;
}
EXPORT_SYMBOL(ax_compat_capable);

void ax_compat_of_node_put(struct device_node *node)
{
	of_node_put(node);
}
EXPORT_SYMBOL(ax_compat_of_node_put);

unsigned int ax_compat_cpumask_next(int n, const struct cpumask *mask)
{
	return cpumask_next(n, mask);
}
EXPORT_SYMBOL(ax_compat_cpumask_next);

int ax_compat_irq_set_affinity_hint(unsigned int irq, const struct cpumask *mask)
{
	return irq_set_affinity_and_hint(irq, mask);
}
EXPORT_SYMBOL(ax_compat_irq_set_affinity_hint);

unsigned long ax_compat___arch_copy_to_user(void __user *to, const void *from, unsigned long n)
{
	return copy_to_user(to, from, n);
}
EXPORT_SYMBOL(ax_compat___arch_copy_to_user);

/* In 4.19 the last two arguments were two flags; now there is one with other values. */
struct reset_control *ax_compat___devm_reset_control_get(struct device *dev, const char *id,
							 int index, bool shared, bool optional)
{
	enum reset_control_flags flags;

	if (shared)
		flags = optional ? RESET_CONTROL_OPTIONAL_SHARED : RESET_CONTROL_SHARED;
	else
		flags = optional ? RESET_CONTROL_OPTIONAL_EXCLUSIVE : RESET_CONTROL_EXCLUSIVE;
	return __devm_reset_control_get(dev, id, index, flags);
}
EXPORT_SYMBOL(ax_compat___devm_reset_control_get);

void ax_compat_refcount_inc_checked(refcount_t *r)
{
	refcount_inc(r);
}
EXPORT_SYMBOL(ax_compat_refcount_inc_checked);

bool ax_compat_refcount_dec_and_test_checked(refcount_t *r)
{
	return refcount_dec_and_test(r);
}
EXPORT_SYMBOL(ax_compat_refcount_dec_and_test_checked);

/*
 * ax_vo and ax_vfb offer their screens to the DRM driver of Axera's 4.19 kernel. There is none
 * here: no /dev/dri and no /dev/fb. Programs can still use /dev/ax_vo through the SDK.
 */
int ax_compat_ax_display_register(int index, void *functions, void *data)
{
	pr_info("ax_osal: display %d is not offered to DRM\n", index);
	return 0;
}
EXPORT_SYMBOL(ax_compat_ax_display_register);

int ax_compat_ax_display_unregister(int index)
{
	return 0;
}
EXPORT_SYMBOL(ax_compat_ax_display_unregister);

int ax_compat_ax_vfb_register(void *device)
{
	pr_info("ax_osal: no framebuffer device is made\n");
	return 0;
}
EXPORT_SYMBOL(ax_compat_ax_vfb_register);

int ax_compat_ax_vfb_unregister(void *device)
{
	return 0;
}
EXPORT_SYMBOL(ax_compat_ax_vfb_unregister);

/*
 * 4.19 calls these with the value in x0 and the address in x1 and expects that only x0 (if
 * it returns a value), x16, x17 and x30 change.
 */
#define AX_ATOMIC64(name, body)						\
	void ax_compat___ll_sc_atomic64_##name(void);			\
	asm(".pushsection .text\n"					\
	    ".balign 4\n"						\
	    ".globl ax_compat___ll_sc_atomic64_" #name "\n"		\
	    ".type ax_compat___ll_sc_atomic64_" #name ", %function\n"	\
	    "ax_compat___ll_sc_atomic64_" #name ":\n"			\
	    body							\
	    "	ret\n"							\
	    ".size ax_compat___ll_sc_atomic64_" #name ", . - ax_compat___ll_sc_atomic64_" #name "\n" \
	    ".popsection\n");						\
	EXPORT_SYMBOL(ax_compat___ll_sc_atomic64_##name)

AX_ATOMIC64(or,
	    "1:	ldxr	x16, [x1]\n"
	    "	orr	x16, x16, x0\n"
	    "	stxr	w17, x16, [x1]\n"
	    "	cbnz	w17, 1b\n");
AX_ATOMIC64(andnot,
	    "1:	ldxr	x16, [x1]\n"
	    "	bic	x16, x16, x0\n"
	    "	stxr	w17, x16, [x1]\n"
	    "	cbnz	w17, 1b\n");
/* Saves x2, because it needs a third register. */
AX_ATOMIC64(fetch_or,
	    "	str	x2, [sp, #-16]!\n"
	    "1:	ldxr	x16, [x1]\n"
	    "	orr	x2, x16, x0\n"
	    "	stlxr	w17, x2, [x1]\n"
	    "	cbnz	w17, 1b\n"
	    "	dmb	ish\n"
	    "	mov	x0, x16\n"
	    "	ldr	x2, [sp], #16\n");

static int __init ax_osal_init(void)
{
	return ax_osal_dev_init();
}
module_init(ax_osal_init);

MODULE_DESCRIPTION("OSAL for Axera's AX620E/AX630C driver objects");
MODULE_LICENSE("GPL");
