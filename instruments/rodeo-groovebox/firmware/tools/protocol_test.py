#!/usr/bin/env python3
"""Checks rodeo-groovebox over MIDI against a Rodeo plugged into this computer:
the SDK's host protocol (version 3), the groovebox's own commands (src/remote.h),
and the notes and clock its sequencer sends. What the Pi's screen will use.

    pip3 install mido python-rtmidi
    python3 instruments/rodeo-groovebox/firmware/tools/protocol_test.py          # the checks
    python3 instruments/rodeo-groovebox/firmware/tools/protocol_test.py --watch  # print what it plays

The checks put back what they change: a step, a parameter, the transport.
"""
import json
import sys
import time

import mido

HEADER = [0x7D, 0x52, 0x44, 0x03]  # mido leaves out F0 and F7
PATTERN, SET_STEP, OP, KITS, SAVE, LOAD, TRANSPORT = 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26
SELECT, MUTE, METERS = 0x29, 0x2A, 0x2B
TRACKS = ['drums', 'bass', 'lead', 'chords']


def port_name(names):
    for n in names:
        if 'groovebox' in n.lower():
            return n
    for n in names:
        if 'rodeo' in n.lower():
            return n
    sys.exit(f'no Rodeo among the MIDI ports: {names}')


def send(out, cmd, data=()):
    out.send(mido.Message('sysex', data=HEADER + [cmd] + list(data)))


def take(inp, want=None, timeout=1.0):
    """Every message until timeout, or the first reply `want`: (ours, other)."""
    ours, other, end = [], [], time.time() + timeout
    while time.time() < end:
        for m in inp.iter_pending():
            if m.type == 'sysex' and list(m.data[:4]) == HEADER:
                cmd = m.data[4]
                ours.append((cmd, json.loads(bytes(m.data[5:]).decode('ascii'))))
                if cmd == want:
                    return ours, other
            else:
                other.append((time.time(), m))
        time.sleep(0.002)
    return ours, other


def one(inp, want, timeout=1.0):
    for cmd, body in take(inp, want, timeout)[0]:
        if cmd == want:
            return body
        if cmd == 0x7F:
            sys.exit(f"error from the Rodeo: {body}")
    sys.exit(f'no reply 0x{want:02X} within {timeout} s')


def flush(inp):
    for _ in inp.iter_pending():
        pass


def u14(v):
    return [v & 0x7F, (v >> 7) & 0x7F]


def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        check.failed = True


check.failed = False


def watch(inp, out):
    print('playing what the Rodeo sends (ctrl-C to stop)')
    last = 0
    while True:
        if time.time() - last > 2:
            send(out, 0x03, [1])
            last = time.time()
        ours, other = take(inp, timeout=0.1)
        for _, m in other:
            if m.type in ('note_on', 'note_off'):
                print(f"{TRACKS[m.channel] if m.channel < 4 else m.channel:7} {m.type:8} {m.note:3} {m.velocity}")
            elif m.type in ('start', 'stop'):
                print(m.type)
        for cmd, body in ours:
            if cmd == 0x43:
                print('  said:', body['said'])


def retry_on_coremidi():
    """On macOS, CoreMIDI can refuse a new client for a few seconds after the last
    run ended (error -304), and RtMidi aborts the process for it, so nothing in
    here can catch it. Run the checks in a child, and again if that's how it died."""
    import os
    import subprocess
    if os.environ.get('RODEO_PROTOCOL_TEST_CHILD'):
        return
    env = dict(os.environ, RODEO_PROTOCOL_TEST_CHILD='1')
    for attempt in range(4):
        r = subprocess.run([sys.executable] + sys.argv, env=env, stderr=subprocess.PIPE, text=True)
        if '(-304)' not in r.stderr or attempt == 3:
            sys.stderr.write(r.stderr)
            sys.stdout.flush()
            os._exit(r.returncode if r.returncode >= 0 else 1)
        print('CoreMIDI not ready yet (-304); trying again')
        time.sleep(2)


def main():
    retry_on_coremidi()
    inp = mido.open_input(port_name(mido.get_input_names()))
    out = mido.open_output(port_name(mido.get_output_names()))
    flush(inp)

    send(out, 0x01)
    hello = one(inp, 0x41)
    params = {p['key']: p for p in hello['params']}
    print(f"hello: {hello['fw']} protocol {hello['proto']} build {hello['build']}, "
          f"{len(params)} parameters, {hello['tracks']} tracks of {hello['steps']} steps")
    check(hello['fw'] == 'rodeo-groovebox' and hello['proto'] == 3, 'hello: rodeo-groovebox, protocol 3')
    check(hello['steps'] == 64, 'hello: patterns of up to 64 steps (four bars)')
    check(all(f'{t}.level' in params for t in TRACKS) and 'tempo' in params, 'hello: every track and the tempo')

    if '--watch' in sys.argv:
        watch(inp, out)

    send(out, 0x02)
    state = one(inp, 0x42)
    print(f"state: {'playing' if state['play'] else 'stopped'}, patterns {state['pat']}, "
          f"kit {state['kit']!r}, panel {state['panel']}, rev {state['rev']}")
    check(set(state['p']) == set(params), 'state: every parameter')
    for k in ('play', 'rec', 'cur', 'pat', 'next', 'mute', 'rev', 'kit'):
        check(k in state, f'state: has {k}')

    send(out, KITS)
    kits = one(inp, KITS + 0x40)
    print(f"kits: {kits['kits']}")
    check(kits['lanes'] == 8 and kits['first'] == 36, 'kits: eight lanes from note 36')

    # The mixer: the four audio inputs' controls, and every strip's meter
    check(all(f'in{i}.{c}' in params for i in range(1, 5) for c in ('level', 'pan', 'send', 'mute')),
          'hello: four audio inputs')
    send(out, METERS)
    one(inp, METERS + 0x40)
    time.sleep(0.2)
    send(out, METERS)
    m = one(inp, METERS + 0x40)
    print(f"meters: inputs {m['in']}, tracks {m['tr']}, out {m['out']} (thousandths of full scale)")
    check(len(m['in']) == 4 and len(m['tr']) == 4 and len(m['out']) == 2, 'meters: four inputs, four tracks, the mix')

    # Every track's playing pattern
    for t in range(4):
        send(out, PATTERN, [t, state['pat'][t]])
        p = one(inp, PATTERN + 0x40)
        on = sum(1 for s in p['s'] if s[0])
        # every step the pattern could hold (four bars), whatever its length now
        check(p['t'] == t and len(p['s']) == hello['steps'] and 1 <= p['len'] <= hello['steps'],
              f"pattern: {TRACKS[t]} {p['n'] + 1}, {p['len']} of {len(p['s'])} steps, {on} on")

    # Set a step on the lead's last pattern, see the revision move, then put it back
    send(out, PATTERN, [2, 7])
    before = one(inp, PATTERN + 0x40)
    send(out, SET_STEP, [2, 7, 3, 67, 0, 99, 5, 1])
    after = one(inp, SET_STEP + 0x40)
    check(after['s'][3] == [67, 99, 5, 1] and after['rev'] > before['rev'], 'set step: written, revision up')
    old = before['s'][3] + [0, 0, 0, 0]
    send(out, SET_STEP, [2, 7, 3, old[0] & 0x7F, old[0] >> 7, old[1] or 100, old[2] or 4, old[3]])
    one(inp, SET_STEP + 0x40)
    send(out, SET_STEP, [0, 7, 0, 0x7F, 1, 100, 4, 0])  # a drum step with all eight lanes
    drum = one(inp, SET_STEP + 0x40)
    check(drum['s'][0][0] == 255, 'set step: the drum lanes take 8 bits')
    send(out, OP, [0, 7, 0, 0])
    one(inp, OP + 0x40)

    # A parameter, set and put back
    key = 'bass.cutoff'
    pid, was = params[key]['id'], state['p'][key]
    send(out, 0x04, u14(pid) + u14(123 - params[key]['min']))
    time.sleep(0.05)
    send(out, 0x02)
    check(one(inp, 0x42)['p'][key] == 123, 'set: bass cutoff')
    send(out, 0x04, u14(pid) + u14(was - params[key]['min']))

    # Select a pattern and mute a track (stopped, the pattern changes at once), then put both back
    if not state['play']:
        was_pat, was_mute = state['pat'][1], state['mute']
        send(out, SELECT, [1, (was_pat + 1) % 8])
        send(out, MUTE, [1, 0 if was_mute & 2 else 1])
        time.sleep(0.05)
        send(out, 0x02)
        now = one(inp, 0x42)
        check(now['pat'][1] == (was_pat + 1) % 8, 'select: the bass pattern')
        check((now['mute'] & 2) != (was_mute & 2), 'mute: the bass')
        send(out, SELECT, [1, was_pat])
        send(out, MUTE, [1, 1 if was_mute & 2 else 0])

    # Play for two seconds: notes on channels 1-4, and clock at the tempo
    tempo = state['p']['tempo']
    flush(inp)
    send(out, TRANSPORT, [1])
    ours, other = take(inp, timeout=2.0)
    send(out, TRANSPORT, [0] if not state['play'] else [1])
    clocks = [t for t, m in other if m.type == 'clock']
    notes = [m for _, m in other if m.type == 'note_on' and m.velocity > 0]
    starts = [m for _, m in other if m.type == 'start']
    per_s = (len(clocks) - 1) / (clocks[-1] - clocks[0]) if len(clocks) > 2 else 0
    print(f"played 2 s: {len(notes)} notes on channels {sorted({m.channel + 1 for m in notes})}, "
          f"{len(clocks)} clocks ({per_s:.1f}/s, {tempo * 24 / 60:.1f} expected)")
    check(len(starts) == 1, 'play: Start sent')
    check(len(notes) > 0 and all(m.channel < 4 for m in notes), 'play: notes on channels 1-4')
    check(abs(per_s - tempo * 24 / 60) < 0.05 * tempo * 24 / 60, 'play: clock at 24 a beat')

    send(out, 0x08)
    chain = one(inp, 0x48)
    print(f"chain: {chain['state']}, {chain['sats']} satellites, kinds {[s['kind'] for s in chain['s']]}")

    print('FAILED' if check.failed else 'all passed')
    sys.stdout.flush()
    import os
    os._exit(1 if check.failed else 0)  # mido can hang on exit


if __name__ == '__main__':
    main()
