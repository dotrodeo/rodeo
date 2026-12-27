// With no Rodeo plugged in: a groove the app plays to itself, with parameters
// shaped like the firmware's (firmware/src/params.cpp), so every page and the
// touch controls can be tried on their own. Nothing here reaches a Rodeo.

import type { Param } from '@dotrodeo/rodeo-host';

import { type Groovebox, type Pattern, type Step, TRACKS, emptyStep, initialModel } from './groovebox';

type Def = [string, number, number, number, string?, string[]?];

const SYNTH: Def[] = [
  ['shape', 0, 6, 0, '', ['saw', 'square', 'pulse', 'triangle', 'saw + sub', 'square + sub', 'fm']],
  ['cutoff', 0, 1000, 600, '‰'],
  ['resonance', 0, 1000, 200, '‰'],
  ['env', 0, 1000, 400, '‰'],
  ['attack', 1, 4000, 5, 'ms'],
  ['decay', 1, 4000, 300, 'ms'],
  ['sustain', 0, 1000, 600, '‰'],
  ['release', 5, 4000, 200, 'ms'],
  ['drive', 0, 1000, 100, '‰'],
  ['detune', 0, 50, 8, 'cents'],
  ['glide', 0, 1000, 0, 'ms'],
  ['octave', -2, 2, 0],
  ['level', 0, 1000, 700, '‰'],
  ['pan', -100, 100, 0],
  ['send', 0, 1000, 200, '‰'],
  ['lfodest', 0, 4, 1, '', ['off', 'cutoff', 'pitch', 'level', 'pan']],
  ['lfoshape', 0, 4, 0, '', ['sine', 'triangle', 'saw', 'square', 'random']],
  ['lforate', 0, 1000, 500],
  ['lfodepth', 0, 1000, 300, '‰'],
  ['fxtype', 0, 3, 1, '', ['off', 'delay', 'chorus', 'phaser']],
  ['fxmix', 0, 1000, 300, '‰'],
  ['fxa', 0, 1000, 400],
  ['fxb', 0, 1000, 400, '‰'],
  ['arpmode', 0, 6, 0, '', ['off', 'up', 'down', 'up-down', 'down-up', 'random', 'order']],
  ['arprate', 0, 6, 2, '', ['1/32', '1/16T', '1/16', '1/8T', '1/8', '1/4T', '1/4']],
  ['arpoctaves', 1, 4, 1],
  ['arpgate', 5, 101, 50, '%'],
];
const FENV: Def[] = [
  ['fattack', 1, 4000, 5, 'ms'],
  ['fdecay', 1, 4000, 250, 'ms'],
  ['fsustain', 0, 1000, 0, '\u2030'],
  ['frelease', 5, 4000, 200, 'ms'],
];
const OSC2: Def[] = [
  ['osc2', 0, 5, 0, '', ['off', 'saw', 'square', 'pulse', 'triangle', 'sine']],
  ['osc2pitch', -24, 24, 0, 'st'],
  ['osc2fine', -50, 50, 0, 'cents'],
  ['osc2level', 0, 1000, 500, '\u2030'],
];
const DRUMS: Def[] = [
  ['kit', 0, 3, 0],
  ['cutoff', 0, 1000, 1000, '‰'],
  ['resonance', 0, 1000, 0, '‰'],
  ['decay', 10, 4000, 4000, 'ms'],
  ['drive', 0, 1000, 0, '‰'],
  ['tune', -12, 12, 0, 'st'],
  ['level', 0, 1000, 800, '‰'],
  ['pan', -100, 100, 0],
  ['send', 0, 1000, 100, '‰'],
  ...SYNTH.filter(([k]) => k.startsWith('lfo') || k.startsWith('fx')),
];
const GLOBAL: Def[] = [
  ['tempo', 40, 240, 120, 'BPM'],
  ['swing', 0, 75, 0, '%'],
  ['fx', 0, 2, 2, '', ['chorus', 'reverb', 'both']],
  ['fxtime', 0, 1000, 500, '‰'],
  ['master', 0, 1000, 800, '‰'],
  ['track', 0, 3, 0, '', ['drums', 'bass', 'lead', 'chords']],
  ['page', 0, 6, 0],
  ['sync', 0, 1, 0, '', ['internal', 'midi']],
  ['trsout', 0, 2, 0, '', ['off', 'clock', 'all']],
  ['view', 0, 1, 0, '', ['steps', 'roll']],
  ['meter', 0, 5, 0, '', ['4/4', '3/4', '2/4', '6/8', '5/8', '7/8']],
  ['bars', 1, 4, 4],
  ['main', 0, 2, 0, '', ['off', 'on', 'mixer']],
  ['strip', 0, 8, 0],
  ['hdmi', 0, 1, 1, '', ['off', 'on']],
];

export function demoParams(): { params: Record<string, Param>; values: Record<string, number> } {
  const params: Record<string, Param> = {};
  const values: Record<string, number> = {};
  let id = 0;
  const add = (key: string, [, min, max, def, unit, names]: Def) => {
    params[key] = { id: id++, key, min, max, def, unit, names };
    values[key] = def;
  };
  for (const d of GLOBAL) add(d[0], d);
  TRACKS.forEach((t, i) => {
    for (const d of [...(i === 0 ? DRUMS : SYNTH), ...FENV, ...(i === 1 || i === 2 ? OSC2 : [])]) add(`${t.key}.${d[0]}`, d);
    if (i === 3) add('chords.chord', ['chord', 0, 8, 0, '', ['major', 'minor', 'sus2', 'sus4', 'maj7', 'min7', '7', 'power', 'octave']]);
  });
  for (let i = 1; i <= 4; i++) {
    add(`in${i}.level`, ['level', 0, 1000, 0, '\u2030']);
    add(`in${i}.pan`, ['pan', -100, 100, i % 2 ? -100 : 100]);
    add(`in${i}.send`, ['send', 0, 1000, 0, '\u2030']);
    add(`in${i}.mute`, ['mute', 0, 1, 0, '', ['off', 'on']]);
  }
  values['in1.level'] = values['in2.level'] = 700; // something plugged into the first pair
  values['bass.cutoff'] = 380;
  values['lead.fxtype'] = 2;
  values['bass.osc2'] = 2;
  values['bass.osc2pitch'] = -12;
  values['chords.attack'] = 120;
  values['chords.release'] = 900;
  return { params, values };
}

function pattern(t: number, notes: (number | number[])[], len = 16): Pattern {
  const s: Step[] = [];
  for (let i = 0; i < 64; i++) {
    const st = emptyStep();
    const x = notes[i % notes.length] ?? 0;
    if (i < len && x) {
      if (Array.isArray(x)) {
        st.note = x[0];
        st.more = [x[1] ?? 0, x[2] ?? 0];
        st.gate = 24;
      } else st.note = x;
    }
    s.push(st);
  }
  return { t, n: 0, rev: 0, len, s };
}

export function demoPatterns(): Pattern[] {
  // drums: kick 1, snare 2, closed hat 3 (bits of lanes)
  const K = 1, S = 2, H = 4, O = 8;
  return [
    pattern(0, [K | H, H, H, H, S | H, H, K | H, O, K | H, H, H, K, S | H, H, H, O]),
    pattern(1, [36, 0, 0, 36, 0, 0, 39, 0, 36, 0, 0, 43, 0, 41, 0, 0]),
    pattern(2, [0, 0, 67, 0, 70, 0, 0, 72, 0, 0, 75, 0, 72, 0, 70, 0]),
    pattern(3, [[60, 63, 67], 0, 0, 0, 0, 0, 0, 0, [58, 62, 65], 0, 0, 0, 0, 0, 0, 0]),
  ];
}

/** Plays the demo until the function it returns is called. */
export function runDemo(gb: Groovebox): () => void {
  const { params, values } = demoParams();
  const patterns = demoPatterns();
  let step = 0;
  let playing = true;
  gb.patch({ ...initialModel(), status: 'demo', params, values, patterns, kits: ['808', 'TAPE', 'METAL', 'DUST'], kit: '808', playing: true, step: 0, out: gb.model.out });
  gb.demo = {
    play(on) {
      playing = on;
      step = 0;
      gb.patch({ playing: on, step: on ? 0 : -1 });
    },
    meters() {
      const m = gb.model, now = Date.now(), s = now / 1000;
      const tracks = [0, 0, 0, 0];
      for (const h of m.hits) tracks[h.t] = Math.max(tracks[h.t], 0.6 * (h.vel / 127) * Math.exp(-(now - h.at) / 260));
      const tone = (k: number) => 0.35 + 0.25 * Math.sin(s * (3 + k)) * Math.sin(s * 1.3);
      const mix = Math.min(0.9, Math.max(...tracks) + 0.1);
      gb.setMeters([tone(0), tone(1), 0, 0, ...tracks, mix, mix * 0.9]);
    },
  };
  let timer: ReturnType<typeof setTimeout>;
  const tick = () => {
    const m = gb.model;
    if (playing) {
      step++;
      const hits = [...m.hits.slice(-15)];
      m.patterns.forEach((p, t) => {
        if (!p || m.mute & (1 << t)) return;
        const st = p.s[step % p.len];
        if (st.note) hits.push({ t, note: t === 0 ? 36 : st.note, vel: st.vel, at: Date.now() });
      });
      gb.patch({ step, hits });
    }
    timer = setTimeout(tick, 15000 / (m.values.tempo || 120));
  };
  timer = setTimeout(tick, 125);
  return () => {
    clearTimeout(timer);
    gb.demo = null;
    gb.patch({ ...initialModel(), out: gb.model.out });
  };
}
