// The sequencer as the Pi screen draws it (screen/src/main.cpp's DrawSequencer()
// and DrawRoll()), and touchable:
//   STEPS: the four tracks a row each, every step a box filled to its velocity,
//     the playhead under each track's, the panel's cursor on the selected one.
//   ROLL: the selected track with pitch up the side (the drums a row per lane),
//     each note a bar as long as its gate; the rows follow the notes showing and
//     the panel's cursor, so a note put in with the encoders is always in view.
//     The other three tracks shrink to strips underneath.
// Both show the bars the panel's cursor is in (or the playhead's), grouped by
// the beat. Tap a cell to put a note in or take it out, hold it to accent it.
// Under it all, the step the cursor is on: its notes, velocity, gate and flags.
import { useEffect, useState } from 'react';
import { type GestureResponderEvent, Pressable, StyleSheet, Text, View } from 'react-native';

import {
  Flag,
  type Groovebox,
  type Model,
  type Pattern,
  type Step,
  TRACKS,
  gateText,
  meterBar,
  meterBeat,
  noteGate,
  noteVel,
  poly,
  rollRange,
  stepNotes,
  toggleLane,
  toggleNote,
  trackStep,
} from '../groovebox';
import { DIM, FAINT, INK, MONO, noteName, tint, trackColor } from './theme';

const MIN_CELL = 18; // points: a step narrower than this isn't a target
const MAX_BARS = 4;
const BEAT_GAP = 2, BAR_GAP = 8;
const SIDE = 52; // the row names
const HEAD = 30, NUMS = 14, STRIP = 14, INFO = 44;
const ROW_LINE = '#141318';
const LETTERS = 'ABCDEFGH';

type Props = { m: Model; gb: Groovebox; width: number; height: number };

/** Where a press landed in the view it was on. A browser's click has no
 *  locationX, only the mouse event's offsetX (the target is that view: what's
 *  drawn over it takes no touches). */
function local(e: GestureResponderEvent): { x: number; y: number } {
  const n = e.nativeEvent as GestureResponderEvent['nativeEvent'] & { offsetX?: number; offsetY?: number };
  return Number.isFinite(n.locationX) ? { x: n.locationX, y: n.locationY } : { x: n.offsetX ?? 0, y: n.offsetY ?? 0 };
}

export function Sequencer({ m, gb, width, height }: Props) {
  const t = m.track;
  const p = m.patterns[t];
  const color = trackColor(t);
  const roll = m.view === 1;
  const barSteps = meterBar(m.values.meter ?? 0), beat = meterBeat(m.values.meter ?? 0);
  const live = m.status === 'ready' && m.cursor >= 0;

  // How many bars across: the longest pattern showing (all four tracks' in the
  // steps view, as the Pi screen does), the BARS setting, and what fits
  const longest = roll ? (p?.len ?? barSteps) : Math.max(1, ...m.patterns.map((q) => q?.len ?? 0));
  const fit = Math.floor((width - SIDE) / (barSteps * MIN_CELL));
  const viewBars = Math.max(1, Math.min(MAX_BARS, m.values.bars ?? MAX_BARS, Math.ceil(longest / barSteps), fit));
  const VIEW = viewBars * barSteps;
  const len = p?.len ?? barSteps;
  const views = Math.max(1, Math.ceil(longest / VIEW));

  // The bars showing: those the panel's cursor is in (or the selected track's
  // playhead), unless a page is picked; moving the cursor or the track lets go
  const [pick, setPick] = useState<number | null>(null);
  const [oct, setOct] = useState(0); // the roll moved by octaves from where it puts itself
  useEffect(() => setPick(null), [m.cursor, t]);
  useEffect(() => setOct(0), [t, m.view]);
  const at = live ? m.cursor : Math.max(0, trackStep(m, t));
  const autoView = Math.floor(Math.min(at, Math.max(0, len - 1)) / VIEW);
  const shown = Math.min(pick ?? autoView, views - 1);
  const w0 = shown * VIEW;

  // Where each step goes across: grouped by the beat, further by the bar
  const beatGaps = Math.floor((VIEW - 1) / beat), barGaps = Math.floor((VIEW - 1) / barSteps);
  const pitch = (width - SIDE - (beatGaps - barGaps) * BEAT_GAP - barGaps * BAR_GAP) / VIEW;
  const stepW = pitch - Math.min(6, pitch * 0.2);
  const gap = pitch - stepW;
  const stepX = (i: number) => SIDE + i * pitch + (Math.floor(i / beat) - Math.floor(i / barSteps)) * BEAT_GAP + Math.floor(i / barSteps) * BAR_GAP;
  const stepAt = (x: number) => {
    for (let i = VIEW - 1; i >= 0; i--) if (x >= stepX(i) - gap / 2 - (i % barSteps === 0 ? BAR_GAP / 2 : 0)) return i;
    return 0;
  };

  const strips = roll ? 3 * STRIP + 8 : 0;
  const gridH = Math.max(80, height - HEAD - NUMS - strips - INFO);

  const header = (
    <View style={[styles.head, { height: HEAD }]}>
      <Text style={[styles.title, { color }]} numberOfLines={1}>
        {TRACKS[t].name} · {roll ? 'ROLL' : 'STEPS'} · {LETTERS[m.pat[t]] ?? '?'}
        {views > 1 ? ` · BARS ${w0 / barSteps + 1}-${Math.min(w0 + VIEW, longest) / barSteps | 0 || 1}` : ''}
      </Text>
      <View style={styles.row}>
        <Chip text={roll ? 'STEPS' : 'ROLL'} color={color} onPress={() => gb.setView(roll ? 0 : 1)} />
        {roll && t !== 0 && <Chip text="▲" color={color} onPress={() => setOct((o) => Math.min(5, o + 1))} />}
        {roll && t !== 0 && <Chip text="▼" color={color} onPress={() => setOct((o) => Math.max(-5, o - 1))} />}
        {views > 1 &&
          Array.from({ length: views }, (_, b) => (
            <Chip key={b} text={`${b + 1}`} color={color} on={b === shown} onPress={() => setPick(b)} />
          ))}
      </View>
    </View>
  );

  // the bars' numbers over their first steps
  const numbers = (
    <View style={{ height: NUMS }}>
      {Array.from({ length: viewBars }, (_, b) => (
        <Text key={b} style={[styles.num, { left: stepX(b * barSteps) }]}>
          {w0 / barSteps + b + 1}
        </Text>
      ))}
    </View>
  );

  if (!p) {
    return (
      <View style={[styles.empty, { width, height }]}>
        <Text style={styles.dim}>WAITING FOR THE PATTERN</Text>
      </View>
    );
  }

  const edit = (track: number, i: number, f: (s: Step) => Step) => {
    const q = m.patterns[track];
    if (q && i < q.len) gb.setStep(track, i, f(q.s[i]));
  };
  const accent = (track: number, i: number) => edit(track, i, (s) => (s.note ? { ...s, flags: s.flags ^ Flag.accent } : s));

  return (
    <View style={{ width, height }}>
      {header}
      {numbers}
      {roll ? (
        <Roll m={m} p={p} t={t} w0={w0} VIEW={VIEW} height={gridH} width={width} oct={oct} live={live}
          stepX={stepX} stepAt={stepAt} stepW={stepW} pitch={pitch} barSteps={barSteps} beat={beat}
          onToggle={(i, n) => edit(t, i, (s) => (t === 0 ? toggleLane(s, n) : toggleNote(t, s, n, poly(t, m.values))))}
          onAccent={(i) => accent(t, i)} />
      ) : (
        <Steps m={m} w0={w0} VIEW={VIEW} height={gridH} width={width} live={live}
          stepX={stepX} stepAt={stepAt} stepW={stepW} gap={gap}
          onToggle={(track, i) =>
            edit(track, i, (s) => {
              if (track === 0) return toggleLane(s, m.lane);
              if (s.note) return { ...s, note: 0, more: [0, 0] };
              return { ...s, note: track === t ? m.pitch || 60 : track === 1 ? 36 : 60 };
            })
          }
          onAccent={accent}
          onSelect={(track) => gb.selectTrack(track)} />
      )}
      {roll && <Strips m={m} t={t} w0={w0} VIEW={VIEW} stepX={stepX} stepW={stepW} />}
      <StepInfo m={m} t={t} p={p} live={live} />
    </View>
  );
}

// ------------------------------------------------------------------ steps

type StepsProps = {
  m: Model; w0: number; VIEW: number; height: number; width: number; live: boolean;
  stepX: (i: number) => number; stepAt: (x: number) => number; stepW: number; gap: number;
  onToggle: (t: number, i: number) => void; onAccent: (t: number, i: number) => void; onSelect: (t: number) => void;
};

function Steps({ m, w0, VIEW, height, width, live, stepX, stepAt, stepW, gap, onToggle, onAccent, onSelect }: StepsProps) {
  const rowH = Math.min(120, height / 4);
  const bh = Math.max(12, Math.min(rowH - 16, Math.max(30, stepW * 1.6)));
  const where = (e: GestureResponderEvent) => {
    const { x, y } = local(e);
    return { t: Math.max(0, Math.min(3, Math.floor(y / rowH))), i: w0 + stepAt(x), x };
  };
  return (
    <View style={{ width, height: rowH * 4 }}>
      <View pointerEvents="none" style={StyleSheet.absoluteFill}>
        {TRACKS.map((tr, t) => {
          const p = m.patterns[t];
          const sel = t === m.track && !m.main;
          const muted = !!(m.mute & (1 << t));
          const a = muted ? 0.35 : 1;
          const y = t * rowH;
          const here = trackStep(m, t) - w0;
          const cells = [];
          for (let j = 0; j < VIEW; j++) {
            const i = w0 + j;
            const st = p?.s[i];
            const inside = !!p && i < p.len;
            const on = inside && !!st && st.note > 0;
            const x = stepX(j), by = y + (rowH - bh) / 2 - 2;
            if (!inside) {
              cells.push(<View key={j} style={[styles.abs, { left: x, top: by, width: stepW, height: bh, borderWidth: 1, borderColor: tint(tr.color, 0.06) }]} />);
              continue;
            }
            if (!on) {
              cells.push(<View key={j} style={[styles.abs, { left: x, top: by, width: stepW, height: bh, borderWidth: 1.5, borderColor: m.playing && j === here ? tint(tr.color, 0.6) : tint(tr.color, 0.18) }]} />);
              continue;
            }
            const vel = t === 0 && sel ? noteVel(0, st!, m.lane) : st!.vel;
            const pad = Math.max(1.5, stepW * 0.18), vh = (bh - 2 * pad) * (0.3 + (0.7 * vel) / 127);
            cells.push(
              <View key={j} style={[styles.abs, { left: x, top: by, width: stepW, height: bh, borderWidth: 2, borderColor: tint(tr.color, a) }]}>
                <View style={{ position: 'absolute', left: pad - 2, right: pad - 2, bottom: pad - 2, height: vh, backgroundColor: tint(tr.color, a) }} />
              </View>,
            );
            if (st!.flags & Flag.accent)
              cells.push(<View key={`a${j}`} style={[styles.abs, { left: x + stepW / 2 - 2, top: by - 6, width: 4, height: 3, backgroundColor: INK }]} />);
            if (st!.flags & Flag.tie && t !== 0)
              cells.push(<View key={`t${j}`} style={[styles.abs, { left: x + stepW, top: by + bh / 2 - 1, width: gap + 4, height: 2, backgroundColor: tint(tr.color, a) }]} />);
            if (t === 0 && sel && live && st!.note & (1 << m.lane))
              cells.push(<View key={`l${j}`} style={[styles.abs, { left: x + stepW / 2 - 2.5, top: by + bh + 3, width: 5, height: 5, borderRadius: 2.5, backgroundColor: INK }]} />);
          }
          if (m.playing && here >= 0 && here < VIEW)
            cells.push(<View key="here" style={[styles.abs, { left: stepX(here), top: y + rowH - 6, width: stepW, height: 2, backgroundColor: tint(tr.color, 0.9) }]} />);
          if (sel && live && m.cursor >= w0 && m.cursor < w0 + VIEW)
            cells.push(<View key="cur" style={[styles.abs, { left: stepX(m.cursor - w0) - 2, top: y + (rowH - bh) / 2 - 6, width: stepW + 4, height: bh + 8, borderWidth: 1.5, borderColor: INK }]} />);
          return (
            <View key={tr.key} style={StyleSheet.absoluteFill}>
              <Text style={[styles.track, { top: y + rowH / 2 - 10, color: muted ? FAINT : sel ? tr.color : DIM, textDecorationLine: muted ? 'line-through' : 'none' }]}>
                {tr.name}
              </Text>
              {sel && <View style={[styles.abs, { left: 0, top: y + rowH / 2 + 6, width: 18, height: 2, backgroundColor: tr.color }]} />}
              {t === 0 && sel && live && <Text style={[styles.lane, { top: y + rowH / 2 + 9 }]}>LANE {m.lane + 1}</Text>}
              {cells}
            </View>
          );
        })}
      </View>
      <Pressable
        style={StyleSheet.absoluteFill}
        delayLongPress={350}
        onPress={(e) => {
          const w = where(e);
          if (w.x < SIDE) onSelect(w.t);
          else onToggle(w.t, w.i);
        }}
        onLongPress={(e) => {
          const w = where(e);
          if (w.x >= SIDE) onAccent(w.t, w.i);
        }}
      />
    </View>
  );
}

// ------------------------------------------------------------------ the roll

type RollProps = {
  m: Model; p: Pattern; t: number; w0: number; VIEW: number; height: number; width: number; oct: number; live: boolean;
  stepX: (i: number) => number; stepAt: (x: number) => number; stepW: number; pitch: number; barSteps: number; beat: number;
  onToggle: (i: number, n: number) => void; onAccent: (i: number) => void;
};

function Roll({ m, p, t, w0, VIEW, height, width, oct, live, stepX, stepAt, stepW, pitch, barSteps, beat, onToggle, onAccent }: RollProps) {
  const color = trackColor(t);
  let [lo, hi] = rollRange(t, p, w0, VIEW, live ? m.pitch : null);
  if (t !== 0 && oct) {
    const d = Math.max(-lo, Math.min(127 - hi, oct * 12));
    (lo += d), (hi += d);
  }
  const rows = hi - lo + 1;
  const rh = height / rows;
  const rowY = (n: number) => height - (n - lo + 1) * rh;
  const x0 = SIDE, x1 = stepX(VIEW - 1) + stepW;
  const here = trackStep(m, t) - w0;
  const parts = [];

  for (let n = lo; n <= hi; n++) {
    const y = rowY(n);
    const c = t === 0 || n % 12 === 0;
    parts.push(<View key={`r${n}`} style={[styles.abs, { left: x0, top: y + rh - 0.5, width: x1 - x0, height: 1, backgroundColor: c ? FAINT : ROW_LINE }]} />);
    if ((c && rh * (t === 0 ? 1 : 12) >= 10) || rh >= 13) {
      const name = t === 0 ? `L${n + 1}` : noteName(n);
      const bright = (t === 0 && n === m.lane && live) || (t !== 0 && live && n === m.pitch);
      parts.push(
        <Text key={`n${n}`} style={[styles.rowName, { top: y + rh / 2 - 6, color: bright ? INK : c ? DIM : FAINT }]}>
          {name}
        </Text>,
      );
    }
  }
  for (let i = 0; i <= VIEW; i += Math.max(1, beat)) {
    const bar = i % barSteps === 0;
    const x = i < VIEW ? stepX(i) - (pitch - stepW) / 2 - (bar && i ? BAR_GAP / 2 : i ? BEAT_GAP / 2 : 0) : x1 + 2;
    parts.push(<View key={`b${i}`} style={[styles.abs, { left: x, top: 0, width: 1, height, backgroundColor: bar ? DIM : FAINT }]} />);
  }
  if (p.len - w0 < VIEW) {
    const x = stepX(Math.max(0, p.len - w0)) - 3;
    parts.push(<View key="end" style={[styles.abs, { left: x, top: 0, width: x1 - x + 4, height, backgroundColor: '#000000b0' }]} />);
  }
  const cursor = live && m.cursor >= w0 && m.cursor < w0 + VIEW;
  const curRow = t === 0 ? m.lane : m.pitch;
  if (live && curRow >= lo && curRow <= hi)
    parts.push(<View key="crow" style={[styles.abs, { left: x0, top: rowY(curRow), width: x1 - x0, height: rh, backgroundColor: '#ffffff0d' }]} />);
  if (cursor)
    parts.push(<View key="ccol" style={[styles.abs, { left: stepX(m.cursor - w0) - 3, top: 0, width: stepW + 6, height, backgroundColor: '#ffffff0d' }]} />);
  if (m.playing && here >= 0 && here < VIEW)
    parts.push(<View key="here" style={[styles.abs, { left: stepX(here) + stepW / 2 - 1, top: 0, width: 2, height, backgroundColor: tint(color, 0.35) }]} />);

  // every note sounding in the bars showing: those starting in them, and those
  // from earlier bars still held into them
  for (let i = 0; i < Math.min(p.len, w0 + VIEW); i++) {
    const st = p.s[i];
    const tie = !!(st.flags & Flag.tie) && t !== 0;
    for (const n of stepNotes(t, st)) {
      if (n < lo || n > hi) continue;
      const y = rowY(n) + 1.5, h = Math.max(3, rh - 3);
      let w = Math.max(6, (noteGate(t, st, n) / 8) * pitch - (pitch - stepW));
      if (tie) w = Math.max(w, pitch + 2);
      let x = i >= w0 ? stepX(i - w0) : x0 + (i - w0) * pitch;
      if (x + w <= x0) continue;
      if (x < x0) (w -= x0 - x), (x = x0);
      const more = x + w > x1 + 4;
      if (more) w = x1 + 4 - x;
      const nv = noteVel(t, st, n) / 127;
      parts.push(<View key={`s${i}n${n}`} style={[styles.abs, { left: x, top: y, width: w, height: h, backgroundColor: tint(color, 0.1 + 0.8 * nv), borderWidth: 1.5, borderColor: color }]} />);
      if (more)
        parts.push(<Text key={`m${i}n${n}`} style={[styles.more, { left: x + w + 1, top: y + h / 2 - 7, color }]}>›</Text>);
      if (st.flags & Flag.accent && i >= w0)
        parts.push(<View key={`a${i}n${n}`} style={[styles.abs, { left: x, top: y - 3, width: 6, height: 2, backgroundColor: INK }]} />);
    }
  }
  if (cursor && curRow >= lo && curRow <= hi)
    parts.push(<View key="cell" style={[styles.abs, { left: stepX(m.cursor - w0) - 3, top: rowY(curRow) - 1, width: stepW + 6, height: rh + 2, borderWidth: 2, borderColor: INK }]} />);

  const cell = (e: GestureResponderEvent) => {
    const { x, y } = local(e);
    if (x < SIDE) return null;
    const n = Math.max(lo, Math.min(hi, hi - Math.floor(y / rh)));
    return { i: w0 + stepAt(x), n };
  };
  return (
    <View style={{ width, height }}>
      <View pointerEvents="none" style={StyleSheet.absoluteFill}>
        {parts}
      </View>
      <Pressable
        style={StyleSheet.absoluteFill}
        delayLongPress={350}
        onPress={(e) => {
          const c = cell(e);
          if (c) onToggle(c.i, c.n);
        }}
        onLongPress={(e) => {
          const c = cell(e);
          if (c) onAccent(c.i);
        }}
      />
    </View>
  );
}

// The other three tracks under the roll, a strip each
function Strips({ m, t, w0, VIEW, stepX, stepW }: { m: Model; t: number; w0: number; VIEW: number; stepX: (i: number) => number; stepW: number }) {
  const others = [0, 1, 2, 3].filter((o) => o !== t);
  return (
    <View pointerEvents="none" style={{ height: 3 * STRIP + 8, marginTop: 8 }}>
      {others.map((o, k) => {
        const q = m.patterns[o];
        const muted = !!(m.mute & (1 << o));
        const c = TRACKS[o].color;
        const here = trackStep(m, o) - w0;
        const y = k * STRIP;
        const cells = [];
        for (let j = 0; j < VIEW; j++) {
          const i = w0 + j;
          const on = !!q && i < q.len && q.s[i].note > 0;
          const inside = !!q && i < q.len;
          cells.push(<View key={j} style={[styles.abs, { left: stepX(j), top: y + 3, width: stepW, height: 6, backgroundColor: !on ? tint(c, inside ? 0.08 : 0.03) : tint(c, muted ? 0.3 : 0.75) }]} />);
        }
        if (m.playing && here >= 0 && here < VIEW)
          cells.push(<View key="here" style={[styles.abs, { left: stepX(here), top: y + 10, width: stepW, height: 1.5, backgroundColor: INK }]} />);
        return (
          <View key={o} style={StyleSheet.absoluteFill}>
            <Text style={[styles.strip, { top: y, color: muted ? FAINT : DIM }]}>{TRACKS[o].name}</Text>
            {cells}
          </View>
        );
      })}
    </View>
  );
}

// The step the panel's cursor is on (or the playhead's): main.cpp's DrawStep()
function StepInfo({ m, t, p, live }: { m: Model; t: number; p: Pattern; live: boolean }) {
  const i = live ? m.cursor : Math.max(0, trackStep(m, t));
  const st = p.s[Math.min(i, p.s.length - 1)];
  const on = !!st && st.note > 0;
  const notes = on ? stepNotes(t, st).map((n) => (t === 0 ? `L${n + 1}` : noteName(n))).join(' ') : '-';
  const row = t === 0 ? m.lane : live ? m.pitch : st?.note ?? 0;
  const vel = on ? (t === 0 || t === 3 ? noteVel(t, st, row) : st.vel) : 0;
  const gate = on ? (t === 0 || t === 3 ? noteGate(t, st, row) : st.gate) : 0;
  const flags = on ? [st.flags & Flag.accent ? 'ACC' : '', st.flags & Flag.tie && t !== 0 ? 'TIE' : ''].filter(Boolean).join(' ') : '';
  const cells: [string, string][] = [
    [notes, t === 0 ? 'LANES' : t === 3 ? 'NOTES' : 'NOTE'],
    [on ? String(vel) : '-', 'VEL'],
    [on ? gateText(gate) : '-', 'GATE'],
    [flags || '-', 'FLAGS'],
  ];
  return (
    <View style={[styles.row, { height: INFO, marginTop: 4, borderTopWidth: 1, borderTopColor: FAINT, paddingTop: 4 }]}>
      <Text style={[styles.label, { width: SIDE }]}>STEP{'\n'}{i + 1}</Text>
      {cells.map(([v, k], n) => (
        <View key={k} style={{ flex: n === 0 ? 1.6 : 1, alignItems: n === 0 ? 'flex-start' : 'center' }}>
          <Text style={[styles.value, { color: on ? INK : DIM, fontSize: v.length > 8 ? 11 : v.length > 4 ? 13 : 16 }]} numberOfLines={1}>
            {v}
          </Text>
          <Text style={styles.label}>{k}</Text>
        </View>
      ))}
    </View>
  );
}

export function Chip({ text, color, on, onPress, onLongPress }: { text: string; color: string; on?: boolean; onPress: () => void; onLongPress?: () => void }) {
  return (
    <Pressable onPress={onPress} onLongPress={onLongPress} hitSlop={6} style={[styles.chip, { borderColor: on ? color : FAINT, backgroundColor: on ? tint(color, 0.18) : 'transparent' }]}>
      <Text style={[styles.chipText, { color: on ? color : INK }]}>{text}</Text>
    </Pressable>
  );
}

const styles = StyleSheet.create({
  empty: { alignItems: 'center', justifyContent: 'center' },
  dim: { fontFamily: MONO, color: DIM, letterSpacing: 2 },
  head: { flexDirection: 'row', alignItems: 'center', justifyContent: 'space-between' },
  title: { fontFamily: MONO, fontSize: 12, letterSpacing: 1.5, flexShrink: 1 },
  row: { flexDirection: 'row', alignItems: 'center' },
  abs: { position: 'absolute' },
  num: { position: 'absolute', top: 0, fontFamily: MONO, fontSize: 9, color: DIM, letterSpacing: 1 },
  track: { position: 'absolute', left: 0, fontFamily: MONO, fontSize: 11, fontWeight: '700', letterSpacing: 1.5 },
  lane: { position: 'absolute', left: 0, fontFamily: MONO, fontSize: 8, color: DIM, letterSpacing: 1 },
  rowName: { position: 'absolute', left: 0, width: SIDE - 8, textAlign: 'right', fontFamily: MONO, fontSize: 9, letterSpacing: 1 },
  more: { position: 'absolute', fontFamily: MONO, fontSize: 12, fontWeight: '700' },
  strip: { position: 'absolute', left: 0, fontFamily: MONO, fontSize: 8, letterSpacing: 1 },
  label: { fontFamily: MONO, fontSize: 9, color: DIM, letterSpacing: 1.5 },
  value: { fontFamily: MONO, fontWeight: '600' },
  chip: { borderWidth: 1, borderRadius: 4, paddingHorizontal: 8, paddingVertical: 4, marginLeft: 6 },
  chipText: { fontFamily: MONO, fontSize: 11, letterSpacing: 1 },
});
