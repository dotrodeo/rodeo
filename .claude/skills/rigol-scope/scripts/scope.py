#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.10"
# dependencies = ["pyvisa==1.16.2", "pyvisa-py==0.8.1", "pyusb==1.3.1"]
# ///
"""Drive a Rigol DHO800-series oscilloscope over USB (pyvisa + pyvisa-py + libusb)."""
import argparse, csv, os, sys, time, warnings

# pyusb finds libusb through ctypes, which doesn't always search Homebrew's folder.
os.environ["DYLD_FALLBACK_LIBRARY_PATH"] = ":".join(filter(None, [
    os.environ.get("DYLD_FALLBACK_LIBRARY_PATH"), "/opt/homebrew/lib", "/usr/local/lib", "/usr/lib"]))
import pyvisa

warnings.filterwarnings("ignore", module="pyvisa_py.tcpip")  # LAN discovery notices, irrelevant for USB

INVALID = 9.9e37
CHUNK = 10_000  # points per read; larger reads are untested on the DHO802


def connect(resource=None):
    rm = pyvisa.ResourceManager("@py")
    if not resource:
        found = [r for r in rm.list_resources("USB?*::INSTR") if r.split("::")[1].lower() in ("6833", "0x1ab1")]
        if not found:
            sys.exit("No Rigol USB instrument found. Check the cable (rear USB Device port), power, and libusb.")
        if len(found) > 1:
            sys.exit("Several Rigol instruments found, pass --resource: " + ", ".join(found))
        resource = found[0]
    inst = rm.open_resource(resource)
    inst.timeout = 10_000
    return inst


def q(inst, cmd):
    return inst.query(cmd).strip()


def block(inst, cmd):
    """Query an IEEE 488.2 definite-length binary block (#9<length><data>)."""
    return inst.query_binary_values(cmd, datatype="B", container=bytes)


def info(inst, a):
    print("identity  ", q(inst, "*IDN?"))
    print("trigger   ", q(inst, ":TRIG:STAT?"), "source", q(inst, ":TRIG:EDGE:SOUR?"), "level", q(inst, ":TRIG:EDGE:LEV?"))
    print("timebase  ", q(inst, ":TIM:MAIN:SCAL?"), "s/div, rate", q(inst, ":ACQ:SRAT?"), "Sa/s")
    for n in (1, 2):
        c = f":CHAN{n}:"
        print(f"channel {n} ", "on " if q(inst, c + "DISP?") == "1" else "off", q(inst, c + "SCAL?"), "V/div, offset",
              q(inst, c + "OFFS?"), "V, probe", q(inst, c + "PROB?") + "x,", q(inst, c + "COUP?"))


def measure(inst, a):
    for item in a.items:
        # A newly added item reads as invalid until the next acquisition, so retry briefly.
        for _ in range(6):
            v = float(q(inst, f":MEAS:ITEM? {item.upper()},CHAN{a.channel}"))
            if abs(v) < INVALID:
                break
            time.sleep(0.3)
        print(f"{item.upper()}: {'no valid reading' if abs(v) >= INVALID else format(v, '.6g')}")


def screenshot(inst, a):
    data = block(inst, ":DISP:DATA? PNG")
    if not data.startswith(b"\x89PNG"):
        sys.exit("The scope did not return a PNG")
    with open(a.out, "wb") as f:
        f.write(data)
    print(f"saved {a.out} ({len(data)} bytes)")


def waveform(inst, a):
    running = q(inst, ":TRIG:STAT?") != "STOP"
    if a.raw and running:
        inst.write(":STOP")  # full memory is only readable while stopped
        for _ in range(50):
            if q(inst, ":TRIG:STAT?") == "STOP":
                break
            time.sleep(0.1)
    try:
        for c in (f":WAV:SOUR CHAN{a.channel}", f":WAV:MODE {'RAW' if a.raw else 'NORM'}", ":WAV:FORM WORD"):
            inst.write(c)
        n = int(float(q(inst, ":ACQ:MDEP?"))) if a.raw else 1000
        inst.write(":WAV:STAR 1")
        inst.write(f":WAV:STOP {min(n, CHUNK)}")
        pre = [float(x) for x in q(inst, ":WAV:PRE?").split(",")]
        xinc, xorig, xref, yinc, yorig, yref = pre[4:10]
        vals = []
        for start in range(1, n + 1, CHUNK):
            stop = min(n, start + CHUNK - 1)
            inst.write(f":WAV:STAR {start}")
            inst.write(f":WAV:STOP {stop}")
            got = inst.query_binary_values(":WAV:DATA?", datatype="H", is_big_endian=False)
            if len(got) != stop - start + 1:
                sys.exit(f"Short read: {len(got)} of {stop - start + 1} points. Nothing saved.")
            vals += got
    finally:
        if a.raw and running:
            inst.write(":RUN")
    volts = [(v - yorig - yref) * yinc for v in vals]
    with open(a.out, "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["time_s", "volts"])
        w.writerows((f"{(i - xref) * xinc + xorig:.9g}", f"{v:.6g}") for i, v in enumerate(volts))
    print(f"saved {a.out}: {len(volts)} points, {xinc:.4g} s apart, "
          f"min {min(volts):.4g} V, max {max(volts):.4g} V, mean {sum(volts) / len(volts):.4g} V")


def scpi(inst, a):
    for c in a.commands:
        if "?" in c:
            print(c, "->", q(inst, c))
        else:
            inst.write(c)
            print(c, "sent")
    print("error queue:", q(inst, ":SYST:ERR?"))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--resource", help="VISA resource string, only needed with several Rigol instruments")
    s = p.add_subparsers(dest="cmd", required=True)
    s.add_parser("info").set_defaults(f=info)
    m = s.add_parser("measure"); m.set_defaults(f=measure)
    m.add_argument("items", nargs="+"); m.add_argument("-c", "--channel", type=int, default=1)
    g = s.add_parser("screenshot"); g.set_defaults(f=screenshot); g.add_argument("out")
    w = s.add_parser("waveform"); w.set_defaults(f=waveform); w.add_argument("out")
    w.add_argument("-c", "--channel", type=int, default=1)
    w.add_argument("--raw", action="store_true", help="full memory; briefly stops acquisition")
    r = s.add_parser("scpi"); r.set_defaults(f=scpi); r.add_argument("commands", nargs="+")
    a = p.parse_args()
    inst = connect(a.resource)
    try:
        a.f(inst, a)
    finally:
        inst.close()


if __name__ == "__main__":
    main()
