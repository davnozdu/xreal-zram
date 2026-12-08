#!/usr/bin/env python3
"""Сверка CRCs вендорских модулей с CRC нашего ванильного сборочного дерева.

Использование: compare_crc.py Module.symvers vendor-ko/versions.json
"""
import json
import sys


def load_symvers(path):
    crcs = {}
    for line in open(path, encoding='utf-8', errors='replace'):
        parts = line.rstrip('\n').split('\t')
        if len(parts) < 2:
            continue
        crc, sym = parts[0], parts[1]
        try:
            crcs[sym] = int(crc, 16)
        except ValueError:
            continue
    return crcs


def main():
    symvers, vers_json = sys.argv[1], sys.argv[2]
    crcs = load_symvers(symvers)
    vend = json.load(open(vers_json))

    print(f'our Module.symvers: {len(crcs)} symbols')
    ml = crcs.get('module_layout')
    print('module_layout: ours=%s vendor=197281889 %s'
          % (ml, 'MATCH' if ml == 197281889 else 'MISMATCH'))

    total = same = 0
    miss = []
    for ko, info in vend.items():
        for name, crc in info['versions']:
            crc = int(crc, 16) if isinstance(crc, str) else crc
            if name not in crcs:
                continue
            total += 1
            if crcs[name] == crc:
                same += 1
            else:
                miss.append((ko, name, hex(crc), hex(crcs[name])))

    print(f'common symbols checked: {total}, crc equal: {same}, differ: {len(miss)}')
    for row in miss[:40]:
        print('  DIFF %-18s %-28s vendor=%s ours=%s' % row)
    if total and same == total:
        print('RESULT: headers identical for all observed symbols')
    elif total:
        print('RESULT: %.1f%% match' % (100.0 * same / total))


if __name__ == '__main__':
    main()
