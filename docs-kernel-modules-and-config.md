# Ядро XREAL One Pro: конфиг, модули, ABI

Документ фиксирует всё, что выяснено про ядро очков и про то, как в него догружать
свои модули. Всё проверено на живой железке (root@169.254.1.1) либо вытащено из
дампов в `firmware-dump/`.

## 1. Идентификация

    hostname             art_sirius
    compatible           artosyn,kuiper-9411     (SoC AR9411 «Kuiper», не AR9201)
    CPU                  4x Cortex-A53, aarch64, asimd/aes/pmull/crc32
    ядро                 4.9.38, #1 SMP Mon Sep 14 19:25:23 CST 2026
    собран вендором      gcc 7.5.0 (Linaro GCC 7.5-2019.12)
    vermagic             "4.9.38 SMP mod_unload modversions aarch64"
    cmdline              console=ttyS0,disable root=/dev/mmcblk0p19 mem=304m
                         flagfile=/usrdata/sirius-clean-system-flag nmi_watchdog=panic
    память               MemTotal 244104 kB, MemAvailable ~145 MB
    swap                 /usrdata/swapfile 256 MB на eMMC, swappiness 60

Модули вендора: 25 файлов в `/mod` (ar_*, camera_*, sony_oled_drv, 8189es, cryptodev,
trace-irqoff-us). Каталога `/lib/modules` нет, грузятся руками через busybox 1.25
(`/sbin/insmod`, `/sbin/modprobe`), подписи модулей не используются.

## 2. Конфиг ядра: как достали

В ядре `CONFIG_IKCONFIG=y` при `CONFIG_IKCONFIG_PROC=n` — поэтому `/proc/config.gz`
отсутствует, но сам конфиг зашит в образ. Он лежит в загрузочном разделе
(`mmcblk0p15`/`p16`) после маркера `IKCFG_ST`.

Формат нестандартный: gzip-заголовок испорчен (`1f 8b b0 1c f2 ff ff ff ...`),
поэтому `gzip`/`zlib` с автоопределением падают с «Unknown compression method».
Работает raw deflate (wbits=-15) со смещением 87 байт от конца маркера.

    xreal-zram/tools/extract_vendor_config.py firmware-dump/raw/p15.img > vendor.config

Результат сохранён, извлекать заново не нужно:

    xrealfirm/xreal-zram/config/vendor-4.9.38.config     (в git, репо davnozdu/xreal-zram)
    xrealfirm/conf/vendor-4.9.38.config                  (рабочая копия)
    86301 байт, 3510 строк, sha256 02836d8539dd7e47474d2bfa49ec3dc54d3f043984ba83344801cfcc520743c5

## 3. Что в конфиге важно (полный список — в файле)

    CONFIG_SMP=y  CONFIG_MODULES=y  CONFIG_MODULE_UNLOAD=y  CONFIG_MODVERSIONS=y
    CONFIG_MODULE_FORCE_LOAD=n      CONFIG_MODULE_SIG=n
    CONFIG_PREEMPT_NONE=y           # vermagic без "preempt"
    CONFIG_CGROUPS=n                # нет /proc/cgroups
    CONFIG_COMPACTION=n             CONFIG_TRANSPARENT_HUGEPAGE=n
    CONFIG_MIGRATION=y              CONFIG_NUMA=n
    CONFIG_BLK_DEV_BSG=n            CONFIG_BLK_DEV_INTEGRITY=n    CONFIG_BLK_DEV_IO_TRACE=n
    CONFIG_ZSMALLOC=n  CONFIG_CRYPTO_LZO=n  CONFIG_LZO_COMPRESS=y  CONFIG_LZO_DECOMPRESS=y
    CONFIG_SWAP=y  CONFIG_FUSE_FS=y  CONFIG_EXFAT_FS=y  CONFIG_BLK_DEV_LOOP=y
    CONFIG_TUN=n  CONFIG_CIFS=n  CONFIG_SQUASHFS=n  CONFIG_OVERLAY_FS=n  CONFIG_BTRFS_FS=n
    CONFIG_NETFILTER=n              CONFIG_TCP_CONG_ADVANCED=n (только cubic)
    CONFIG_MEDIA_SUPPORT=y  CONFIG_VIDEO_V4L2=y  CONFIG_VIDEO_DEV=y
    CONFIG_KALLSYMS=y (ALL=n)  CONFIG_SLUB_DEBUG=y  CONFIG_CMA=y  CONFIG_ZONE_DMA=y
    CONFIG_DEBUG_FS=y  CONFIG_WATCHDOG=y  CONFIG_WATCHDOG_NOWAYOUT=y

Практические следствия:

- `WATCHDOG_NOWAYOUT=y` — зависшее ядро ребутает аппаратный вотчдог, руками дёргать питание не нужно.
- `NETFILTER=n` — это bool, модулем не добавляется: iptables невозможен без пересборки ядра.
- `FUSE=y` + `/dev/fuse` — sshfs/squashfuse работают уже сейчас, без наших модулей.
- `CONFIG_TCP_CONG_ADVANCED=n` — tcp_bbr требует включить его в *нашей* сборке (ABI не меняет).

## 4. Как грузятся сторонние модули

Проверено на практике (lzo.ko из ванильного 4.9.38, собранный в CI):

1. `MODULE_FORCE_LOAD=n`, но это не блокирует: если у модуля вообще нет секции
   `__versions`, ядро пишет `lzo: no symbol version for module_layout` и **грузит**
   (taint). Отказ бывает только при наличии записи с неверным CRC
   («disagrees about version of symbol X»).
2. Значит для загрузки CRC не обязательны, но и проверки ABI тоже нет — раскладка
   структур целиком на нас. Отсюда правило: собирать только от вендорского конфига.
3. Отсутствующие символы видны сразу и точно: `insmod` печатает
   `Unknown symbol X`, что является прямым свидетельством о конфиге ядра.
   Так и выяснилось про COMPACTION (см. ниже).

## 5. Сборка модулей (репо davnozdu/xreal-zram)

    источник     ванильный linux-4.9.38 (kernel.org)
    тулчейн      gcc 7.5.0 nolibc aarch64 с mirrors.edge.kernel.org/pub/tools/crosstool
                 (та же мажорная версия, что у вендора)
    конфиг       config/vendor-4.9.38.config + только добавления =m
    хост         GitHub Actions ubuntu-22.04

Грабли, уже зашитые в workflow:

- Хостовый gcc 11+ по умолчанию `-fno-common`, а в 4.9 пре-генерированный dtc
  линкуется с двумя определениями `yylloc` → нужен `HOSTCFLAGS="... -fcommon"`.
- Путь распакованного кросс-тулчейна — `gcc-7.5.0-nolibc/aarch64-linux/bin`
  (не `x86_64-...`), лучше искать через `find`.
- zram в Kconfig делает `select CRYPTO_LZO`, что вшивает lzo в образ. Для модульной
  сборки строку `select CRYPTO_LZO` из `drivers/block/zram/Kconfig` надо убрать.
- zsmalloc в 4.9 вызывает `__SetPageMovable/__ClearPageMovable`, которые существуют
  только при `CONFIG_COMPACTION=y`. У вендора COMPACTION=n → при сборке с COMPACTION=y
  модуль падает на `Unknown symbol __SetPageMovable`. Собранный от вендорского
  конфига — грузится (там эти вызовы становятся inline-заглушками).
- `scripts/config --disable X` без выключения «селекторов» бесполезен: `olddefconfig`
  возвращает опции через `select`. Цепочки: SCHED_AUTOGROUP→CGROUPS,
  TRANSPARENT_HUGEPAGE→COMPACTION, SCSI_HISI_SAS→BLK_DEV_INTEGRITY,
  SCSI_SAS_ATTRS→BLK_DEV_BSG.

Гейт качества в CI: CRC `module_layout` из нашей сборки должен быть `197281889`
(значение из вендорских `.ko`), плюс сверка 225 наблюдаемых символов
(`vendor-ko/versions.json` против `Module.symvers`). Не совпало — сборка падает.

## 6. Какие опции двигают ABI

zram напрямую трогает `request_queue` (queuedata, limits, bio_split, backing_dev_info,
queue_flags) и `gendisk` (major, first_minor, fops, queue, private_data, part0,
disk_name), zsmalloc — поля `struct page`. Значит эти #ifdef-опции обязаны совпадать
с ядром:

    CONFIG_CGROUPS / CONFIG_BLK_CGROUP   -> blkcg-поля в request_queue и bio
    CONFIG_BLK_DEV_INTEGRITY             -> struct blk_integrity в queue и gendisk
    CONFIG_PM                            -> dev/rpm_status/nr_pending в queue
    CONFIG_BLK_DEV_IO_TRACE              -> blk_trace в queue
    CONFIG_BLK_DEV_THROTTLING            -> td в queue (зависит от BLK_CGROUP)
    CONFIG_SMP                           -> dkstats в hd_struct
    CONFIG_FAIL_MAKE_REQUEST             -> make_it_fail в hd_struct
    CONFIG_COMPACTION                    -> __SetPageMovable-вызовы в zsmalloc
    CONFIG_MEMCG (через CGROUPS)         -> mem_cgroup в struct page

## 7. Разметка eMMC (из /sys/block/mmcblk0/*/size)

    p1..p2    512K      p3 8M     p4 4M     p5 32M    p6 4M
    p7..p12   512K      p13 1M    p14 1M
    p15 5M, p16 5M                 <- boot: OTRA-контейнеры, два слота (A/B)
    p17 512K, p18 512K
    p19 256M, p20 256M             <- корневые ФС, два слота; сейчас root=p19 (ext4)
    p21 1G                         <- /usrdata (ext4, занято 841M)
    p22 2G
    mmcblk0boot0/boot1 4M          <- загрузчик, НЕ трогать

Загрузочный образ — контейнер `OTRA`, в заголовке имя платы `Sirius`, два поля
0xa20, 16-байтовый дайджест на смещении 0x40. Внутри — сжатый/упакованный payload,
raw-Image напрямую не парсится (magic `ARMd` в нём не на своём месте), DTB-magic
`d00dfeed` в контейнере не встречается. Наличие дайджеста и RSA-подобных структур
означает как минимум контроль целостности и, вероятно, проверку подписи
загрузчиком — это ключевой вопрос при подмене ядра.

## 9. Результат первого запуска zram (важно)

Собрано от вендорского конфига, загружено на очки:

    insmod lzo.ko        ok, /proc/crypto -> lzo / lzo-generic
    insmod zsmalloc.ko   ok (без __SetPageMovable: COMPACTION=n сработал)
    insmod zram.ko       ok, dmesg "zram: Added device: zram0", /dev/zram0 254:0
    echo 64M > .../disksize   ok, dmesg "zram0: detected capacity change from 0 to 67108864"
    /sbin/mkswap /dev/zram0   ЗАВИСЛО -> ребут аппаратным вотчдогом

То есть модули и инициализация работают, а первый реальный I/O в zram вешает ядро.
Логов нет: `CONFIG_PSTORE=n`, `console=ttyS0,disable`, `PANIC_TIMEOUT=-1` (ядро само не
перезагружается при панике), `KEXEC=n`, `MAGIC_SYSRQ=n`. Ребут даёт только
`CONFIG_WATCHDOG_NOWAYOUT=y`.

Следующий шаг диагностики — сверить ABI по размерам структур, а не по CRC:

    /sys/kernel/slab/request_queue/object_size  -> 1896  (в живом ядре)
    sizeof(struct request_queue) в нашей сборке -> см. шаг "ABI probe" в CI

Если размеры совпали — раскладка структур верна и висяк надо искать в другом месте
(например, в путях zsmalloc/crypto). Если нет — вендор патчил блочный слой, и это же
блокирует эквивалентную пересборку ядра из ванильного дерева.

## 10. Мелочи, на которые легко наступить

- `mkswap`, `swapon`, `swapoff` на очках есть как applet'ы busybox в `/sbin`, но
  в неинтерактивном `ssh` PATH без `/sbin` — вызывать `/sbin/mkswap` по полному пути.
- `insmod`/`modprobe` тоже только через `/sbin/...`.
- После ребута все наши модули исчезают: ничего не прописано в автозагрузку,
  состояние системы возвращается к исходному.
- `busybox swapon` не знает `-p`: приоритет задаётся порядком вызовов (первый
  `swapon` получает -1, следующий -2). Чтобы zram был основным, его надо включать
  первым, swapfile — вторым.
- Не проверять swap случайными данными (`/dev/urandom`): они не сжимаются, zram
  заполняется, и система уходит в OOM. Проверять нулями/текстом — тогда видно
  и сжатие, и дедупликацию (`same_pages` в `mm_stat`).

## 11. Причина зависания zram найдена и устранена (решающее)

Симптом: `mkswap /dev/zram0` и первый же `zs_malloc` роняли ядро. Локализовано до
инструкции `zs_malloc+0x2ac`: чтение `[x2, #1760]` при `x2 = 0`. По аннотированному
дизассемблеру (шаг CI «Annotated disassembly») это `current->pagefault_disabled++`,
то есть `pagefault_disable()` внутри `kmap_atomic()`.

Ключевое измерение (модуль `tprobe`, читает только через `probe_kernel_read`):

    sp_el0                    = ffffffc02cc62c00
    sp_el0 IS task            : строка "insmod" найдена по смещению +1304
    наша сборка (ванильный 4.9.38): comm @1288, pagefault_disabled @1760,
                                    thread_info.task @16, sizeof(task_struct)=2816

Вывод: вендорское ядро резолвит `current` как **сам `sp_el0`** (у них включён
`CONFIG_THREAD_INFO_IN_TASK=y` для arm64 — в ванильном 4.9 такого нет), а раскладка
`task_struct` сдвинута минимум на 16 байт. Наш модуль, собранный из ванильных
заголовков, разыменовывал `*(sp_el0+16)` (там у вендора нуль) и падал на первом же
обращении к `current`.

Решение (в CI, шаг «Patch - keep current out of the hot paths»): на arm64 нет
highmem, поэтому в `mm/zsmalloc.c` и `drivers/block/zram/zram_drv.c`
`kmap_atomic()/kunmap_atomic()` заменены на `page_address()` / пустышку, а
`pagefault_disable()/enable()` убраны. Это выкидывает `current` из горячих путей.

Результат на железе (256 МБ zram, приоритет -1, swapfile -2):

    insmod lzo/zsmalloc/zram           ok
    mkswap /dev/zram0                  ok (раньше — зависание)
    swapon /dev/zram0                  ok, /proc/swaps: 262140 kB
    запись 260 МБ нулей в tmpfs        swap занят на 98 МБ,
                                       mm_stat: orig 4.4 МБ / compr 0.69 МБ,
                                       same_pages 23978 -> ~1.1 МБ памяти

Скрипты: `/usrdata/opt/bin/zram-on.sh [size]` и `zram-off.sh` (в репо —
`xreal-zram/scripts/`). Автозагрузки нет, всё вручную.

Ограничение, которое остаётся: это обход, а не полноценная совместимость. Любой
модуль, которому нужен `current` (мьютексы с конкуренцией, `schedule()`,
`copy_from_user` в спящих путях), всё ещё будет портить память. Для zram обхода
достаточно, потому что `CONFIG_PREEMPT_NONE=y` убирает `preempt_count` из
спинлоков, а `kmap_atomic` мы заменили.


## 8. Замена ядра целиком: чего не хватает для решения

Что уже есть: полный набор дампов (p1..p18, корневые ФС p19/p20, содержимое
/usrdata), вендорский конфиг, рабочий root-доступ, два слота boot и два слота rootfs.

Что неизвестно и определяет риск «кирпича»:

1. Проверяет ли загрузчик подпись/дайджест OTRA-контейнера (если да — наш образ
   просто не запустится, это мягкий отказ, не кирпич).
2. Есть ли откат на второй слот (A/B retry) и как выставляется активный слот —
   вероятно, во флагах p17/p18 или в `/usrdata/sirius-clean-system-flag`.
3. Есть ли физический путь восстановления при нерабочем boot: UART (в cmdline
   `console=ttyS0`) и/или USB download/maskrom-режим SoC. Без этого «кирпич»
   восстанавливается только программатором.
4. Какие патчи вендор наложил на core-ядро. Большая часть вендорского кода — именно
   модули в `/mod`, но что-то может быть вшито (framebuffer, mmz, dpgdc-обвязка).
   Проверяется сравнением распакованного образа со сборкой из ванильного дерева
   с тем же конфигом — но для этого сначала нужно распаковать payload OTRA.

## 12. Настоящая причина: вендор — это 4.9.38 + arm64 THREAD_INFO_IN_TASK из 4.10 (2026-12-08)

Пункт 11 нашёл симптом (`current` = `sp_el0`), но обход «убрать current из горячих путей»
лечит только zram. Причина системная, и её видно прямо в конфиге:

    CONFIG_THREAD_INFO_IN_TASK=y      есть в vendor-4.9.38.config (строка 41)

В ванильном 4.9 arm64 не умеет этот режим, и `olddefconfig` **молча выкидывает** опцию.
Поэтому все наши сборки до сих пор шли с другой раскладкой `task_struct` и `thread_info`.

Доказательства — дизассемблер всех 25 вендорских модулей из /mod (debugfs rdump из p19.img):

    current               mrs xN, sp_el0 без разыменования (у нас было *(sp_el0+16))
    thread_info.addr_limit  [sp_el0, #0x8]     (access_ok в copy_*_user, 470 мест)
    thread_info.preempt     w[sp_el0, #0x10]   (in_interrupt)
    task->mm              #0x2a8               (hil_vma_check, usr_virt_to_phys)
    task->pid             #0x358               (200 мест)
    task->comm            #0x518               (trace-irqoff-us: strlcpy(current->comm))
    cpu_number            импортируется per-cpu символ (57c82954e77f, v4.10)

Это ровно серия Mark Rutland «arm64: move thread_info off of the task stack» (v4.10,
c02433dd6de3 и соседние). Её же бэкпортили в Android 4.9.

Что сделано (ветка `kmods-abi` в davnozdu/xreal-zram):

- `patches/thread_info_in_task.py` переводит заголовки ванильного дерева на вендорскую
  раскладку: `select THREAD_INFO_IN_TASK`, `asm/current.h` = sp_el0, `thread_info`
  = {flags, addr_limit, preempt_count}, `raw_smp_processor_id()` через `cpu_number`.
  vmlinux из дерева не собирается, патч касается только того, что видит модуль.
- `probe/abigate.c`: BUILD_BUG_ON на все пять смещений (сборка падает при расхождении)
  и проверка на живом ядре (load-and-refuse, только probe_kernel_read).
- `tools/config_gate.py`: сборка падает, если olddefconfig включил `=y` то, чего нет у
  вендора (уже поймал zlib для pstore), или изменил вендорскую опцию. Исключения
  документированы в `config/allowed-new-y.txt` и `config/allowed-dropped.txt`.

Состояние: после патча совпали addr_limit, preempt_count, mm, pid. **comm не совпал**:
у нас 0x508, у вендора 0x518. Значит, между pid (0x358) и comm у вендора есть ещё
16 байт собственной правки, и конфиг их не объясняет (VIRT_CPU_ACCOUNTING_GEN,
NO_HZ_FULL, STACKPROTECTOR выключены). Наши смещения полей от pid до comm печатает
шаг CI «task_struct offsets». Чтобы найти вставку, нужен один прогон `tlayout.ko`
на очках: он читает task_struct процесса insmod и печатает самоуказатели (пустые
list_head, group_leader == task, cred == real_cred). После этого — одна строка в патче
и полный зелёный гейт. До этого момента модули, использующие поля после pid (cred,
comm, signal, files, fs), считать небезопасными. zram/lzo/zsmalloc к ним не обращаются.

### 12.1 Решено (2026-12-08, вечер)

`tlayout.ko` на живом ядре (самоуказатели и метки времени процесса insmod) показал:
вендор вставил **два u64 сразу после `real_start_time`** (метка времени в нс и длительность
в нс). До них раскладка = ваниль + THREAD_INFO_IN_TASK, после них = ваниль + 16.
Патч добавляет `__vendor_ts`, `__vendor_dur`; `abigate.ko` проверяет 14 смещений при
сборке и на живом ядре: **PASS** (comm/pid/cpu/mm/preempt_count). Обход «current вне
горячих путей» больше не нужен. Сборка CI ветки `kmods-abi` зелёная: 60 модулей +
статические `wg`, `ip`, `iperf3`.

## 13. USB 3.0: что есть в железе и почему не включается

- Гаджет сейчас на **dwc2** (`8080000.usb`, только USB 2.0 HS). В DT есть **dwc3**
  (`/soc/artosyn_dwc3@0809f000/dwc3@08100000`, super-speed, otg, `status=disabled`),
  такты USB3 включены, PHY живы. dwc2 и dwc3 делят USB2 PHY `0A114000`, USB3 идёт через
  комбо-PHY `typec_combophy@0a0b0000` (USB3/DP).
- Очки объявляют DP alt mode с `vdo=0x405` (DT `aw35615/connector/altmodes`):
  **только pin assignment C** (4 линии DP). И Mac, и OnePlus входят в DP на 2.4 с
  загрузки (до userspace), отказ от видео в UI телефона линии не освобождает.
- Mac на Exit Mode ответил NAK; Attention с «USB configuration request» (`dpattn.ko`)
  привёл к перезагрузке очков (лога нет — перед такими опытами грузить pstore/ramoops).
- Вывод: USB3 (или DP 2 линии + USB3, pin D = vdo 0x0c05) возможен только если очки
  с загрузки объявляют иной vdo, то есть правка DT в boot-образе. Готово к моменту, когда
  линии свободны: `usb3en.ko` (включение dwc3, отчёт mode=0) и `scripts/usb3-try.sh`
  (перенос гаджета с откатом на dwc2 / ребут).
