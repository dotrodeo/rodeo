// A touch version of one of the Rodeo's encoders: drag up or down anywhere on it
// to turn it (a choice clicks a notch at a time), double-tap to put it back to
// the firmware's default. Line art: an open arc, the value as a brighter arc.
import { useMemo, useRef } from 'react';
import { PanResponder, StyleSheet, Text, View } from 'react-native';
import Svg, { Circle, Path } from 'react-native-svg';

import { DIM, FAINT, INK, MONO, tint } from './theme';

const SWEEP = 270; // degrees, from 7:30 round to 4:30
const FULL_DRAG = 220; // points of drag for the whole range
const NOTCH = 28; // points a notch, for a choice

type Props = {
  label: string;
  text: string; // the value, as the screen shows it
  norm: number; // 0..1
  color: string;
  choices: number; // > 0: a choice of this many; 0: continuous
  size: number;
  /** Where to go: x is the new position 0..1 (continuous), or a notch offset (a choice) */
  onTurn: (x: number) => void;
  onReset: () => void;
};

function arc(cx: number, cy: number, r: number, from: number, to: number) {
  const a = (deg: number) => ((deg - 90) * Math.PI) / 180;
  const p = (deg: number) => `${cx + r * Math.cos(a(deg))} ${cy + r * Math.sin(a(deg))}`;
  const large = to - from > 180 ? 1 : 0;
  return `M ${p(from)} A ${r} ${r} 0 ${large} 1 ${p(to)}`;
}

export function Knob({ label, text, norm, color, choices, size, onTurn, onReset }: Props) {
  const start = useRef({ norm: 0, notches: 0, lastTap: 0 });
  const live = useRef({ norm, onTurn, onReset, choices });
  live.current = { norm, onTurn, onReset, choices };

  const responder = useMemo(
    () =>
      PanResponder.create({
        onStartShouldSetPanResponder: () => true,
        onMoveShouldSetPanResponder: () => true,
        onPanResponderTerminationRequest: () => false, // a knob keeps its finger
        onPanResponderGrant: () => {
          const now = Date.now();
          if (now - start.current.lastTap < 280) {
            live.current.onReset();
            start.current.lastTap = 0;
          } else start.current.lastTap = now;
          start.current.norm = live.current.norm;
          start.current.notches = 0;
        },
        onPanResponderMove: (_, g) => {
          if (Math.abs(g.dy) > 4) start.current.lastTap = 0; // a drag, not a tap
          if (live.current.choices > 0) {
            const notches = Math.trunc(-g.dy / NOTCH);
            if (notches !== start.current.notches) {
              live.current.onTurn(notches - start.current.notches);
              start.current.notches = notches;
            }
          } else {
            live.current.onTurn(start.current.norm - g.dy / FULL_DRAG);
          }
        },
      }),
    [],
  );

  const c = size / 2, r = size / 2 - 6, from = -SWEEP / 2, to = from + SWEEP * Math.max(0, Math.min(1, norm));
  return (
    <View style={[styles.knob, { width: size + 16 }]} {...responder.panHandlers}>
      <Svg width={size} height={size}>
        <Path d={arc(c, c, r, from, from + SWEEP)} stroke={FAINT} strokeWidth={3} fill="none" strokeLinecap="round" />
        {norm > 0.002 && <Path d={arc(c, c, r, from, to)} stroke={color} strokeWidth={3} fill="none" strokeLinecap="round" />}
        <Circle
          cx={c + (r - 9) * Math.cos(((to - 90) * Math.PI) / 180)}
          cy={c + (r - 9) * Math.sin(((to - 90) * Math.PI) / 180)}
          r={3}
          fill={color}
        />
        <Circle cx={c} cy={c} r={r - 18} stroke={tint(color, 0.18)} strokeWidth={1} fill="none" />
      </Svg>
      <View style={[StyleSheet.absoluteFill, styles.center, { height: size }]} pointerEvents="none">
        <Text style={[styles.value, { color: INK, fontSize: size * (text.length > 5 ? 0.13 : text.length > 4 ? 0.145 : 0.16) }]} numberOfLines={1}>
          {text}
        </Text>
      </View>
      <Text style={[styles.label, { color }]} numberOfLines={1}>
        {label}
      </Text>
    </View>
  );
}

const styles = StyleSheet.create({
  knob: { alignItems: 'center', paddingVertical: 4 },
  center: { alignItems: 'center', justifyContent: 'center' },
  value: { fontFamily: MONO, fontWeight: '600', letterSpacing: 0.5 },
  label: { fontFamily: MONO, fontSize: 12, letterSpacing: 1.5, marginTop: 2, color: DIM },
});
