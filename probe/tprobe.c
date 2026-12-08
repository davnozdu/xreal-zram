/*
 * tprobe: determine how this vendor kernel resolves `current` and where
 * task_struct fields live.  Reads only, via probe_kernel_read(), so a wrong
 * guess faults into a copy instead of an oops.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/sched.h>
#include <linux/stddef.h>

#define MAXW 32
#define SCAN (16 * 1024)

static unsigned long rd_sp_el0(void)
{
	unsigned long v;
	asm volatile("mrs %0, sp_el0" : "=r"(v));
	return v;
}

static int kptr(unsigned long v)
{
	return (v & 0xffff000000000000UL) == 0xffff000000000000UL &&
	       v != 0xffffffffffffffffUL;
}

/* find "insmod" inside [base, base+SCAN) of a candidate task_struct */
static int find_comm(unsigned long base, int *off_out, char *buf, int buflen)
{
	int off;
	char tmp[256];

	for (off = 0; off + 256 <= SCAN; off += 128) {
		if (probe_kernel_read(tmp, (void *)(base + off), sizeof(tmp)))
			return -EFAULT;
		{
			int i;
			for (i = 0; i + 6 <= (int)sizeof(tmp); i++) {
				if (!memcmp(tmp + i, "insmod", 6)) {
					*off_out = off + i;
					memcpy(buf, tmp + i, buflen < 16 ? buflen : 16);
					return 0;
				}
			}
		}
	}
	return -ENOENT;
}

static int __init tp_init(void)
{
	unsigned long sp = rd_sp_el0(), w[MAXW];
	int i, found = 0, coff = 0;
	char comm[17];

	memset(comm, 0, sizeof(comm));
	pr_info("tprobe: sp_el0=%016lx\n", sp);
	pr_info("tprobe: OUR layout: sizeof(task_struct)=%zu comm=%zu pid=%zu "
		"tgid=%zu stack=%zu flags=%zu pfd=%zu ti_task=%zu ti_flags=%zu\n",
		sizeof(struct task_struct),
		offsetof(struct task_struct, comm),
		offsetof(struct task_struct, pid),
		offsetof(struct task_struct, tgid),
		offsetof(struct task_struct, stack),
		offsetof(struct task_struct, flags),
		offsetof(struct task_struct, pagefault_disabled),
		offsetof(struct thread_info, task),
		offsetof(struct thread_info, flags));

	if (probe_kernel_read(w, (void *)sp, sizeof(w))) {
		pr_info("tprobe: cannot read sp_el0 target\n");
		return 0;
	}
	for (i = 0; i < MAXW; i++)
		pr_info("tprobe: task+%03d = %016lx%s\n", i * 8, w[i],
			kptr(w[i]) ? "  <kptr>" : "");

	/* candidate 0: sp_el0 itself is the task (THREAD_INFO_IN_TASK) */
	if (kptr(sp) && find_comm(sp, &coff, comm, 16) == 0) {
		pr_info("tprobe: sp_el0 IS task; comm='%s' at +%d\n", comm, coff);
		found = 1;
	}
	/* otherwise: any pointer in the first words that leads to a task */
	if (!found) {
		for (i = 0; i < MAXW; i++) {
			if (!kptr(w[i]))
				continue;
			if (find_comm(w[i], &coff, comm, 16) == 0) {
				pr_info("tprobe: task = *(sp_el0+%d); comm='%s' at +%d\n",
					i * 8, comm, coff);
				found = 1;
				break;
			}
		}
	}
	if (!found)
		pr_info("tprobe: no task_struct candidate found\n");

	return 0;
}

static void __exit tp_exit(void) {}

module_init(tp_init);
module_exit(tp_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("current/task_struct layout probe");
