#!/usr/bin/env python3
"""Turns Axera's driver objects, made for a 4.19 kernel image, into parts of this kernel's modules.

usage: prepare.py OBJECTS_DIR OUT_DIR TOOL_PREFIX OFFSETS_FILE

For each driver this writes OUT_DIR/<name>_vendor.o and <name>_glue.c. Every
change to the object's code is checked against the instructions that are expected there.
"""
import os
import re
import struct
import subprocess
import sys

# In the order in which they must be loaded
DRIVERS = ["sys/ax_sys", "mem/ax_cmm", "pool/ax_pool", "base/ax_base", "npu/ax_npu",
           "ivps/ax_ivps", "vpp/ax_vpp", "gdc/ax_gdc", "tdp/ax_tdp",
           "mipi_rx/ax_mipi_rx", "isp/ax_proton", "ive/ax_ive", "avs/ax_avs",
           "audio/ax_audio", "vcodec/video_encoder/ax_venc",
           "vcodec/jpeg_encoder/ax_jenc", "vcodec/video_decoder/ax_vdec",
           "vo/ax_vo", "vfb/ax_vfb", "mipi_switch/ax_mipi_switch", "ddr_dfs/ax_ddr_dfs"]

# What Axera declares in the .ko files on the board and in the SDK (modinfo -F license). The objects
# for a kernel image have no such entry.
LICENSES = {"ax_proton": "Dual BSD/GPL", "ax_mipi_rx": "Dual BSD/GPL",
            "ax_mipi_switch": "Dual BSD/GPL", "ax_audio": "GPL v2", "ax_vo": "GPL v2",
            "ax_vfb": "GPL v2"}  # ax_vfb is ax_fb there

# Functions that the OSAL provides as ax_compat_<name>, for what differs from the 4.19 kernel
RENAME = ["printk", "ax_printk", "ax_os_mem_kmalloc", "ax_os_mem_kzalloc",
          "ax_os_mem_kfree", "ax_os_mem_vmalloc", "ax_os_mem_vfree", "ax_usleep",
          "try_module_get", "capable", "of_node_put", "cpumask_next", "irq_set_affinity_hint",
          "__arch_copy_to_user", "__ll_sc_atomic64_or", "module_put",
          "__modver_version_show",
          "__ll_sc_atomic64_andnot", "__ll_sc_atomic64_fetch_or", "__register_chrdev",
          "remap_pfn_range", "__class_create", "__iounmap", "find_next_bit",
          "find_next_zero_bit",
          "ax_sys_sleeptimestamp", "ax_free_isp_image_mem",
          "ax_riscv_entry_sleep", "ax_riscv_release_mem",
          "__devm_reset_control_get", "refcount_inc_checked", "refcount_dec_and_test_checked",
          "ax_display_register", "ax_display_unregister", "ax_vfb_register",
          "ax_vfb_unregister", "down", "down_interruptible", "up",
          "__platform_driver_register", "platform_driver_unregister"]

# Tables in formats of the 4.19 kernel. The glue replaces those that matter.
DROP = [".altinstructions", ".altinstr_replacement", ".initcall6.init", ".exitcall.exit",
        "__modver", ".discard.addressable", "__ksymtab_strings", ".eh_frame"]

# The glue's attributes do not cover the init code, so it must not be freed.
SECTIONS = {".init.text": ".text.ax_init", ".exit.text": ".text.ax_exit",
            "__param": ".data.ax_params"}

# Where 4.19 keeps a task's pid, tgid and preempt_count, in the order of offsets.c
OLD_OFFSETS = [992, 996, 16]

objects, out, prefix = sys.argv[1:4]
offsets = struct.unpack("<3I", open(sys.argv[4], "rb").read())


def fail(text):
    sys.exit("prepare.py: " + text)


def tool(name, *args):
    r = subprocess.run([prefix + name, *args], capture_output=True, text=True)
    if r.returncode:
        fail(r.stderr)
    return r.stdout


class Object:
    """Just enough of a relocatable 64-bit ELF file."""

    def __init__(self, path):
        self.data = bytearray(open(path, "rb").read())
        shoff, = struct.unpack_from("<Q", self.data, 0x28)
        size, count, names = struct.unpack_from("<HHH", self.data, 0x3A)
        raw = [struct.unpack_from("<IIQQQQIIQQ", self.data, shoff + i * size)
               for i in range(count)]
        strings = raw[names][4]
        self.sections = [(self.text(strings + s[0]), s) for s in raw]
        symtab = next(s for n, s in self.sections if n == ".symtab")
        strtab = raw[symtab[6]][4]
        self.symbols = []
        for i in range(symtab[5] // 24):
            name, info, _, index, value, _ = struct.unpack_from(
                "<IBBHQQ", self.data, symtab[4] + 24 * i)
            self.symbols.append((self.text(strtab + name), info & 15, index, value))

    def text(self, at):
        return self.data[at:self.data.index(0, at)].decode()

    def section(self, name):
        return next((s for n, s in self.sections if n == name), None)

    def target(self, table):
        """The section and offset that the only relocation of a table points to."""
        rela = self.section(".rela" + table)
        if rela is None:
            return None
        if rela[5] != 24:
            fail(f"{table} has more than one entry")
        _, info, addend = struct.unpack_from("<QQq", self.data, rela[4])
        _, _, index, value = self.symbols[info >> 32]
        return self.sections[index][0], value + addend

    def patch(self, name):
        """Adapts the code that looks into the kernel's task_struct. Returns the number of changes."""
        changes = 0
        for section, s in self.sections:
            if s[1] != 1 or not s[2] & 4:
                continue
            for start in range(s[4], s[4] + s[5], 4):
                word, = struct.unpack_from("<I", self.data, start)
                if word & ~31 != 0xD5384100:  # mrs xN, sp_el0
                    continue
                n = word & 31
                # The compiler may put other instructions before the load. Follow the
                # register until it changes, the code branches or a call is made.
                # Otherwise the code only passes the pointer on.
                for at in range(start + 4, min(start + 4 * 16, s[4] + s[5]), 4):
                    word, = struct.unpack_from("<I", self.data, at)
                    if word & 0x3B000000 == 0x39000000 and word >> 5 & 31 == n:
                        new = self.load(word, f"{name} {section}+{at - s[4]:#x}")
                        struct.pack_into("<I", self.data, at, new)
                        changes += 1
                    if word & 0x1C000000 == 0x14000000 or word & 31 == n or \
                            word & 0x3A000000 == 0x28000000 and word >> 10 & 31 == n:
                        break  # branch, or xN is the (second) register of the instruction
        return changes

    @staticmethod
    def load(word, where):
        """The instruction for this kernel in place of a load from the task in 4.19."""
        size, offset = word >> 30, word >> 10 & 0xFFF
        if word >> 22 & 0xFF == 0xE5 and size == 2 and offset * 4 in OLD_OFFSETS:  # ldr wM
            new = offsets[OLD_OFFSETS.index(offset * 4)]
            return word & ~(0xFFF << 10) | new // 4 << 10
        if word >> 22 & 0xFF == 0xE5 and size == 3 and offset * 8 == 8:  # ldr xM
            # The limit of user addresses: all of them. The renamed copy_to_user
            # checks the address again.
            return 0x92FFFFE0 | word & 31  # movn xM, #0xffff, lsl #48
        fail(f"unknown use of the current task at {where}")


def glue(name, exports, params):
    lines = ["// Generated by prepare.py", "#include <linux/module.h>", "",
             "int ax_vendor_init(void);"]
    for e in exports:
        lines += [f"extern void {e}(void);", f"EXPORT_SYMBOL({e});"]
    if params:
        lines += ["", "/* The object's own parameters, as name=value;name=value */",
                  "extern struct kernel_param ax_vendor_params[];",
                  "static char *args;", "module_param(args, charp, 0444);", "",
                  "static int __init set_params(void)", "{",
                  "	char *next = args, *one, *value;", "	int i, ret;", "",
                  "	while ((one = strsep(&next, \";\"))) {",
                  "		value = strchr(one, '=');", "		if (!value)",
                  "			return -EINVAL;", "		*value++ = 0;",
                  f"		for (i = 0; i < {params}; i++) {{",
                  "			const char *n = ax_vendor_params[i].name;",
                  "			const char *dot = strrchr(n, '.');", "",
                  "			if (strcmp(dot ? dot + 1 : n, one))",
                  "				continue;",
                  "			ret = ax_vendor_params[i].ops->set(value, &ax_vendor_params[i]);",
                  "			if (ret)", "				return ret;", "			break;",
                  "		}", f"		if (i == {params})", "			return -ENOENT;",
                  "	}", "	return 0;", "}"]
    lines += ["", f"static int __init {name}_glue_init(void)", "{"]
    if params:
        lines += ["	int ret = set_params();", "", "	if (ret)", "		return ret;"]
    lines += ["	return ax_vendor_init();", "}", f"module_init({name}_glue_init);", "",
              f"MODULE_DESCRIPTION(\"Axera's {name} driver, linked again for this kernel\");",
              f"MODULE_LICENSE(\"{LICENSES.get(name, 'GPL')}\");", ""]
    return "\n".join(lines)


os.makedirs(out, exist_ok=True)
kbuild = ["obj-m += ax_osal.o",
          "ax_osal-y := osal_lib.o osal_sync.o osal_dev.o osal_clk.o osal_file.o osal_log.o",
          "# Only Axera's objects call these functions, without a header.",
          "ccflags-y += -Wno-missing-prototypes -Wno-missing-declarations"]
for path in DRIVERS:
    name = os.path.basename(path)
    obj = Object(f"{objects}/{path}.o")
    if obj.section("__ex_table"):
        fail(f"{name} has an exception table")
    alternatives = obj.section(".altinstructions")
    # 1: device loads on Cortex-A57, 5: atomics of ARMv8.1. The Cortex-A53 needs neither.
    for at in range(0, alternatives[5] if alternatives else 0, 12):
        feature, = struct.unpack_from("<H", obj.data, alternatives[4] + at + 8)
        if feature not in (1, 5):
            fail(f"{name} has an alternative for the CPU feature {feature}")
    section, offset = obj.target(".initcall6.init")
    exports = sorted(s[0][10:] for s in obj.symbols if s[0].startswith("__ksymtab_"))
    params = obj.section("__param")
    params = params[5] // 40 if params else 0
    changes = obj.patch(name)
    temporary = f"{out}/{name}.tmp"
    open(temporary, "wb").write(obj.data)

    # objcopy renames the sections before it adds the symbols.
    args = [f"--add-symbol=ax_vendor_init={SECTIONS.get(section, section)}:{offset},"
            "function,global",
            "--remove-section=___ksymtab*", "--remove-section=.rela___ksymtab*"]
    args += [f"--strip-symbol=__ksymtab_{e}" for e in exports]
    args += [f"--strip-symbol=__kstrtab_{e}" for e in exports]
    for d in DROP:
        args += [f"--remove-section={d}", f"--remove-section=.rela{d}"]
    if params:
        args += ["--add-symbol=ax_vendor_params=.data.ax_params:0,object,global"]
    args += [f"--rename-section={a}={b}" for a, b in SECTIONS.items()]
    args += [f"--redefine-sym={r}=ax_compat_{r}" for r in RENAME]
    tool("objcopy", *args, temporary, f"{out}/{name}_vendor.o")
    os.remove(temporary)
    with open(f"{out}/{name}_glue.c", "w") as f:
        f.write(glue(name, exports, params))
    kbuild += [f"obj-m += {name}.o", f"{name}-y := {name}_glue.o {name}_vendor.o"]
    print(f"{name}: init {section}+{offset:#x}, {len(exports)} exports, {params} parameters, "
          f"{changes} changes")
with open(f"{out}/Kbuild", "w") as f:
    f.write("\n".join(kbuild) + "\n")
