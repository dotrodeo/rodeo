// rodeo-groovebox's side of the conversation, for the app: what the Pi screen's
// link (../../screen/src/link.h) reads from the Rodeo, plus the edits a touch
// screen makes. Plain TypeScript with no React Native in it, so `npm test` runs
// it in Node.
//
// From the Rodeo (firmware/src/remote.h):
//   - the host protocol, through @dotrodeo/rodeo-host's client: the parameters,
//     the state stream (tempo, track, page, patterns, mutes, cursor, revisions);
//   - the pattern command (20) whenever a track's revision moves;
//   - MIDI clock, Start and Stop: the playhead; a note per step, channel = track.
// To it: parameter sets, set step (21), pattern ops (22), transport (26),
// select (29), mute (2A) and the meters (2B).

import { RodeoClient, type Snapshot, type Status, VERSION } from '@dotrodeo/rodeo-host';

export const Cmd = {
  pattern: 0x20,
  setStep: 0x21,
  op: 0x22,
  kits: 0x23,
  save: 0x24,
  load: 0x25,
  transport: 0x26,
  scope: 0x27,
  select: 0x29,
  mute: 0x2a,
  meters: 0x2b,
} as const;

export const TRACKS = [
  { name: 'DRUMS', key: 'drums', color: '#ffb3a1' },
  { name: 'BASS', key: 'bass', color: '#9ee6c8' },
  { name: 'LEAD', key: 'lead', color: '#d2b8ff' },
  { name: 'CHORDS', key: 'chords', color: '#9fd0ff' },
] as const;

export const INPUT_COLOR = '#ffb8de'; // the audio inputs, as the Pi screen has them
export const MASTER_COLOR = '#e9e6f2';

/** The mixer's strips, in the firmware's order (params.h's kStrips): the audio
 *  inputs, the tracks, the master. Each control is a parameter's key. */
export type Strip = {
  kind: 'input' | 'track' | 'master';
  name: string;
  key: string;
  color: string;
  level: string;
  pan?: string;
  send?: string;
};
export const STRIPS: Strip[] = [
  ...[1, 2, 3, 4].map((n) => ({ kind: 'input' as const, name: `IN ${n}`, key: `in${n}`, color: INPUT_COLOR })),
  ...TRACKS.map((t) => ({ kind: 'track' as const, name: t.name, key: t.key, color: t.color as string })),
].map((s): Strip => ({ ...s, level: `${s.key}.level`, pan: `${s.key}.pan`, send: `${s.key}.send` }));
STRIPS.push({ kind: 'master', name: 'MASTER', key: 'master', color: MASTER_COLOR, level: 'master' });

export function stripMuted(m: Model, s: Strip): boolean {
  if (s.kind === 'input') return !!m.values[`${s.key}.mute`];
  return s.kind === 'track' && !!(m.mute & (1 << TRACKS.findIndex((t) => t.key === s.key)));
}

/** A peak (1 full scale) as a meter's height, 0..1: 48 dB of it. */
export const meterNorm = (peak: number) => (peak < 0.004 ? 0 : Math.max(0, Math.min(1, 1 + (20 * Math.log10(peak)) / 48)));

export const STEPS = 64; // a pattern's most
/** firmware/src/seq.cpp: each time signature's bar and beat, in steps */
export const METER_BAR = [16, 12, 8, 12, 10, 14];
export const METER_BEAT = [4, 4, 4, 6, 2, 2];
export const meterBar = (meter: number) => METER_BAR[meter] ?? 16;
export const meterBeat = (meter: number) => METER_BEAT[meter] ?? 4;
export const LANES = 8;
export const PATTERNS = 8;
export const KIT_FIRST_NOTE = 36;
export const GATE_DEFAULT = 4; // eighths of a step
export const Flag = { accent: 1, tie: 2 } as const;

// ------------------------------------------------------------------ patterns

export type Step = {
  note: number; // 0 empty; the drum track's is a bitmask of its lanes
  vel: number;
  gate: number; // eighths of a step
  flags: number;
  more: [number, number]; // the chord track's other notes, 0 for none
  vels: number[]; // per lane (drums) or per note (chords), 0 to follow vel
  gates: number[];
};

export type Pattern = { t: number; n: number; rev: number; len: number; s: Step[] };

export const emptyStep = (): Step => ({
  note: 0,
  vel: 100,
  gate: GATE_DEFAULT,
  flags: 0,
  more: [0, 0],
  vels: Array(LANES).fill(0),
  gates: Array(LANES).fill(0),
});

/** A pattern reply (60, 61, 62): each step [0], [note, vel, gate, flags], or
 *  longer by track (remote.h). */
export function parsePattern(j: { t: number; n: number; rev?: number; len?: number; s: number[][] }): Pattern {
  const s: Step[] = [];
  for (let i = 0; i < STEPS; i++) {
    const a = j.s[i] ?? [0];
    const st = emptyStep();
    st.note = a[0] ?? 0;
    if (st.note) {
      st.vel = a[1] ?? 100;
      st.gate = a[2] ?? GATE_DEFAULT;
      st.flags = a[3] ?? 0;
      if (j.t === 0) {
        for (let k = 0; k < LANES; k++) {
          st.vels[k] = a[4 + k] ?? 0;
          st.gates[k] = a[12 + k] ?? 0;
        }
      } else if (a.length > 4) {
        st.more = [a[4] ?? 0, a[5] ?? 0];
        for (let k = 0; k < 3; k++) {
          st.vels[k] = a[6 + k] ?? 0;
          st.gates[k] = a[9 + k] ?? 0;
        }
      }
    }
    s.push(st);
  }
  return { t: j.t, n: j.n, rev: j.rev ?? 0, len: Math.max(1, Math.min(STEPS, j.len ?? 16)), s };
}

const lo7 = (v: number) => v & 0x7f;
const hi7 = (v: number) => (v >> 7) & 0x7f;

/** Set step's payload (21): track, pattern, step, note (two 7-bit bytes), velocity,
 *  gate's low 7 bits, flags; on the chord track its other two notes and three
 *  velocities, on the drum track the eight lanes' velocities; then the gate's high
 *  7 bits, and on those two tracks each note's own gate, low first. */
export function setStepPayload(t: number, n: number, i: number, s: Step): number[] {
  const out = [t, n, i, lo7(s.note), hi7(s.note), s.vel & 0x7f, lo7(s.gate), s.flags & 0x7f];
  let notes = 0;
  if (t === 3) {
    out.push(s.more[0] & 0x7f, s.more[1] & 0x7f, ...s.vels.slice(0, 3).map((v) => v & 0x7f));
    notes = 3;
  } else if (t === 0) {
    out.push(...s.vels.slice(0, LANES).map((v) => v & 0x7f));
    notes = LANES;
  }
  out.push(hi7(s.gate));
  for (let k = 0; k < notes; k++) out.push(lo7(s.gates[k] ?? 0), hi7(s.gates[k] ?? 0));
  return out;
}

/** The notes a step plays, for drawing: lanes (0..7) on the drum track, MIDI
 *  notes on the others. */
export function stepNotes(t: number, s: Step): number[] {
  if (!s.note) return [];
  if (t === 0) {
    const lanes: number[] = [];
    for (let k = 0; k < LANES; k++) if (s.note & (1 << k)) lanes.push(k);
    return lanes;
  }
  return [s.note, ...s.more.filter((m) => m > 0)];
}

/** A drum lane on or off at a step. */
export function toggleLane(s: Step, lane: number): Step {
  return { ...s, note: s.note ^ (1 << lane) };
}

/** A note in or out of a step at `pitch`: the bass and lead hold one, the
 *  chords up to three (a fourth replaces the last). `poly`: a bass or lead
 *  whose arpeggiator is on holds three too, as the firmware's Toggle() does. */
export function toggleNote(t: number, s: Step, pitch: number, poly = t === 3): Step {
  const notes = stepNotes(t, s);
  const at = notes.indexOf(pitch);
  if (!poly) {
    return at >= 0 ? { ...s, note: 0, more: [0, 0] } : { ...s, note: pitch, more: [0, 0] };
  }
  let next: number[];
  if (at >= 0) next = notes.filter((x) => x !== pitch);
  else if (notes.length < 3) next = [...notes, pitch];
  else if (t !== 3) return s; // a full arpeggio step takes no fourth (the firmware's Toggle())
  else next = [...notes.slice(0, 2), pitch];
  next.sort((a, b) => a - b);
  return { ...s, note: next[0] ?? 0, more: [next[1] ?? 0, next[2] ?? 0] };
}

/** A note's own velocity and gate in a step (seq.h's vels and gates, 0 to
 *  follow the step's): `n` a lane on the drum track, a MIDI note on the others. */
export function noteVel(t: number, s: Step, n: number): number {
  if (t === 0) return s.vels[n] || s.vel;
  const slot = [s.note, ...s.more].indexOf(n);
  return slot >= 0 ? s.vels[slot] || s.vel : s.vel;
}
export function noteGate(t: number, s: Step, n: number): number {
  if (t === 0) return s.gates[n] || s.gate;
  const slot = [s.note, ...s.more].indexOf(n);
  return slot >= 0 ? s.gates[slot] || s.gate : s.gate;
}

/** A gate as the Pi screen writes it (main.cpp's GateText): "3/8", "1.5 ST",
 *  "3 BEATS", "2 BARS". */
export function gateText(g: number): string {
  if (g < 8) return `${g}/8`;
  if (g % 128 === 0) return `${g / 128} BAR${g === 128 ? '' : 'S'}`;
  if (g % 32 === 0) return `${g / 32} BEAT${g === 32 ? '' : 'S'}`;
  if (g % 4 === 0) return g % 8 ? `${Math.floor(g / 8)}.5 ST` : `${g / 8} ST`;
  return `${Math.floor(g / 8)}+${g % 8}/8`;
}

/** Whether a track's step holds several notes: the chords always, the bass and
 *  lead while their arpeggiator is on (seq.h's Poly()). */
export function poly(t: number, values: Record<string, number>): boolean {
  return t === 3 || ((t === 1 || t === 2) && (values[`${TRACKS[t].key}.arpmode`] ?? 0) > 0);
}

/** The piano roll's rows, lowest and highest note, as the Pi screen picks them
 *  (main.cpp's DrawRoll()): the notes in the steps showing and the panel's
 *  cursor row, two spare either side, at least an octave and at most 31 rows.
 *  The drum track's are its eight lanes. */
export function rollRange(t: number, p: Pattern, w0: number, view: number, pitch: number | null): [number, number] {
  if (t === 0) return [0, LANES - 1];
  let lo = 127, hi = 0;
  for (let i = w0; i < Math.min(p.len, w0 + view); i++)
    for (const n of stepNotes(t, p.s[i])) (lo = Math.min(lo, n)), (hi = Math.max(hi, n));
  if (lo > hi) lo = hi = t === 1 ? 36 : 60;
  if (pitch !== null) (lo = Math.min(lo, pitch)), (hi = Math.max(hi, pitch));
  lo -= 2;
  hi += 2;
  while (hi - lo < 12) {
    lo--;
    if (hi - lo < 12) hi++;
  }
  if (hi - lo > 30) {
    const mid = pitch ?? Math.floor((hi + lo) / 2);
    (lo = mid - 15), (hi = mid + 15);
  }
  return [Math.max(0, lo), Math.min(127, hi)];
}

// ------------------------------------------------------------------ pages
// The selected track's page, as link.h's Page() lays it out: a title and four
// parameters, the Rodeo's four encoders.

const DRUM_PAGES = [
  ['KIT', 'kit', 'tune', 'decay', 'level'],
  ['FILTER', 'cutoff', 'resonance', 'env', 'drive'],
  ['FILTER ENV', 'fattack', 'fdecay', 'fsustain', 'frelease'],
  ['LFO', 'lfodest', 'lfoshape', 'lforate', 'lfodepth'],
  ['FX', 'fxtype', 'fxa', 'fxb', 'fxmix'],
  ['MIX', 'level', 'pan', 'send', 'fxtime'],
];
const SYNTH_PAGES = [
  ['ENVELOPE', 'attack', 'decay', 'sustain', 'release'],
  ['FILTER', 'cutoff', 'resonance', 'env', 'drive'],
  ['FILTER ENV', 'fattack', 'fdecay', 'fsustain', 'frelease'],
  ['OSC', 'shape', 'detune', 'octave', 'glide'],
  ['OSC 2', 'osc2', 'osc2pitch', 'osc2fine', 'osc2level'], // bass and lead only
  ['ARP', 'arpmode', 'arprate', 'arpoctaves', 'arpgate'],
  ['LFO', 'lfodest', 'lfoshape', 'lforate', 'lfodepth'],
  ['FX', 'fxtype', 'fxa', 'fxb', 'fxmix'],
  ['MIX', 'level', 'pan', 'send', 'fxtime'],
];
const MAIN_PAGES = [
  ['PLAY', 'tempo', 'swing', 'meter', 'bars'],
  ['SETUP', 'master', 'fx', 'sync', 'trsout'],
  ['OUTPUT', 'phoneout'], // the phone's own output, not the Pi's HDMI; a page's empty places are left out
];

export type PageItem = { key: string; label: string };
export type Page = { title: string; items: PageItem[] };

/** Every page of a track (or of Main, track -1). */
export function pagesOf(track: number): Page[] {
  if (track < 0) {
    return MAIN_PAGES.map(([title, ...keys]) => ({
      title,
      items: keys.map((k) => ({ key: k, label: k === 'fx' ? 'SEND FX' : k === 'phoneout' ? 'PHONE' : label(k) })),
    }));
  }
  const rows = track === 0 ? DRUM_PAGES : track === 3 ? SYNTH_PAGES.filter((r) => r[0] !== 'OSC 2') : SYNTH_PAGES;
  const name = TRACKS[track].key;
  return rows.map(([title, ...names]) => ({
    title,
    items: names.map((n, k) => {
      if (track === 3 && title === 'OSC' && k === 3) n = 'chord'; // the chords' OSC page: the shape, no glide
      return { key: n === 'fxtime' ? n : `${name}.${n}`, label: label(n) }; // fxtime is shared
    }),
  }));
}

export function label(n: string): string {
  const special: Record<string, string> = { resonance: 'RES', fxtype: 'TYPE', fxmix: 'MIX', fxtime: 'SIZE', osc2: 'SHAPE', trsout: 'MIDI OUT' };
  if (special[n]) return special[n];
  if (/^f(attack|decay|sustain|release)$/.test(n)) return n.slice(1).toUpperCase(); // the filter's envelope
  if (n.startsWith('osc2')) return n.slice(4).toUpperCase(); // osc2pitch: PITCH
  return (n.startsWith('lfo') || n.startsWith('arp') ? n.slice(3) : n).toUpperCase();
}

/** The FX page's two middle labels depend on the effect: a delay's or the others'. */
export function itemLabel(item: PageItem, values: Record<string, number>): string {
  const m = /^(\w+)\.fx([ab])$/.exec(item.key);
  if (!m) return item.label;
  const delay = values[`${m[1]}.fxtype`] === 1;
  return m[2] === 'a' ? (delay ? 'TIME' : 'RATE') : delay ? 'FEEDBK' : 'DEPTH';
}

type ParamInfo = { min: number; max: number; unit?: string; names?: string[] };

const EXP = /\.(attack|decay|release|glide|fattack|fdecay|frelease)$/;

/** A value as 0..1 along its control: the envelope's times on a log scale. */
export function norm(key: string, p: ParamInfo | undefined, v: number): number {
  if (!p) return 0;
  const c = (x: number) => Math.max(0, Math.min(1, x));
  if (EXP.test(key)) {
    const lo = Math.max(1, p.min), hi = Math.max(p.min + 1, p.max);
    return c(Math.log(Math.max(lo, v) / lo) / Math.log(hi / lo));
  }
  return p.max > p.min ? c((v - p.min) / (p.max - p.min)) : 0;
}

/** The inverse: a position along the control back to a value. */
export function denorm(key: string, p: ParamInfo, x: number): number {
  x = Math.max(0, Math.min(1, x));
  if (EXP.test(key)) {
    const lo = Math.max(1, p.min), hi = Math.max(p.min + 1, p.max);
    return Math.round(Math.max(p.min, Math.min(p.max, lo * Math.pow(hi / lo, x))));
  }
  return Math.round(p.min + x * (p.max - p.min));
}

const DIVISIONS = ['1/32', '1/16T', '1/16', '1/8T', '1/8', '1/4', '1/2', '1 BAR', '2 BARS', '4 BARS', '8 BARS'];
const BEATS = [0.125, 1 / 6, 0.25, 1 / 3, 0.5, 1, 2, 4, 8, 16, 32];

/** firmware/src/lfo.cpp: a cycle's length in beats at rate position r */
export function lfoBeats(r: number): number {
  r = Math.max(0, Math.min(1000, r));
  const i = Math.floor(r / 100);
  return i >= 10 ? BEATS[10] : BEATS[i] * Math.pow(BEATS[i + 1] / BEATS[i], (r % 100) / 100);
}

/** A value as the screen shows it (link.h's Show()). */
export function show(key: string, p: ParamInfo | undefined, v: number, values: Record<string, number>, kits: string[], kit: string): string {
  if (!p) return '';
  const bpm = values.tempo || 120;
  if (key.endsWith('.pan')) return v === 0 ? 'C' : v < 0 ? `L${-v}` : `R${v}`;
  if (key.endsWith('.arpgate')) return v > 100 ? 'LEGATO' : `${v}%`;
  if (key.endsWith('.osc2pitch')) return `${v > 0 ? '+' : ''}${v} ST`;
  if (key.endsWith('.osc2fine')) return `${v > 0 ? '+' : ''}${v}`;
  if (key.endsWith('.fxa')) {
    if (values[key.slice(0, -4) + '.fxtype'] === 1) {
      if (v % 100 === 0 && v >= 0 && v <= 1000) return DIVISIONS[v / 100];
      return `${Math.round((lfoBeats(v) * 60000) / bpm)}MS`;
    }
    return `${(0.05 * Math.pow(100, Math.max(0, Math.min(1000, v)) / 1000)).toFixed(2)}HZ`;
  }
  if (key.endsWith('.lforate')) {
    if (v % 100 === 0 && v >= 0 && v <= 1000) return DIVISIONS[v / 100];
    return `${(bpm / 60 / lfoBeats(v)).toFixed(2)}HZ`;
  }
  let s: string;
  if (key === 'drums.kit') s = kits[v] ?? kit;
  else if (p.names?.length) s = p.names[v - p.min] ?? '';
  else if (p.unit === '‰') return String(Math.round(v / 10));
  else return String(v);
  return s.toUpperCase().slice(0, 6);
}

// ------------------------------------------------------------------ the model

export type Model = {
  status: Status | 'demo';
  device: string | null;
  values: Record<string, number>;
  params: Snapshot['params'];
  kits: string[];
  kit: string;
  track: number; // the selected track
  main: boolean; // the Main page instead of a track's
  mixer: boolean; // or the mixer
  meters: number[]; // each strip's peak just now (the inputs, the tracks), then the mix's left and right; 1 full scale
  page: number;
  view: number; // 0 steps, 1 roll
  playing: boolean;
  rec: boolean;
  step: number; // steps since Start, -1 stopped
  pat: number[];
  next: number[];
  from: number[];
  mute: number; // a bit per track
  cursor: number;
  lane: number;
  pitch: number;
  patterns: (Pattern | null)[]; // each track's playing pattern
  hits: { t: number; note: number; vel: number; at: number }[]; // the last few notes played
  said: string | null;
  /** The Rodeo's sound out of the phone (the app's OUTPUT page): what was asked
   *  for, and what's playing ('off', 'speaker', 'headphones', or why not:
   *  'no-audio', 'no-headphones', 'no-mic', 'unsupported') */
  out: { mode: 'off' | 'speaker' | 'headphones'; state: string };
};

export const initialModel = (): Model => ({
  status: 'no-device',
  device: null,
  values: {},
  params: {},
  kits: [],
  kit: '',
  track: 0,
  main: false,
  mixer: false,
  meters: Array(10).fill(0),
  page: 0,
  view: 0,
  playing: false,
  rec: false,
  step: -1,
  pat: [0, 0, 0, 0],
  next: [-1, -1, -1, -1],
  from: [0, 0, 0, 0],
  mute: 0,
  cursor: -1,
  lane: 0,
  pitch: 60,
  patterns: [null, null, null, null],
  hits: [],
  said: null,
  out: { mode: 'off', state: 'off' },
});

/** A track's step now: (the step since Start - from) % its length. */
export function trackStep(m: Model, t: number): number {
  const p = m.patterns[t];
  if (m.step < 0 || !p) return -1;
  const s = m.step - (m.from[t] ?? 0);
  return ((s % p.len) + p.len) % p.len;
}

const ASK_AGAIN_MS = 400; // a pattern asked for and not read by then is asked for again
const ASK_TRIES = 5;

/** The Rodeo, as the app sees it. Owns a RodeoClient; the UI subscribes. */
export class Groovebox {
  readonly client: RodeoClient;
  private m: Model = initialModel();
  private listeners = new Set<(m: Model) => void>();
  private rev = [-1, -1, -1, -1]; // each track's revision, as its last pattern reply had it
  private want = [-1, -1, -1, -1]; // and as the state last had it
  private retry: (ReturnType<typeof setTimeout> | null)[] = [null, null, null, null];
  private pulses = 0;
  private clockRunning = false;
  private local = new Map<string, { v: number; until: number }>(); // a touch's value, until the stream catches up
  private now: () => number;

  constructor(client = new RodeoClient(), now: () => number = () => Date.now()) {
    this.client = client;
    this.now = now;
    client.subscribe((s) => this.snapshot(s));
    client.listen((m) => this.midi(m));
    client.whenReady(() => {
      this.rev = [-1, -1, -1, -1];
      client.request(Cmd.kits);
    });
  }

  get model(): Model {
    return this.m;
  }

  subscribe(f: (m: Model) => void): () => void {
    this.listeners.add(f);
    return () => this.listeners.delete(f);
  }

  setDevice(name: string | null) {
    this.update({ device: name });
  }

  // ---- what the touch screen does

  /** A parameter, in its own units. Shown at once, sent throttled. */
  set(key: string, v: number) {
    const p = this.m.params[key];
    if (!p) return;
    v = Math.round(Math.max(p.min, Math.min(p.max, v)));
    this.local.set(key, { v, until: this.now() + 600 });
    this.client.set(key, v);
    this.update({ values: { ...this.m.values, [key]: v } });
  }

  selectTrack(t: number) {
    this.set('main', 0);
    this.set('track', t);
    this.update({ track: t, main: false, mixer: false });
  }

  selectMain() {
    this.set('main', 1);
    this.set('page', 0);
    this.update({ main: true, mixer: false, page: 0 });
  }

  selectMixer() {
    this.set('main', 2);
    this.update({ main: false, mixer: true });
  }

  /** Whether the firmware has the audio inputs and the mixer (an older one doesn't). */
  get hasMixer(): boolean {
    return !!this.m.params['in1.level'];
  }

  /** The strips' levels since the last ask; the answer lands in `meters`. */
  askMeters() {
    if (this.demo) this.demo.meters();
    else this.client.request(Cmd.meters);
  }

  setStripMute(s: Strip, muted: boolean) {
    if (s.kind === 'input') this.set(`${s.key}.mute`, muted ? 1 : 0);
    else if (s.kind === 'track') this.setMute(TRACKS.findIndex((t) => t.key === s.key), muted);
  }

  selectPage(pg: number) {
    this.set('page', pg);
    this.update({ page: pg });
  }

  setView(v: number) {
    this.set('view', v);
    this.update({ view: v });
  }

  play(on: boolean) {
    if (this.demo) this.demo.play(on);
    else this.client.request(Cmd.transport, [on ? 1 : 0]);
  }

  record(on: boolean) {
    this.client.request(Cmd.transport, [on ? 3 : 2]);
  }

  selectPattern(t: number, n: number) {
    this.client.request(Cmd.select, [t, n]);
    if (this.demo) this.update({ pat: this.m.pat.map((x, k) => (k === t ? n : x)) });
  }

  /** The demo, while no Rodeo is connected: it plays the transport. */
  demo: { play(on: boolean): void; meters(): void } | null = null;

  setMute(t: number, muted: boolean) {
    this.client.request(Cmd.mute, [t, muted ? 1 : 0]);
    this.update({ mute: muted ? this.m.mute | (1 << t) : this.m.mute & ~(1 << t) });
  }

  /** A step written: drawn at once, the Rodeo's reply replaces it. */
  setStep(t: number, i: number, s: Step) {
    const p = this.m.patterns[t];
    if (!p) return;
    const patterns = [...this.m.patterns];
    patterns[t] = { ...p, s: p.s.map((x, k) => (k === i ? s : x)) };
    this.update({ patterns });
    this.client.request(Cmd.setStep, setStepPayload(t, p.n, i, s));
  }

  /** 0 clear, 1 copy to `arg`, 2 shift earlier, 3 later, 4 length `arg` */
  patternOp(t: number, op: number, arg = 0) {
    const p = this.m.patterns[t];
    if (!p) return;
    this.client.request(Cmd.op, [t, p.n, op, arg]);
  }

  // ---- what comes in

  private snapshot(s: Snapshot) {
    if (this.demo) return;
    const change: Partial<Model> = { status: s.status, params: s.params };
    if (s.said) change.said = s.said.text;
    const st = s.state as (Snapshot['state'] & Record<string, unknown>) | null;
    if (st) {
      const now = this.now();
      const values = { ...st.p };
      for (const [k, l] of this.local) {
        if (now < l.until) values[k] = l.v;
        else this.local.delete(k);
      }
      const n = (k: string, d: number) => (typeof st[k] === 'number' ? (st[k] as number) : d);
      const arr = (k: string, d: number[]) => (Array.isArray(st[k]) ? (st[k] as number[]) : d);
      Object.assign(change, {
        values,
        track: values.track ?? this.m.track,
        page: values.page ?? this.m.page,
        main: values.main === 1,
        mixer: values.main === 2,
        view: values.view ?? this.m.view,
        rec: !!n('rec', 0),
        cursor: n('cur', -1),
        lane: n('lane', 0),
        pitch: n('pitch', this.m.pitch),
        mute: n('mute', 0),
        kit: typeof st.kit === 'string' ? st.kit : this.m.kit,
        pat: arr('pat', this.m.pat),
        next: arr('next', this.m.next),
        from: arr('from', [0, 0, 0, 0]),
      });
      if (!n('play', 0) && this.clockRunning) {
        this.clockRunning = false;
        Object.assign(change, { playing: false, step: -1 });
      }
      // A track's pattern whenever its revision moves. Only a reply counts it
      // as read, and one that doesn't come (a long SysEx lost on the way) is
      // asked for again, so an edit made on the panel is never missed.
      const revs = arr('rev', [-1, -1, -1, -1]);
      const pat = change.pat!;
      for (let t = 0; t < 4; t++) {
        const moved = pat[t] !== this.m.pat[t] || revs[t] !== this.want[t] || !this.m.patterns[t];
        this.want[t] = revs[t];
        if (moved && (pat[t] !== this.m.pat[t] || !this.retry[t])) this.ask(t, pat[t], ASK_TRIES);
      }
    }
    if (s.status !== 'ready') {
      this.clockRunning = false;
      Object.assign(change, { playing: false, step: -1 });
    }
    this.update(change);
  }

  private midi(m: number[]) {
    const b = m[0];
    if (b === 0xf8) {
      if (this.clockRunning) {
        if (this.pulses % 6 === 0) this.update({ step: this.pulses / 6 });
        this.pulses++;
      }
      return;
    }
    if (b === 0xfa || b === 0xfb) {
      this.clockRunning = true;
      this.pulses = 0;
      this.update({ playing: true, step: -1 });
      return;
    }
    if (b === 0xfc) {
      this.clockRunning = false;
      this.update({ playing: false, step: -1 });
      return;
    }
    if ((b & 0xf0) === 0x90 && m[2] > 0 && (b & 0x0f) < 4) {
      const hits = [...this.m.hits.slice(-15), { t: b & 0x0f, note: m[1], vel: m[2], at: this.now() }];
      this.update({ hits });
      return;
    }
    if (b !== 0xf0 || m.length < 8 || m[4] !== VERSION) return;
    const cmd = m[5];
    if ((cmd < 0x60 || cmd > 0x63) && cmd !== 0x6b) return;
    let body: unknown;
    try {
      body = JSON.parse(String.fromCharCode(...m.slice(6, -1)));
    } catch {
      return;
    }
    if (cmd === 0x6b) {
      const j = body as { in: number[]; tr: number[]; out: number[] };
      this.setMeters([...j.in, ...j.tr, ...j.out].map((x) => x / 1000));
      return;
    }
    if (cmd === 0x63) {
      this.update({ kits: (body as { kits: string[] }).kits ?? [] });
      return;
    }
    const p = parsePattern(body as Parameters<typeof parsePattern>[0]);
    if (p.t < 0 || p.t > 3 || p.n !== this.m.pat[p.t]) return;
    const patterns = [...this.m.patterns];
    patterns[p.t] = p;
    this.rev[p.t] = p.rev;
    if (p.rev === this.want[p.t]) this.stopAsking(p.t);
    this.update({ patterns });
  }

  /** New peaks: a meter jumps up to one and falls back about 24 dB a second. */
  setMeters(peaks: number[]) {
    const now = this.now();
    const fall = Math.pow(0.063, Math.min(1, (now - this.metersAt) / 1000));
    this.metersAt = now;
    this.update({ meters: this.m.meters.map((x, k) => Math.max(peaks[k] ?? 0, x * fall)) });
  }
  private metersAt = 0;

  private ask(t: number, n: number, tries: number) {
    this.stopAsking(t);
    this.client.request(Cmd.pattern, [t, n]);
    if (tries <= 1) return;
    const timer = setTimeout(() => {
      this.retry[t] = null;
      if (this.client.snapshot.status === 'ready' && (this.rev[t] !== this.want[t] || !this.m.patterns[t]))
        this.ask(t, this.m.pat[t], tries - 1);
    }, ASK_AGAIN_MS);
    (timer as { unref?: () => void }).unref?.(); // the tests: Node needn't wait for it
    this.retry[t] = timer;
  }

  private stopAsking(t: number) {
    if (this.retry[t]) clearTimeout(this.retry[t]!);
    this.retry[t] = null;
  }

  private update(change: Partial<Model>) {
    this.m = { ...this.m, ...change };
    for (const f of this.listeners) f(this.m);
  }

  /** For the demo: a change to the model, as if the Rodeo had sent it. */
  patch(change: Partial<Model>) {
    this.update(change);
  }
}
