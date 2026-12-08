/*
 * abigate: ABI gate for modules built against the XREAL One Pro kernel.
 *
 * Build time: static asserts on the task_struct / thread_info offsets that
 * the vendor's own modules use (taken from their disassembly).  A tree that
 * does not match the vendor kernel fails to compile.
 *
 * Load time: reads the same fields of the live `current` through
 * probe_kernel_read() (a wrong pointer turns into -EFAULT, not an oops),
 * prints a verdict and always refuses to stay loaded (-EAGAIN), so running
 * it leaves nothing behind.
 *
 *   insmod abigate.ko   ->  "abigate: PASS ..."  then "Resource temporarily unavailable"
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/sched.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/smp.h>
#include <linux/cpumask.h>
#include <linux/preempt.h>

/* vendor ground truth (ar_osal.ko / trace-irqoff-us.ko disassembly) */
#define V_ADDR_LIMIT	0x8
#define V_PREEMPT	0x10
#define V_MM		0x2a8
#define V_PID		0x358
#define V_COMM		0x518
/* measured on the live kernel with tlayout.ko (self-pointers, timestamps) */
#define V_TGID		0x35c
#define V_GROUP_LEADER	0x390
#define V_THREAD_NODE	0x410
#define V_START_TIME	0x488
#define V_MIN_FLT	0x4a8
#define V_CPU_TIMERS	0x4d0
#define V_CRED		0x510
#define V_SYSVSHM	0x538
#define V_PENDING	0x588

#define OFF(m) offsetof(struct task_struct, m)

static inline void static_assert_ti(void)
{
	BUILD_BUG_ON(OFF(thread_info.addr_limit) != V_ADDR_LIMIT);
	BUILD_BUG_ON(OFF(thread_info.preempt_count) != V_PREEMPT);
	BUILD_BUG_ON(OFF(mm) != V_MM);
	BUILD_BUG_ON(OFF(pid) != V_PID);
	BUILD_BUG_ON(OFF(comm) != V_COMM);
	BUILD_BUG_ON(OFF(tgid) != V_TGID);
	BUILD_BUG_ON(OFF(group_leader) != V_GROUP_LEADER);
	BUILD_BUG_ON(OFF(thread_node) != V_THREAD_NODE);
	BUILD_BUG_ON(OFF(start_time) != V_START_TIME);
	BUILD_BUG_ON(OFF(min_flt) != V_MIN_FLT);
	BUILD_BUG_ON(OFF(cpu_timers) != V_CPU_TIMERS);
	BUILD_BUG_ON(OFF(cred) != V_CRED);
	BUILD_BUG_ON(OFF(sysvshm) != V_SYSVSHM);
	BUILD_BUG_ON(OFF(pending) != V_PENDING);
}

static unsigned long rd_sp_el0(void)
{
	unsigned long v;

	asm volatile("mrs %0, sp_el0" : "=r"(v));
	return v;
}

static int __init ag_init(void)
{
	unsigned long t = rd_sp_el0(), addr_limit = 0, mm = 0;
	int pid = 0, pc = -1, cpu, fails = 0;
	char comm[TASK_COMM_LEN] = "";

	static_assert_ti();

	/* our `current` must be the raw sp_el0, exactly like vendor modules */
	if ((unsigned long)current != t) {
		pr_err("abigate: FAIL current=%p sp_el0=%lx\n", current, t);
		return -EINVAL;
	}
	if (probe_kernel_read(&addr_limit, (void *)(t + V_ADDR_LIMIT), 8) ||
	    probe_kernel_read(&pc, (void *)(t + V_PREEMPT), 4) ||
	    probe_kernel_read(&mm, (void *)(t + V_MM), 8) ||
	    probe_kernel_read(&pid, (void *)(t + V_PID), 4) ||
	    probe_kernel_read(comm, (void *)(t + V_COMM), sizeof(comm) - 1)) {
		pr_err("abigate: FAIL cannot read task at %lx\n", t);
		return -EFAULT;
	}

	cpu = raw_smp_processor_id();	/* per-cpu cpu_number */

	if (strncmp(comm, "insmod", 6)) {
		pr_err("abigate: FAIL comm='%s'\n", comm); fails++;
	}
	if (pid <= 1 || pid != task_pid_nr(current)) {
		pr_err("abigate: FAIL pid=%d task_pid_nr=%d\n", pid, task_pid_nr(current)); fails++;
	}
	if (!mm || (unsigned long)current->mm != mm) {
		pr_err("abigate: FAIL mm=%lx current->mm=%p\n", mm, current->mm); fails++;
	}
	if (addr_limit != (unsigned long)USER_DS && addr_limit != (unsigned long)KERNEL_DS) {
		pr_err("abigate: FAIL addr_limit=%lx\n", addr_limit); fails++;
	}
	if (pc != preempt_count() || in_interrupt()) {
		pr_err("abigate: FAIL preempt_count raw=%d macro=%d\n", pc, preempt_count()); fails++;
	}
	if (cpu < 0 || cpu >= nr_cpu_ids) {
		pr_err("abigate: FAIL cpu=%d nr_cpu_ids=%d\n", cpu, nr_cpu_ids); fails++;
	}

	if (fails)
		pr_err("abigate: FAIL (%d checks)\n", fails);
	else
		pr_info("abigate: PASS comm=%s pid=%d cpu=%d mm=%lx addr_limit=%lx pc=%d\n",
			comm, pid, cpu, mm, addr_limit, pc);
	return -EAGAIN;	/* never stay loaded */
}

module_init(ag_init);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("XREAL One Pro module ABI gate (load-and-refuse)");
