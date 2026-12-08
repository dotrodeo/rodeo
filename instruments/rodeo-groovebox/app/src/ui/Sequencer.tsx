// The pattern under your fingers: the drum track's lanes, or another track's
// steps or piano roll, in bars of the time signature: as many as fit across (up
// to four, as the Pi screen shows), grouped by the beat. Tap a cell to put a hit or a
// note in or take it out; hold one to accent it. Edits go to the Rodeo as set
// step (21) and show at once.
import { useEffect, useState } from 'react';
import { Pressable, StyleSheet, Text, View } from 'react-native';

import {
  Flag,
  type Groovebox,
  LANES,
  type Model,
  meterBar,
  meterBeat,
  type Step,
  stepNotes,
  toggleLane,
  toggleNote,
  trackStep,
} from '../groovebox';
import { DIM, FAINT, INK, MONO, noteName, tint, trackColor } from './theme';

const MIN_CELL = 20; // points: a step narrower than this isn't a target
const MAX_BARS = 4;
const ROWS = 13; // the roll: an octave and a note

type Props = { m: Model; gb: Groovebox; width: number; height: number };

export function Sequencer({ m, gb, width, height }: Props) {
  const t = m.track;
  const p = m.patterns[t];
  const color = trackColor(t);
  const side = 44;
  const barSteps = meterBar(m.values.meter ?? 0), beat = meterBeat(m.values.meter ?? 0);
  const patternBars = p ? Math.ceil(p.len / barSteps) : 1; // a short pattern isn't squeezed into four bars' room
  const viewBars = Math.max(1, Math.min(MAX_BARS, m.values.bars ?? MAX_BARS, patternBars, Math.floor((width - side) / (barSteps * MIN_CELL))));
  const VIEW = viewBars * barSteps;
  const views = p ? Math.ceil(p.len / VIEW) : 1;
  const playing = trackStep(m, t);
  const [bar, setBar] = useState(0);
  const [follow, setFollow] = useState(true);
  const [low, setLow] = useState(48); // the roll's lowest note
  const shownBar = follow && playing >= 0 ? Math.floor(playing / VIEW) : Math.min(bar, views - 1);

  // the roll starts on the pattern's notes
  useEffect(() => {
    if (!p || t === 0) return;
    const notes = p.s.slice(0, p.len).flatMap((s) => stepNotes(t, s));
    if (notes.length) setLow(Math.max(0, Math.min(115, Math.min(...notes) - 2)));
  }, [t, p?.n]); // eslint-disable-line react-hooks/exhaustive-deps

  if (!p) {
    return (
      <View style={[styles.empty, { width, height }]}>
        <Text style={[styles.dim]}>WAITING FOR THE PATTERN</Text>
      </View>
    );
  }

  const edit = (i: number, f: (s: Step) => Step) => gb.setStep(t, i, f(p.s[i]));
  const accent = (i: number) => edit(i, (s) => (s.note ? { ...s, flags: s.flags ^ Flag.accent } : s));
  const cols = Array.from({ length: VIEW }, (_, k) => shownBar * VIEW + k);
  const roll = t !== 0 && m.view === 1;
  const rows = t === 0 ? LANES : roll ? ROWS : 1;
  const head = 34;
  const BAR_GAP = 6;
  const cw = (width - side - (viewBars - 1) * BAR_GAP) / VIEW;
  const ch = Math.min(52, (height - head) / rows);

  const cell = (i: number, row: number) => {
    const s = p.s[i];
    const inPattern = i < p.len;
    let on = false, vel = s.vel;
    let text = '';
    if (t === 0) {
      on = !!(s.note & (1 << row));
      vel = s.vels[row] || s.vel;
    } else if (roll) {
      const pitch = low + (ROWS - 1 - row);
      const at = stepNotes(t, s).indexOf(pitch);
      on = at >= 0;
      if (on && t === 3) vel = s.vels[at] || s.vel;
    } else {
      on = s.note > 0;
      text = on ? noteName(s.note).replace('#', '♯') : '';
    }
    const press = () => {
      if (!inPattern) return;
      if (t === 0) edit(i, (x) => toggleLane(x, row));
      else if (roll) edit(i, (x) => toggleNote(t, x, low + (ROWS - 1 - row)));
      else edit(i, (x) => (x.note ? { ...x, note: 0, more: [0, 0] } : { ...x, note: m.pitch || 60 }));
    };
    const accented = on && s.flags & Flag.accent;
    const isBeat = i % beat === 0;
    const barStart = i % barSteps === 0 && i % VIEW !== 0;
    const now = i === playing; // the playhead's column, brighter
    return (
      <Pressable
        key={i}
        onPress={press}
        onLongPress={() => inPattern && accent(i)}
        delayLongPress={350}
        style={[styles.cell, { width: cw, height: ch, marginLeft: barStart ? BAR_GAP : 0 }]}
      >
        <View
          style={[
            styles.pad,
            {
              borderColor: !inPattern ? 'transparent' : on ? (now ? INK : color) : now ? color : beat ? DIM : FAINT,
              backgroundColor: on ? tint(color, (now ? 0.45 : 0.25) + 0.55 * (vel / 127)) : now ? tint(color, 0.12) : 'transparent',
              borderWidth: accented ? 2.5 : 1,
            },
          ]}
        >
          {!!text && (
            <Text style={[styles.note, { fontSize: Math.min(11, cw * 0.3) }]} numberOfLines={1}>
              {text}
            </Text>
          )}
        </View>
      </Pressable>
    );
  };

  const rowLabel = (row: number) =>
    t === 0 ? `L${row + 1}` : roll ? noteName(low + (ROWS - 1 - row)) : 'STEP';

  return (
    <View style={{ width, height }}>
      <View style={[styles.head, { height: head }]}>
        <Text style={[styles.title, { color }]}>
          {t === 0 ? 'LANES' : roll ? 'ROLL' : 'STEPS'} · PAT {p.n + 1} · {p.len} STEPS
        </Text>
        <View style={styles.row}>
          {t !== 0 && (
            <Chip text={roll ? 'STEPS' : 'ROLL'} color={color} onPress={() => gb.setView(roll ? 0 : 1)} />
          )}
          {roll && <Chip text="▲" color={color} onPress={() => setLow((l) => Math.min(115, l + 12))} />}
          {roll && <Chip text="▼" color={color} onPress={() => setLow((l) => Math.max(0, l - 12))} />}
          {Array.from({ length: views }, (_, b) => (
            <Chip
              key={b}
              text={viewBars === 1 ? `${b + 1}` : `${b * viewBars + 1}-${Math.min((b + 1) * viewBars, Math.ceil(p.len / barSteps))}`}
              color={color}
              on={b === shownBar}
              onPress={() => {
                setFollow(false);
                setBar(b);
              }}
            />
          ))}
          {views > 1 && <Chip text="FOLLOW" color={color} on={follow} onPress={() => setFollow((f) => !f)} />}
        </View>
      </View>
      {Array.from({ length: rows }, (_, row) => (
        <View key={row} style={styles.row}>
          <Text style={[styles.side, { width: side, color: t !== 0 && roll && (low + ROWS - 1 - row) % 12 === 0 ? INK : DIM }]}>
            {rowLabel(row)}
          </Text>
          {cols.map((i) => cell(i, row))}
        </View>
      ))}
      <View style={[styles.row, { marginLeft: side }]}>
        {cols.map((i) => (
          <View key={i} style={{ width: cw, alignItems: 'center', marginLeft: i % barSteps === 0 && i % VIEW !== 0 ? BAR_GAP : 0 }}>
            <View style={[styles.head_dot, { backgroundColor: i === playing ? color : i === m.cursor ? DIM : 'transparent' }]} />
          </View>
        ))}
      </View>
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
  head: { flexDirection: 'row', alignItems: 'center', justifyContent: 'space-between', flexWrap: 'wrap' },
  title: { fontFamily: MONO, fontSize: 12, letterSpacing: 1.5 },
  row: { flexDirection: 'row', alignItems: 'center' },
  side: { fontFamily: MONO, fontSize: 10, letterSpacing: 1 },
  cell: { padding: 2 },
  pad: { flex: 1, borderRadius: 3, alignItems: 'center', justifyContent: 'center' },
  note: { fontFamily: MONO, color: '#000', fontWeight: '700' },
  head_dot: { width: 6, height: 6, borderRadius: 3, marginTop: 4 },
  chip: { borderWidth: 1, borderRadius: 4, paddingHorizontal: 8, paddingVertical: 4, marginLeft: 6 },
  chipText: { fontFamily: MONO, fontSize: 11, letterSpacing: 1 },
});
