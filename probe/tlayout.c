/*
 * tlayout: map the vendor task_struct between pid and comm, read-only.
 * For the insmod task: empty list_heads point to themselves, group_leader
 * points to the task, real_cred == cred, pid/tgid equal the pid.
 * Reads go through probe_kernel_read(); the module refuses to stay loaded.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/uaccess.h>
#include <linux/string.h>
#include <linux/timekeeping.h>

#define FROM 0x300
#define TO   0x600

static int __init tl_init(void)
{
	unsigned long t, v, prev = 0;
	unsigned int pid = 0;
	char buf[8];
	int off;

	asm volatile("mrs %0, sp_el0" : "=r"(t));
	if (probe_kernel_read(&pid, (void *)(t + 0x358), 4))
		return -EFAULT;
	pr_info("tlayout: task=%lx pid=%u\n", t, pid);
	for (off = FROM; off < TO; off += 4) {
		unsigned int u;

		if (probe_kernel_read(&u, (void *)(t + off), 4))
			return -EFAULT;
		if (u == pid)
			pr_info("tlayout: +0x%03x u32 == pid\n", off);
	}
	for (off = FROM; off < TO; off += 8) {
		if (probe_kernel_read(&v, (void *)(t + off), 8))
			return -EFAULT;
		if (v == t)
			pr_info("tlayout: +0x%03x -> task (group_leader?)\n", off);
		else if (v == t + off)
			pr_info("tlayout: +0x%03x -> self (empty list_head)\n", off);
		else if (v == t + off - 8)
			pr_info("tlayout: +0x%03x -> self-8 (empty list_head.prev)\n", off);
		else if (v && v == prev)
			pr_info("tlayout: +0x%03x == +0x%03x (cred/real_cred?) %lx\n", off, off - 8, v);
		memcpy(buf, &v, 8);
		if (!memcmp(buf, "insmod", 6))
			pr_info("tlayout: +0x%03x \"insmod\" (comm)\n", off);
		prev = v;
	}
	pr_info("tlayout: now mono=%llu boot=%llu\n", ktime_get_ns(), ktime_get_boot_ns());
	for (off = 0x418; off < 0x4d0; off += 8) {
		if (probe_kernel_read(&v, (void *)(t + off), 8))
			return -EFAULT;
		pr_info("tlayout: raw +0x%03x = %016lx (%lu)\n", off, v, v);
	}
	return -EAGAIN;
}
module_init(tl_init);
MODULE_LICENSE("GPL");
