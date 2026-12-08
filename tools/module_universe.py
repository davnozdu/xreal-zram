#!/usr/bin/env python3
"""module_universe.py - every module that can be built for the vendor kernel
without changing the kernel image itself.

  module_universe.py <ksrc> <vendor.config> <outdir>

1. vendor config, every "# CONFIG_X is not set" turned into CONFIG_X=m
2. olddefconfig (kconfig drops =m on bools and on anything whose deps are off)
3. every symbol that came out =y but was not =y in the vendor config is forced
   back to "not set"; repeat 2-3 until nothing changes
Symbols still =m at the fixed point are reachable modules. Symbols that stay =y
against our will (forced by a select) are reported: the modules that need them
would change the image.
Writes <outdir>/.config, universe.txt (SYM<TAB>Kconfig file<TAB>prompt) and
forced-y.txt.
"""
import os, re, subprocess, sys

ksrc, vendor, out = sys.argv[1:4]
os.makedirs(out, exist_ok=True)

def parse(path):
    d = {}
    for l in open(path):
        m = re.match(r'^CONFIG_(\w+)=(.*)$', l)
        if m: d[m.group(1)] = m.group(2); continue
        m = re.match(r'^# CONFIG_(\w+) is not set', l)
        if m: d[m.group(1)] = 'n'
    return d

v = parse(vendor)
cfg = dict(v)
for k, val in v.items():
    if val == 'n':
        cfg[k] = 'm'
forced_off = set()

def write(d):
    with open(os.path.join(out, '.config'), 'w') as f:
        for k, val in d.items():
            f.write(f'# CONFIG_{k} is not set\n' if val == 'n' else f'CONFIG_{k}={val}\n')

env = dict(os.environ, ARCH='arm64')
for it in range(30):
    write(cfg)
    subprocess.run(['make', '-C', ksrc, f'O={os.path.abspath(out)}', 'olddefconfig'],
                   env=env, check=True, stdout=subprocess.DEVNULL)
    r = parse(os.path.join(out, '.config'))
    bad = [k for k, val in r.items() if val == 'y' and v.get(k, 'n') != 'y' and k not in forced_off]
    print(f'iteration {it}: {sum(1 for x in r.values() if x == "m")} modules, {len(bad)} new =y forced off')
    if not bad:
        break
    for k in bad:
        r[k] = 'n'; forced_off.add(k)
    cfg = r

final = parse(os.path.join(out, '.config'))
stuck = sorted(k for k, val in final.items() if val == 'y' and v.get(k, 'n') != 'y')
mods = sorted(k for k, val in final.items() if val == 'm')

# where is each symbol defined, and its prompt
where = {}
for root, _, files in os.walk(ksrc):
    for fn in files:
        if not fn.startswith('Kconfig'): continue
        p = os.path.join(root, fn)
        try: lines = open(p, errors='replace').read().split('\n')
        except Exception: continue
        for i, l in enumerate(lines):
            m = re.match(r'^\s*(?:menu)?config\s+(\w+)\s*$', l)
            if m and m.group(1) in final and m.group(1) not in where:
                prompt = ''
                for l2 in lines[i+1:i+6]:
                    mm = re.match(r'^\s*(?:tristate|bool)\s+"([^"]*)"', l2)
                    if mm: prompt = mm.group(1); break
                where[m.group(1)] = (os.path.relpath(p, ksrc), prompt)

with open(os.path.join(out, 'universe.txt'), 'w') as f:
    for k in mods:
        w, pr = where.get(k, ('?', ''))
        f.write(f'{k}\t{w}\t{pr}\n')
with open(os.path.join(out, 'forced-y.txt'), 'w') as f:
    f.write('\n'.join(stuck) + '\n')
print(f'{len(mods)} reachable modules, {len(stuck)} symbols stuck at =y (see forced-y.txt)')
