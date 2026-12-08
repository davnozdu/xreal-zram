#!/usr/bin/env python3
"""
Гейт конфига: итоговый .config должен совпадать с вендорским во всём, кроме
добавленных =m и разрешённых bool-подопций модулей.

  config_gate.py <vendor.config> <out/.config> <allowed-new-y.txt> <kernel-src>

Падает, если:
  * опция была у вендора =y/значением, а у нас стала другой (кроме символов,
    которых нет в ванильном Kconfig - это вендорские драйверы, на модули не влияют);
  * опция появилась =y, а её нет в allowed-new-y.txt (значит, select втащил
    что-то в образ, которого в ядре очков нет).
"""
import fnmatch
import pathlib
import re
import sys

vendor_p, out_p, allow_p, ksrc = sys.argv[1:5]
dropped_p = sys.argv[5] if len(sys.argv) > 5 else None


def load(p):
    d = {}
    for line in open(p, encoding="utf-8", errors="replace"):
        m = re.match(r"^CONFIG_([A-Z0-9_]+)=(.*)$", line)
        if m:
            d[m.group(1)] = m.group(2)
            continue
        m = re.match(r"^# CONFIG_([A-Z0-9_]+) is not set$", line)
        if m:
            d[m.group(1)] = "n"
    return d


vendor, out = load(vendor_p), load(out_p)
def names(p):
    return [l.split("#")[0].strip() for l in open(p) if l.split("#")[0].strip()]


allow = names(allow_p)
dropped = set(names(dropped_p)) if dropped_p else set()
known = set()
for kc in pathlib.Path(ksrc).rglob("Kconfig*"):
    for m in re.finditer(r"^\s*(?:menu)?config\s+([A-Z0-9_]+)", kc.read_text(errors="replace"), re.M):
        known.add(m.group(1))

bad = []
for sym, v in sorted(vendor.items()):
    o = out.get(sym, "n")
    if v == o or sym not in known:
        continue
    if v == "n" and o == "m":
        continue  # наши модули
    if v == "n" and o == "y" and any(fnmatch.fnmatch(sym, a) for a in allow):
        continue  # разрешённые меню/подопции
    if sym in dropped and o == "n":
        continue  # вендорские select-цепочки, см. allowed-dropped.txt
    bad.append(f"CHANGED  {sym}: vendor={v} ours={o}")
for sym, o in sorted(out.items()):
    if sym in vendor or o in ("n", "m"):
        continue
    if o == "y" and not any(fnmatch.fnmatch(sym, a) for a in allow):
        bad.append(f"NEW-Y    {sym}=y (not in allowed-new-y.txt)")
    elif o not in ("y",) and sym in known and sym not in vendor:
        pass  # новые int/string подопции новых модулей

added = sorted(s for s, o in out.items() if o == "m" and vendor.get(s, "n") != "m")
print(f"config_gate: {len(added)} new modules: {' '.join(added)}")
for b in bad:
    print("config_gate:", b)
sys.exit(1 if bad else 0)
