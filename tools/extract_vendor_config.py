#!/usr/bin/env python3
"""Извлекает вендорский конфиг ядра (IKCONFIG) из дампа загрузочного раздела.

У очков /proc/config.gz нет (CONFIG_IKCONFIG_PROC=n), но CONFIG_IKCONFIG=y:
сжатый конфиг лежит внутри образа ядра. Формат blob'а нестандартный —
gzip-заголовок испорчен (1f 8b b0 1c f2 ff ff ff ff ff ff ff ff), поэтому
zlib/gzip его не берут; работает raw deflate с окном -15, начиная с 87 байт
после маркера IKCFG_ST.

    ./extract_vendor_config.py firmware-dump/raw/p15.img > vendor.config
"""
import sys
import zlib

MARK = b"IKCFG_ST"
# Смещение рабочего raw-deflate потока от конца маркера. Проверено на p15/p16.
DEFLATE_OFFSET = 87


def extract(path, offset=DEFLATE_OFFSET):
    data = open(path, 'rb').read()
    i = data.find(MARK)
    if i < 0:
        raise SystemExit(f'{path}: no IKCFG_ST marker')
    start = i + len(MARK) + offset
    out = zlib.decompressobj(-15).decompress(data[start:start + 400000])
    if b'CONFIG_ARM64' not in out[:4096]:
        raise SystemExit(f'{path}: marker found but payload is not a kernel config')
    return out


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    offset = int(sys.argv[2]) if len(sys.argv) > 2 else DEFLATE_OFFSET
    cfg = extract(sys.argv[1], offset)
    sys.stdout.buffer.write(cfg)


if __name__ == '__main__':
    main()
