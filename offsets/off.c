/* not a real module: every array's size is an offset, read back with readelf */
#include <linux/module.h>
#include <linux/sched.h>
#define O(f) char off_##f[offsetof(struct task_struct, f) + 1];
#define S(n, v) char sz_##n[(v) + 1];
O(stack) O(mm) O(pid) O(tgid) O(real_parent) O(parent) O(children) O(sibling)
O(group_leader) O(ptraced) O(ptrace_entry) O(pids) O(thread_group) O(thread_node)
O(vfork_done) O(set_child_tid) O(clear_child_tid) O(utime) O(gtime) O(prev_cputime)
O(nvcsw) O(start_time) O(real_start_time) O(min_flt) O(cputime_expires)
O(cpu_timers) O(ptracer_cred) O(real_cred) O(cred) O(comm) O(thread)
S(task_struct, sizeof(struct task_struct)) S(pid_link, sizeof(struct pid_link))
S(prev_cputime, sizeof(struct prev_cputime)) S(task_cputime, sizeof(struct task_cputime))
MODULE_LICENSE("GPL");
