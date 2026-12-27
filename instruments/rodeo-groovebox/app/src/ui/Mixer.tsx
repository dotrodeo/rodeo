// The mixer, as the Pi screen draws it (screen/src/main.cpp's DrawMixerPanel()):
// a strip for each audio input, each track and the master. Drag a strip's fader
// for its level, its knobs for the pan and the send; tap its name to mute it. The
// meters are before the levels, so an input shows what's plugged in even when it's
// down; they're dim on a strip that's down or muted.
import { useEffect, useMemo, useRef } from 'react';
import { PanResponder, Pressable, StyleSheet, Text, View } from 'react-native';

import { type Groovebox, type Model, STRIPS, type Strip, meterNorm, norm, show, stripMuted } from '../groovebox';
import { Knob } from './Knob';
import { DIM, FAINT, INK, MONO, tint } from './theme';

const METER_MS = 66;

export function Mixer({ m, gb, width, height }: { m: Model; gb: Groovebox; width: number; height: number }) {
  useEffect(() => {
    const timer = setInterval(() => gb.askMeters(), METER_MS);
    return () => clearInterval(timer);
  }, [gb]);

  // A phone held upright: the inputs over the tracks and the master
  const rows = width < 620 ? [STRIPS.slice(0, 4), STRIPS.slice(4)] : [STRIPS];
  const h = Math.max(230, (height - 12 * (rows.length - 1)) / rows.length);
  return (
    <View style={{ marginTop: 10 }}>
      {rows.map((row, r) => (
        <View key={r} style={{ flexDirection: 'row', marginTop: r ? 12 : 0 }}>
          {row.map((s) => (
            <StripView key={s.key} m={m} gb={gb} strip={s} width={width / Math.max(...rows.map((x) => x.length))} height={h} />
          ))}
        </View>
      ))}
    </View>
  );
}

function StripView({ m, gb, strip, width, height }: { m: Model; gb: Groovebox; strip: Strip; width: number; height: number }) {
  const at = STRIPS.indexOf(strip);
  const muted = stripMuted(m, strip);
  const value = (key: string) => m.values[key] ?? m.params[key]?.def ?? 0;
  const text = (key: string) => show(key, m.params[key], value(key), m.values, m.kits, m.kit);
  const level = norm(strip.level, m.params[strip.level], value(strip.level));
  const knob = Math.max(34, Math.min(58, width - 20));
  const faderH = Math.max(70, height - 58 - 2 * (knob + 26));
  const a = muted ? 0.3 : 1;
  const pick = () => m.values.strip !== at && gb.set('strip', at);
  const peaks = strip.kind === 'master' ? m.meters.slice(8, 10) : [m.meters[at]];
  const clip = strip.kind === 'input' && m.meters[at] > 0.98;
  return (
    <View style={[styles.strip, { width: width - 4, height, borderColor: m.values.strip === at ? tint(strip.color, 0.8) : 'transparent' }]}>
      <Pressable
        accessibilityLabel={`${strip.name} ${muted ? 'muted' : 'on'}`}
        onPress={() => {
          pick();
          gb.setStripMute(strip, !muted);
        }}
        disabled={strip.kind === 'master'}
        style={styles.name}
        hitSlop={4}
      >
        <Text adjustsFontSizeToFit numberOfLines={1} style={[styles.nameText, { color: muted ? DIM : strip.color, textDecorationLine: muted ? 'line-through' : 'none' }]}>
          {strip.name}
        </Text>
        <Text style={styles.state}>{muted ? 'MUTED' : clip ? 'CLIP' : ' '}</Text>
      </Pressable>
      <View style={{ flexDirection: 'row', alignItems: 'flex-end' }}>
        <Fader level={level} height={faderH} width={Math.min(48, width * 0.6)} color={tint(strip.color, a)} line={tint(strip.color, 0.45 * a)} onGrab={pick} onMove={(x) => gb.set(strip.level, x * 1000)} />
        {peaks.map((p, k) => (
          <View key={k} style={{ width: peaks.length > 1 ? 4 : 7, height: faderH, marginLeft: 2, backgroundColor: FAINT, justifyContent: 'flex-end' }}>
            <View style={{ height: faderH * meterNorm(p ?? 0), backgroundColor: tint(strip.color, muted || level <= 0 ? 0.35 : 0.9) }} />
          </View>
        ))}
      </View>
      <Text style={styles.value}>{text(strip.level)}</Text>
      {strip.pan && strip.send
        ? ([['PAN', strip.pan, 0], ['SEND', strip.send, 0]] as const).map(([label, key, reset]) => {
            const p = m.params[key];
            return (
              <Knob
                key={key}
                label={label}
                text={text(key)}
                norm={norm(key, p, value(key))}
                color={muted ? DIM : strip.color}
                choices={0}
                size={knob}
                onTurn={(x) => p && gb.set(key, p.min + Math.max(0, Math.min(1, x)) * (p.max - p.min))}
                onReset={() => gb.set(key, reset)}
              />
            );
          })
        : null}
    </View>
  );
}

type FaderProps = { level: number; height: number; width: number; color: string; line: string; onGrab: () => void; onMove: (x: number) => void };

function Fader({ level, height, width, color, line, onGrab, onMove }: FaderProps) {
  const start = useRef(0);
  const live = useRef({ level, height, onGrab, onMove });
  live.current = { level, height, onGrab, onMove };
  const responder = useMemo(
    () =>
      PanResponder.create({
        onStartShouldSetPanResponder: () => true,
        onMoveShouldSetPanResponder: () => true,
        onPanResponderTerminationRequest: () => false, // a fader keeps its finger
        onPanResponderGrant: () => {
          start.current = live.current.level;
          live.current.onGrab();
        },
        onPanResponderMove: (_, g) => {
          if (g.dy) live.current.onMove(Math.max(0, Math.min(1, start.current - g.dy / live.current.height)));
        },
      }),
    [],
  );
  const y = height * (1 - level);
  return (
    <View style={{ width, height }} {...responder.panHandlers}>
      {Array.from({ length: 9 }, (_, k) => (
        <View key={k} pointerEvents="none" style={{ position: 'absolute', left: width / 2 - 6, top: (height * k) / 8 - 1, width: 12, height: 1.5, backgroundColor: FAINT }} />
      ))}
      <View pointerEvents="none" style={{ position: 'absolute', left: width / 2 - 2, top: y, width: 4, height: height - y, backgroundColor: line }} />
      <View pointerEvents="none" style={{ position: 'absolute', left: width / 2 - 16, top: y - 4, width: 32, height: 8, backgroundColor: color }} />
    </View>
  );
}

const styles = StyleSheet.create({
  strip: { alignItems: 'center', borderWidth: 1, borderRadius: 6, marginRight: 4, paddingTop: 4 },
  name: { alignSelf: 'stretch', alignItems: 'center', marginBottom: 6 },
  nameText: { fontFamily: MONO, fontSize: 12, letterSpacing: 1.2, fontWeight: '600' },
  state: { fontFamily: MONO, fontSize: 9, letterSpacing: 1.2, color: INK },
  value: { fontFamily: MONO, fontSize: 13, fontWeight: '600', color: INK, marginTop: 6 },
});
