#!/usr/bin/env python3
"""Where rodeo-groovebox's audio callback spends its time, for each effect, on a
Rodeo plugged into this computer. It plays the patterns loaded now, puts each
track effect on all four tracks in turn (then each send effect), and prints the
profile command's sections (src/remote.h, 28), in % of a block's time.

    pip3 install mido python-rtmidi
    python3 instruments/rodeo-groovebox/firmware/tools/cpu_profile.py           # every effect
    python3 instruments/rodeo-groovebox/firmware/tools/cpu_profile.py --now     # just as it is
    python3 cpu_profile.py --raw /dev/snd/midiC1D0    # no mido: ALSA's raw MIDI device
                                                      # (the Pi; stop the screen first)
    python3 cpu_profile.py --osc2     # bass's and lead's second oscillator, off and
                                      # each shape, at the worst case (4 x chorus, both sends)

It puts back what it changes: the effects, the send effect, the transport. Over
95 % average the firmware drops the track effects (`shed`), so a row with shed
on undercounts them.
"""
import fcntl
import json
import os
import struct
import sys
import time


class Raw:
    """An ALSA raw MIDI device, for where mido isn't installed (the Pi): the same
    send() and iter_pending() as mido's ports, for SysEx only."""

    class Msg:
        type = 'sysex'

        def __init__(self, data):
            self.data = data

    def __init__(self, path):
        self.fd = os.open(path, os.O_RDWR | os.O_NONBLOCK)
        self.buf, self.inside, self.queue = [], False, []
        self.grow()

    def grow(self):
        # ALSA's default 4 KB input buffer overruns on the ~9 KB hello before
        # Python reads it: 64 KB, as the screen sets (screen/src/link.h). The
        # kernel's struct snd_rawmidi_params: stream, buffer_size, avail_min,
        # a flags word, 16 reserved bytes; SNDRV_RAWMIDI_IOCTL_PARAMS is
        # _IOWR('W', 0x10, it). Native layout, so 32- and 64-bit both fit.
        fmt = '@iNNI16s'
        size = struct.calcsize(fmt)
        size += -size % struct.calcsize('@N')  # the struct's own padding
        req = (3 << 30) | (size << 16) | (ord('W') << 8) | 0x10
        params = struct.pack(fmt, 1, 64 * 1024, 1, 0, bytes(16)).ljust(size, b'\0')
        try:
            fcntl.ioctl(self.fd, req, params)
        except OSError as e:
            print(f'(could not grow the MIDI input buffer: {e}; the hello may be cut)', file=sys.stderr)

    def send(self, m):
        os.write(self.fd, bytes([0xF0] + list(m.data) + [0xF7]))

    def iter_pending(self):
        # Everything waiting, read whole: one read a poll lost bytes from the
        # middle of the 8 KB hello. Complete messages queue up, so a reader that
        # stops early loses none of them.
        while True:
            try:
                got = os.read(self.fd, 4096)
            except BlockingIOError:
                break
            if not got:
                break
            for b in got:
                if b >= 0xF8:
                    continue  # clock and the like, even in the middle of SysEx
                if b == 0xF0:
                    self.buf, self.inside = [], True
                elif b == 0xF7 and self.inside:
                    self.inside = False
                    self.queue.append(Raw.Msg(self.buf))
                elif self.inside:
                    self.buf.append(b)
        while self.queue:
            yield self.queue.pop(0)


class _Sysex:
    def __init__(self, data):
        self.data = data


try:
    import mido
except ImportError:
    mido = None

HEADER = [0x7D, 0x52, 0x44, 0x03]
PROFILE, TRANSPORT = 0x28, 0x26
TRACKS = ['drums', 'bass', 'lead', 'chords']


def port_name(names):
    for n in names:
        if 'groovebox' in n.lower() or 'rodeo' in n.lower():
            return n
    sys.exit(f'no Rodeo among the MIDI ports: {names}')


def send(out, cmd, data=()):
    out.send(_Sysex(HEADER + [cmd] + list(data)) if isinstance(out, Raw)
             else mido.Message('sysex', data=HEADER + [cmd] + list(data)))


def one(inp, want, timeout=1.5):
    end = time.time() + timeout
    while time.time() < end:
        for m in inp.iter_pending():
            if m.type == 'sysex' and list(m.data[:4]) == HEADER:
                if m.data[4] == want:
                    return json.loads(bytes(m.data[5:]).decode('ascii'))
                if m.data[4] == 0x7F:
                    sys.exit(f"error from the Rodeo: {bytes(m.data[5:]).decode('ascii')}")
        time.sleep(0.002)
    sys.exit(f'no reply 0x{want:02X} within {timeout} s (firmware without the profile command?)')


def main():
    if '--raw' in sys.argv:
        inp = out = Raw(sys.argv[sys.argv.index('--raw') + 1])
    else:
        inp = mido.open_input(port_name(mido.get_input_names()))
        out = mido.open_output(port_name(mido.get_output_names()))
    send(out, 0x01)
    params = {p['key']: p for p in one(inp, 0x41)['params']}
    send(out, 0x02)
    state = one(inp, 0x42)
    was = dict(state['p'])

    def set_(key, v):
        p = params[key]
        v -= p['min']
        send(out, 0x04, [p['id'] & 0x7F, p['id'] >> 7, v & 0x7F, (v >> 7) & 0x7F])

    def measure(label):
        time.sleep(2.2)  # a second to settle, then the profile's whole second
        send(out, PROFILE)
        p = one(inp, PROFILE + 0x40)
        s = p['s']
        tracks = sum(s[t] for t in TRACKS)
        fx = sum(s[f'{t} fx'] for t in TRACKS)
        print(f"{label:22} {p['avg'] / 10:5.1f} {p['peak'] / 10:5.1f}   {tracks / 10:5.1f} {fx / 10:5.1f} "
              f"{s['send fx'] / 10:5.1f} {s['mix'] / 10:5.1f} {(s['usb in'] + s['out']) / 10:5.1f} "
              f"{s['sequencer'] / 10:5.1f}   {'shed' if p['shed'] else ''}")
        return p

    send(out, TRANSPORT, [1])
    print(f"at {one_mhz(inp, out)} MHz; % of each block's time")
    print(f"{'':22} {'avg':>5} {'peak':>5}   {'synth':>5} {'trkfx':>5} {'send':>5} {'mix':>5} {'usb':>5} {'seq':>5}")
    failed = False
    try:
        if '--now' in sys.argv:
            measure('as it is')
        elif '--osc2' in sys.argv:
            run_osc2(measure, set_, params, was)
        else:
            run_all(measure, set_, params, was)
    except BaseException:
        import traceback
        traceback.print_exc()
        failed = True
    finally:
        for t in TRACKS:
            for k in ('fxtype', 'fxmix', 'osc2', 'osc2level'):
                if f'{t}.{k}' in params:
                    set_(f'{t}.{k}', was[f'{t}.{k}'])
        set_('fx', was['fx'])
        if not state['play']:
            send(out, TRANSPORT, [0])
        sys.stdout.flush()
        sys.stderr.flush()
    os._exit(1 if failed else 0)  # mido hangs on exit otherwise


def run_all(measure, set_, params, was):
    for t in TRACKS:
        set_(f'{t}.fxtype', 0)
    for fx_name, fx in (('reverb', 1), ('chorus', 0), ('both', 2)):
        set_('fx', fx)
        measure(f'send {fx_name}, no track fx')
    set_('fx', was['fx'])
    types = params[f'{TRACKS[0]}.fxtype'].get('names') or ['off', 'delay', 'chorus', 'phaser']
    for k, name in enumerate(types):
        if k == 0:
            continue
        for t in TRACKS:
            set_(f'{t}.fxtype', k)
            set_(f'{t}.fxmix', 500)
        measure(f'4 x {name}')


def run_osc2(measure, set_, params, was):
    """The worst case (a chorus on every track, both sends), with bass's and lead's
    second oscillator off, then on in each of its shapes, at full level. The
    synth column is all four tracks; bass and lead are printed on their own."""
    if 'bass.osc2' not in params:
        sys.exit('this firmware has no second oscillator')
    for t in TRACKS:
        set_(f'{t}.fxtype', 2)
        set_(f'{t}.fxmix', 500)
    set_('fx', 2)
    for t in ('bass', 'lead'):
        set_(f'{t}.osc2level', 1000)
    for k, name in enumerate(params['bass.osc2'].get('names') or ['off', 'saw', 'square', 'pulse', 'triangle', 'sine']):
        for t in ('bass', 'lead'):
            set_(f'{t}.osc2', k)
        p = measure(f'osc 2 {name}')
        print(f"{'':22} bass {p['s']['bass'] / 10:4.1f}  lead {p['s']['lead'] / 10:4.1f}")
    set_('fx', was['fx'])


def one_mhz(inp, out):
    send(out, PROFILE)
    return one(inp, PROFILE + 0x40)['mhz']


if __name__ == '__main__':
    main()
