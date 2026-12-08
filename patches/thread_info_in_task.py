#!/usr/bin/env python3
"""
Make vanilla linux-4.9.38 headers match the vendor kernel of XREAL One Pro.

The vendor kernel carries the arm64 "move thread_info off the task stack"
series from v4.10 (Mark Rutland, c02433dd6de3 and friends).  Evidence,
taken from the vendor's own modules (/mod/*.ko) and the live kernel:

  * vendor config has CONFIG_THREAD_INFO_IN_TASK=y (vanilla 4.9 arm64 cannot
    select it, olddefconfig silently drops it)
  * every `current` in vendor modules is a bare `mrs xN, sp_el0`
  * access_ok() reads [sp_el0 + 8]       -> thread_info.addr_limit @ 8
  * in_interrupt() reads w[sp_el0 + 0x10] -> thread_info.preempt_count @ 16
  * task->mm @ 0x2a8, task->pid @ 0x358, task->comm @ 0x518
  * modules import the per-cpu symbol `cpu_number`
    (v4.10 57c82954e77f "arm64: make cpu number a percpu variable")

Only what a module build sees is changed (headers, Kconfig, asm-offsets).
We never build vmlinux from this tree, so arch/arm64/kernel/*.c and entry.S
are left alone.  The CI "ABI gate" step checks the result against the
offsets above and fails the build on any mismatch.

usage: thread_info_in_task.py <kernel-src-dir>
"""
import pathlib
import re
import sys

K = pathlib.Path(sys.argv[1])


def edit(rel, fn):
    p = K / rel
    old = p.read_text()
    new = fn(old)
    if new == old:
        sys.exit(f"patch: no change in {rel} (tree already patched or differs)")
    p.write_text(new)
    print(f"patched {rel}")


def sub1(pattern, repl, flags=0):
    def f(s):
        n, k = re.subn(pattern, repl, s, count=1, flags=flags)
        if k != 1:
            sys.exit(f"patch: pattern not found: {pattern!r}")
        return n
    return f


# 1. arm64 selects THREAD_INFO_IN_TASK (the symbol itself exists in init/Kconfig)
edit("arch/arm64/Kconfig",
     sub1(r"^config ARM64\n\tdef_bool y\n", "config ARM64\n\tdef_bool y\n\tselect THREAD_INFO_IN_TASK\n", re.M))

# 2. `current` is sp_el0 itself
edit("arch/arm64/include/asm/Kbuild", sub1(r"^generic-y \+= current\.h\n", "", re.M))
(K / "arch/arm64/include/asm/current.h").write_text("""\
#ifndef __ASM_CURRENT_H
#define __ASM_CURRENT_H

#include <linux/compiler.h>

#ifndef __ASSEMBLY__

struct task_struct;

/*
 * We don't use read_sysreg() as we want the compiler to cache the value where
 * possible (v4.10 arch/arm64/include/asm/current.h).
 */
static __always_inline struct task_struct *get_current(void)
{
	unsigned long sp_el0;

	asm ("mrs %0, sp_el0" : "=r" (sp_el0));

	return (struct task_struct *)sp_el0;
}

#define current get_current()

#endif /* __ASSEMBLY__ */

#endif /* __ASM_CURRENT_H */
""")
print("created arch/arm64/include/asm/current.h")

# 3. generic current_thread_info() needs <asm/current.h> (v4.10 include/linux/thread_info.h)
edit("include/linux/thread_info.h",
     sub1(r"#ifdef CONFIG_THREAD_INFO_IN_TASK\n#define current_thread_info\(\)",
          "#ifdef CONFIG_THREAD_INFO_IN_TASK\n#include <asm/current.h>\n#define current_thread_info()"))


# 4. arm64 thread_info: {flags, addr_limit, preempt_count}, no task/cpu, no
#    arch current_thread_info() (the generic macro above takes over)
def ti(s):
    s = sub1(r"struct thread_info \{.*?\n\};\n",
             "struct thread_info {\n"
             "\tunsigned long\t\tflags;\t\t/* low level flags */\n"
             "\tmm_segment_t\t\taddr_limit;\t/* address limit */\n"
             "#ifdef CONFIG_ARM64_SW_TTBR0_PAN\n"
             "\tu64\t\t\tttbr0;\t\t/* saved TTBR0_EL1 */\n"
             "#endif\n"
             "\tint\t\t\tpreempt_count;\t/* 0 => preemptable, <0 => bug */\n"
             "};\n", re.S)(s)
    s = sub1(r"#define INIT_THREAD_INFO\(tsk\)\s*\\\n\{.*?\n\}\n",
             "#define INIT_THREAD_INFO(tsk)\t\t\t\t\t\t\\\n"
             "{\t\t\t\t\t\t\t\t\t\\\n"
             "\t.preempt_count\t= INIT_PREEMPT_COUNT,\t\t\t\t\\\n"
             "\t.addr_limit\t= KERNEL_DS,\t\t\t\t\t\\\n"
             "}\n", re.S)(s)
    s = sub1(r"#define init_thread_info\s+\(init_thread_union\.thread_info\)\n", "")(s)
    s = sub1(r"/\*\n \* how to get the thread information struct from C\n \*/\n"
             r"static inline struct thread_info \*current_thread_info\(void\) __attribute_const__;\n"
             r".*?return \(struct thread_info \*\)sp_el0;\n\}\n", "", re.S)(s)
    return s


edit("arch/arm64/include/asm/thread_info.h", ti)

# 5. smp_processor_id() from the per-cpu cpu_number (exported by the vendor kernel)
edit("arch/arm64/include/asm/smp.h",
     sub1(r"#include <linux/thread_info.h>\n\n#define raw_smp_processor_id\(\) \(current_thread_info\(\)->cpu\)\n",
          "#include <linux/thread_info.h>\n#include <asm/percpu.h>\n\n"
          "DECLARE_PER_CPU_READ_MOSTLY(int, cpu_number);\n\n"
          "#define raw_smp_processor_id() (*raw_cpu_ptr(&cpu_number))\n"))

# 6. asm-offsets: the removed fields (asm-offsets is built by modules_prepare)
edit("arch/arm64/kernel/asm-offsets.c",
     lambda s: re.sub(r"^\s*DEFINE\(TI_(TASK|CPU),.*\n", "", s, flags=re.M))

# 7. Vendor's own insert: two u64 right after real_start_time (16 bytes).
#    Measured on the live kernel with probe/tlayout.c (insmod task):
#      +0x488 start_time (mono ns)   +0x490 real_start_time (boot ns)
#      +0x498 a third ns timestamp   +0x4a0 a ns duration      <- not in vanilla
#      +0x4a8 min_flt (=94)  ...  +0x4d0 cpu_timers (empty lists)
#    Everything after it (cred 0x510, comm 0x518, sysvshm 0x538, pending 0x588)
#    is vanilla + 16.  We only need the size and position, not the meaning.
edit("include/linux/sched.h",
     sub1(r"(\tu64 real_start_time;[^\n]*\n)",
          r"\1\tu64 __vendor_ts;\t\t/* XREAL vendor insert, see tlayout */\n"
          r"\tu64 __vendor_dur;\n"))

print("thread_info_in_task: done")
