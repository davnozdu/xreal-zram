# xreal-zram — zram для XREAL One Pro (Artosyn art_sirius)

zram в прошивке очков отсутствует полностью, поэтому собрать «просто модуль из исходников»
нельзя: нужны Module.symvers ровно от той сборки ядра. Здесь мы собираем zram из ванильного
ядра 4.9.38 (та же версия, что у вендора) под конфиг, подобранный по живым признакам
работающего ядра.

## Что известно про целевое ядро (проверено по SSH на очках)

    uname -r            4.9.38  (#1 SMP Mon Sep 14 19:25:23 CST 2026)
    compatible          artosyn,kuiper-9411      (SoC AR9411 «Kuiper»)
    CPU                 Cortex-A53 (4x), aarch64
    vermagic vendor     "4.9.38 SMP mod_unload modversions aarch64"
    компилятор вендора  gcc 7.5.0 (Linaro 7.5-2019.12)
    zram               0 символов zram/zsmalloc в /proc/kallsyms, нет /sys/module/zram,
                       нет /dev/zram*, /proc/crypto без compression-алгоритмов
    lzo1x_1_compress    ЕСТЬ в ядре и экспортируется  -> crypto/lzo.ko достаточно модулем
    модули             /mod/*.ko загружаются (busybox insmod/modprobe), подписи не нужны
    swap               /usrdata/swapfile 256 МБ на eMMC (0% использования)
    память             MemTotal 244 МБ, MemAvailable ~145 МБ

## Признаки конфига вендора (из /sys и /proc, используются в config/glasses.fragment)

    нет /proc/cgroups                      -> CONFIG_CGROUPS=n, CONFIG_BLK_CGROUP=n
    нет каталога .../integrity у диска      -> CONFIG_BLK_DEV_INTEGRITY=n
    нет /dev/bsg и /sys/class/bsg          -> CONFIG_BLK_DEV_BSG=n
    нет /sys/kernel/debug/block            -> CONFIG_BLK_DEV_IO_TRACE=n
    нет /sys/kernel/debug/fail_make_request-> CONFIG_FAIL_MAKE_REQUEST=n
    .../device/power со runtime PM         -> CONFIG_PM=y
    dmesg: noop+deadline+cfq (cfq default) -> CONFIG_IOSCHED_{NOOP,DEADLINE,CFQ}=y
    vermagic без «preempt»                 -> CONFIG_PREEMPT_NONE=y (не PREEMPT)

Это важно, т.к. zram напрямую трогает `request_queue` (queuedata, limits, bio_split,
backing_dev_info) и `gendisk` (major, fops, queue, private_data, part0) — все поля,
сдвигаемые этими #ifdef-ами.

## Сборка

GitHub Actions, `.github/workflows/build.yml`, тулчейн 7.5.0 nolibc aarch64
(та же мажорная версия, что собирала вендорское ядро). Артефакт `zram-kmod-4.9.38`:

    zram.ko  zsmalloc.ko  lzo.ko  Module.symvers

Загрузка на очках:

    cp zsmalloc.ko lzo.ko zram.ko /tmp/
    insmod /tmp/zsmalloc.ko
    insmod /tmp/lzo.ko
    insmod /tmp/zram.ko
    echo 128M > /sys/block/zram0/disksize
    mkswap /dev/zram0 && swapon -p 100 /dev/zram0
    # старый swapfile оставляем вторым уровнем
    swapoff /usrdata/swapfile && swapon -p 10 /usrdata/swapfile

Откат: swapoff /dev/zram0, rmmod zram zsmalloc lzo. Если ядро упало — модуль нигде
не прописан, перезагрузка/переподключение возвращает систему в исходное состояние.

## Проверка совместимости ABI (обязательно до swapon)

CRCs у нас от ванильного дерева. Сначала сверяем __versions вендорских /mod/*.ko
с нашим Module.symvers: если CRCs совпадают по всем общим символам, заголовки вендора
не отличаются от ванильных и риск сдвига структур минимален.

## Ожидаемый эффект

zram памяти не добавляет: он сжимает анонимные страницы внутри RAM (~2:1 на lzo).
На 128 МБ диска реальная цена ~45–70 МБ RAM, выигрыш — скорость свопа и отсутствие
записи на eMMC. Просто «+150 МБ» он не даёт.
