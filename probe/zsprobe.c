/*
 * zsprobe - проверка zsmalloc без блочного слоя.
 *
 * Зачем: zram на очках грузится и принимает disksize, но первый I/O вешает
 * ядро. Логов после зависания нет (CONFIG_PSTORE=n, console=ttyS0,disable,
 * PANIC_TIMEOUT=-1), поэтому каждый шаг пишется и в dmesg, и в файл на eMMC —
 * файл переживает ребут и показывает, на каком шаге всё встало.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/zsmalloc.h>

#define ZLOG_PATH "/usrdata/zsprobe.log"

static void zlog(const char *fmt, ...)
{
	char buf[192];
	va_list ap;
	int len;
	struct file *f;
	loff_t pos = 0;

	va_start(ap, fmt);
	len = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);

	pr_info("zsprobe: %s", buf);

	/* O_SYNC + vfs_fsync обязательны: без них запись остаётся в page cache
	 * и теряется при сбросе вотчдогом (проверено - лог оказался пустым).
	 */
	f = filp_open(ZLOG_PATH, O_WRONLY | O_CREAT | O_APPEND | O_SYNC, 0644);
	if (!IS_ERR(f)) {
		vfs_write(f, buf, len, &pos);
		vfs_fsync(f, 0);
		filp_close(f, NULL);
	}
}

static int __init zsprobe_init(void)
{
	struct zs_pool *pool;
	unsigned long handle[8];
	int i, n = 8, err = 0;
	void *p;

	zlog("begin\n");

	pool = zs_create_pool("zsprobe");
	zlog("pool=%px\n", pool);
	if (!pool)
		return -ENOMEM;

	for (i = 0; i < n; i++) {
		zlog("malloc[%d] size=%lu\n", i, (unsigned long)PAGE_SIZE);
		handle[i] = zs_malloc(pool, PAGE_SIZE, GFP_KERNEL);
		zlog("handle[%d]=%lx\n", i, handle[i]);
		if (!handle[i]) {
			err = -ENOMEM;
			n = i;
			break;
		}
		p = zs_map_object(pool, handle[i], ZS_MM_RW);
		zlog("mapped[%d]=%px\n", i, p);
		if (!p) {
			err = -ENOMEM;
			n = i + 1;
			break;
		}
		memset(p, 0xaa, PAGE_SIZE);
		zs_unmap_object(pool, handle[i]);
		zlog("unmapped[%d]\n", i);
	}

	for (i = 0; i < n; i++)
		zs_free(pool, handle[i]);
	zlog("freed all, destroying pool\n");
	zs_destroy_pool(pool);
	zlog("done err=%d\n", err);
	return 0;
}

static void __exit zsprobe_exit(void)
{
	zlog("unloaded\n");
}

module_init(zsprobe_init);
module_exit(zsprobe_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("zsmalloc smoke test with on-disk breadcrumbs");
