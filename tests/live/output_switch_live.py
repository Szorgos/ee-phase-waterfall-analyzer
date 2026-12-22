#!/usr/bin/env python3
"""Kimenetváltás aktív rendszerhang-felmintavételezésnél: a választott eszközön marad-e a kimeneti stream.
Indítás: tests/live/multiout_live.sh <build> python3 -I tests/live/output_switch_live.py [váltások=20]
A motor kimenetfigyelője másodpercenként fut, és újraépítés közben a régi eszközre köthette vissza a streamet. Ez csak
egybeeséskor látszik, ezért sok váltás kell, és a fázisuk körönként máshová esik."""
import os, subprocess, sys, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import live_upsample_live as k14  # noqa: E402
ul = k14.ul


def linked_sinks():
    """Az aqulify_sink_output stream tényleges céljai (pw-link)."""
    out = subprocess.run(["pw-link", "-l", "-o"], capture_output=True, text=True, timeout=5).stdout
    cur, sinks = "", set()
    for line in out.splitlines():
        if not line.startswith(" "):
            cur = line
        elif cur.startswith("aqulify_sink_output:") and "|->" in line:
            sinks.add(line.split("|->")[1].strip().split(":")[0])
    return sinks


def main():
    n = int(sys.argv[1]) if len(sys.argv) > 1 else 20
    ul.set_opts(rateMode="follow", keepAwake=False, upsampleRule=1, upsampleSystemAudio=True, upsampleEngine=0)
    p = subprocess.Popen([k14.pause_player_path(), "48000"], stderr=subprocess.DEVNULL)
    try:
        lu = k14.wait_for(lambda: (lambda x: x if x.get("active") and x.get("ownEngine") else None)(k14.live()), 10.0)
        k14.check(bool(lu), f"a rendszerhang-felmintavételezés aktív ({lu})")
        for i in range(n):
            sink = ("dac_b", "dac_a")[i % 2]
            time.sleep(i / n)
            k14.set_output_sink(sink)
            time.sleep(3.0)
            got = linked_sinks()
            k14.check(got == {sink}, f"{i + 1}. váltás: 3 s múlva is a kért {sink} szól (kapcsolat: {sorted(got)})")
    finally:
        p.terminate()
        p.wait(timeout=5)
    return 1 if k14.fails else 0


if __name__ == "__main__":
    sys.exit(main())
