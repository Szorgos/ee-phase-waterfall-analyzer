#!/usr/bin/env python3
"""Windowsos összeomlás-bejegyzés (AQ_CRASH …) visszakeresése: melyik függvényben volt a hiba.

Kell hozzá UGYANANNAK a kiadásnak a térképfájlja (Aqulify.map): a release.yml "Aqulify-Windows-terkep" munkaterméke.
Más fordítás térképe hibás függvényt ad, ezt a szkript nem tudja felismerni.

Használat:
  python tools/crash_symbol.py Aqulify.map "AQ_CRASH exception=0x… address=0x… module=exe+0x1a2b base=0x…"
  python tools/crash_symbol.py Aqulify.map 0x<cím> 0x<betöltési cím>
  python tools/crash_symbol.py Aqulify.map - < previous-run.txt        (minden AQ_CRASH sor a bemenetről)

Amit nem ad meg: ha a cím nem a főprogramban van (pl. sérült memóriánál mindig ntdll.dll), a függvény nem derül ki.
A fordító által beolvasztott (inline) függvény helyett a befogadó függvény neve látszik.
A sor végén access= (olvasás / írás / végrehajtás), at= (a hibás memóriacím) és crashed= (az összeomlott szál) áll.
Kilépési kód: 0 = megvan, 1 = nem található, 2 = hibás bemenet.
"""
import re
import sys

# Az lld térképe: cím (RVA)  méret  igazítás, majd behúzva a kimeneti szakasz, a bemeneti fájl és a szimbólum
ROW = re.compile(r"^\s*([0-9a-fA-F]{8,16})\s+([0-9a-fA-F]{8,16})\s+(\d+)(\s+)(\S.*)$")


def load(path):
    """(szakaszok, szimbólumok): a szakasz (kezdet, vég, név), a szimbólum (cím, név)."""
    sections, symbols = [], []
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = ROW.match(line)
            if not m:
                continue
            addr, size, indent, name = int(m[1], 16), int(m[2], 16), len(m[4]), m[5].rstrip()
            if indent <= 1:
                sections.append((addr, addr + size, name))
            elif indent >= 17 and not name.startswith("."):   # a .l_… a futtatókörnyezet belső címkéje
                symbols.append((addr, name))
    symbols.sort(key=lambda s: s[0])
    return sections, symbols


def find(sections, symbols, rva):
    """A cím előtti legközelebbi szimbólum ugyanabban a végrehajtható szakaszban: (név, eltolás) vagy None."""
    text = next(((lo, hi) for lo, hi, n in sections if n == ".text" and lo <= rva < hi), None)
    if text is None:
        return None
    best = None
    for addr, name in symbols:
        if addr > rva:
            break
        if addr >= text[0]:
            best = (name, rva - addr)
    return best


def explain(sections, symbols, line):
    m = re.search(r"module=(\S+?)\+0x([0-9a-f]+)", line)
    if not m:
        print("? (a cím nem esik betöltött modulba, vagy a bejegyzésben nincs modul)")
        return 1
    if m[1] != "exe":
        print(f"{m[1]}+0x{m[2]} (nem a főprogram: a függvény ebből nem derül ki)")
        return 1
    return report(sections, symbols, int(m[2], 16))


def report(sections, symbols, rva):
    hit = find(sections, symbols, rva)
    if hit is None:
        print(f"exe+0x{rva:x}: nincs függvény ezen a címen (más fordítás térképe?)")
        return 1
    print(f"{hit[0]} +0x{hit[1]:x}  (exe+0x{rva:x})")
    return 0


def main(argv):
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    if len(argv) not in (3, 4):
        print(__doc__)
        return 2
    sections, symbols = load(argv[1])
    if not sections or not symbols:
        print(f"{argv[1]}: nem lld-térképfájl")
        return 2
    if len(argv) == 4:
        rva = int(argv[2], 16) - int(argv[3], 16)
        return report(sections, symbols, rva)
    text = sys.stdin.read() if argv[2] == "-" else argv[2]
    lines = [l for l in re.split(r"\\n|\n", text) if "AQ_CRASH exception=" in l]
    if not lines:
        print("nincs AQ_CRASH exception= sor a bemenetben")
        return 2
    return max(explain(sections, symbols, l) for l in lines)


if __name__ == "__main__":
    sys.exit(main(sys.argv))