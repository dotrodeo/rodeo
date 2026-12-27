// The app's one screen: the groovebox screen's parts, each one touchable.
//   top: what's connected, the tempo, play and record
//   tracks: tap to select, hold to mute; MAIN is the globals' pages, MIXER the mixer,
//     in the sequencer's place
//   pages: the selected track's, each with four knobs (the Rodeo's encoders)
//   patterns: the selected track's eight, and what you can do to one
//   the sequencer: lanes, steps or the piano roll
// Selecting a track or a page selects it on the Rodeo too, as its own panel
// would, so the Pi screen and the encoders follow the phone and the other way round.
import { useKeepAwake } from 'expo-keep-awake';
import { StatusBar } from 'expo-status-bar';
import { type ComponentRef, useEffect, useRef, useState } from 'react';
import { Pressable, ScrollView, StyleSheet, Text, View, useWindowDimensions } from 'react-native';
import { SafeAreaProvider, SafeAreaView } from 'react-native-safe-area-context';

import { groovebox as gb, platform, setPhoneOut, useGroovebox } from '../connection';
import { INPUT_COLOR, type Model, PATTERNS, TRACKS, denorm, itemLabel, norm, pagesOf, show } from '../groovebox';
import { Knob } from './Knob';
import { Mixer } from './Mixer';
import { Sequencer } from './Sequencer';
import { World } from './World';
import { BG, DIM, FAINT, INK, MAIN_COLOR, MONO, tint, trackColor } from './theme';

export default function App() {
  return (
    <SafeAreaProvider>
      <StatusBar style="light" />
      <SafeAreaView style={styles.root} edges={['top', 'bottom', 'left', 'right']}>
        <Screen />
      </SafeAreaView>
    </SafeAreaProvider>
  );
}

function Screen() {
  useKeepAwake();
  const m = useGroovebox();
  const { width, height } = useWindowDimensions();
  const wide = width > height && width > 700;
  const pad = 12;
  const [topH, setTopH] = useState(300);

  const controls = (w: number) => (
    <View style={{ width: w }}>
      <Tracks m={m} />
      {!m.mixer && <Pages m={m} width={w} />}
      {!m.mixer && <Patterns m={m} />}
    </View>
  );

  // A desktop's window (the Mac's, a browser's): the Pi screen's arrangement,
  // the world beside the track and its pages, the sequencer the whole width under them
  if (wide && height >= 560 && (platform === 'mac' || width >= 1000)) {
    const right = Math.min(480, Math.max(400, width * 0.3));
    const worldW = width - right - 3 * pad;
    const worldH = Math.min(worldW * 0.5, (height - 90) * 0.42);
    return (
      <View style={[styles.fill, { padding: pad }]}>
        <Top m={m} />
        <View onLayout={(e) => setTopH(e.nativeEvent.layout.height)} style={[styles.row, { alignItems: 'flex-start', borderBottomWidth: 1, borderColor: FAINT, paddingBottom: 8, marginBottom: 8 }]}>
          <World m={m} width={worldW} height={worldH} />
          <View style={{ marginLeft: pad, width: right }}>{controls(right)}</View>
        </View>
        {m.mixer ? (
          <Mixer m={m} gb={gb} width={width - 2 * pad} height={height - 2 * pad - 80 - topH} />
        ) : (
          <Sequencer m={m} gb={gb} width={width - 2 * pad} height={Math.max(200, height - 2 * pad - 70 - topH)} />
        )}
      </View>
    );
  }

  if (wide && m.mixer) {
    return (
      <ScrollView style={styles.fill} contentContainerStyle={{ padding: pad }}>
        <Top m={m} />
        {controls(width - 2 * pad)}
        <Mixer m={m} gb={gb} width={width - 2 * pad} height={height - 150} />
      </ScrollView>
    );
  }

  if (wide) {
    const left = Math.min(460, width * 0.42);
    return (
      <View style={[styles.fill, { padding: pad }]}>
        <Top m={m} />
        <View style={[styles.row, styles.fill, { alignItems: 'flex-start' }]}>
          {controls(left)}
          <View style={{ marginLeft: pad, flex: 1 }}>
            <Sequencer m={m} gb={gb} width={width - left - 3 * pad - 60} height={height - 120} />
          </View>
        </View>
      </View>
    );
  }
  const w = width - 2 * pad;
  return (
    <ScrollView style={styles.fill} contentContainerStyle={{ padding: pad }}>
      <Top m={m} />
      {controls(w)}
      {m.mixer ? (
        <Mixer m={m} gb={gb} width={w} height={Math.max(520, height - 220)} />
      ) : (
        <Sequencer m={m} gb={gb} width={w} height={Math.max(300, Math.min(height * 0.5, w * 1.1))} />
      )}
    </ScrollView>
  );
}

function Top({ m }: { m: Model }) {
  // The Rodeo's connection, as a light: green live, amber connecting, dim the demo
  const live = m.status === 'ready';
  const light = live ? TRACKS[1].color : m.status === 'connecting' ? MAIN_COLOR : m.status === 'not-rodeo' ? TRACKS[0].color : DIM;
  const what = live ? 'LIVE' : m.status === 'connecting' ? 'CONNECTING' : m.status === 'not-rodeo' ? 'NOT A GROOVEBOX' : 'DEMO';
  return (
    <View style={[styles.row, styles.top]}>
      <View style={[styles.row, { flex: 1 }]}>
        <Text style={styles.brand} numberOfLines={1}>RODEO GROOVEBOX</Text>
        <View accessibilityLabel={what} style={[styles.light, { backgroundColor: light, shadowColor: light, shadowOpacity: live ? 0.9 : 0 }]} />
      </View>
      <Pressable onPress={() => gb.selectMain()} hitSlop={8}>
        <Text style={styles.tempo}>{m.values.tempo ?? 120}</Text>
        <Text style={[styles.small, { textAlign: 'right' }]}>BPM</Text>
      </Pressable>
      <Pressable
        onPress={() => gb.play(!m.playing)}
        style={[styles.transport, { borderColor: m.playing ? TRACKS[1].color : DIM }]}
        hitSlop={6}
      >
        <Text style={[styles.transportText, { color: m.playing ? TRACKS[1].color : INK }]}>{m.playing ? '■' : '▶'}</Text>
      </Pressable>
      <Pressable
        onPress={() => gb.record(!m.rec)}
        style={[styles.transport, { borderColor: m.rec ? TRACKS[0].color : DIM, backgroundColor: m.rec ? tint(TRACKS[0].color, 0.2) : 'transparent' }]}
        hitSlop={6}
      >
        <Text style={[styles.transportText, { color: m.rec ? TRACKS[0].color : INK }]}>●</Text>
      </Pressable>
    </View>
  );
}

// The tracks, each with its level and its sound under its name, always in view
// (the Pi screen's mixer, pot bank 2): tap to select, hold to mute.
function Tracks({ m }: { m: Model }) {
  const energy = useEnergy(m);
  return (
    <View style={[styles.row, { marginTop: 10 }]}>
      {TRACKS.map((tr, t) => {
        const sel = !m.main && !m.mixer && m.track === t;
        const muted = !!(m.mute & (1 << t));
        const key = `${tr.key}.level`;
        const p = m.params[key];
        const level = p ? norm(key, p, m.values[key] ?? p.def) : 0.8;
        const a = muted ? 0.25 : 1;
        return (
          <Pressable
            key={tr.key}
            onPress={() => gb.selectTrack(t)}
            onLongPress={() => gb.setMute(t, !muted)}
            delayLongPress={350}
            style={[styles.tab, { borderColor: sel ? tr.color : FAINT, backgroundColor: sel ? tint(tr.color, 0.12) : 'transparent' }]}
          >
            <Text adjustsFontSizeToFit numberOfLines={1} style={[styles.tabText, { color: muted ? DIM : tr.color, textDecorationLine: muted ? 'line-through' : 'none' }]}>
              {tr.name}
            </Text>
            <View style={styles.meter}>
              <View style={[styles.meterLine, { backgroundColor: FAINT }]} />
              <View style={[styles.meterLine, { width: `${level * 100}%`, backgroundColor: tint(tr.color, 0.55 * a) }]} />
              <View style={[styles.meterPot, { left: `${level * 100}%`, backgroundColor: tint(tr.color, a) }]} />
              <View style={[styles.meterSound, { width: `${level * Math.min(1, energy[t]) * 100}%`, backgroundColor: tint(tr.color, 0.9 * a) }]} />
            </View>
          </Pressable>
        );
      })}
      <Pressable
        onPress={() => gb.selectMain()}
        style={[styles.tab, { flex: 0.8, borderColor: m.main ? MAIN_COLOR : FAINT, backgroundColor: m.main ? tint(MAIN_COLOR, 0.12) : 'transparent' }]}
      >
        <Text style={[styles.tabText, { color: MAIN_COLOR }]}>MAIN</Text>
        {(() => {
          const p = m.params.master;
          const level = p ? norm('master', p, m.values.master ?? p.def) : 0.8;
          return (
            <View style={styles.meter}>
              <View style={[styles.meterLine, { backgroundColor: FAINT }]} />
              <View style={[styles.meterLine, { width: `${level * 100}%`, backgroundColor: tint(MAIN_COLOR, 0.55) }]} />
              <View style={[styles.meterPot, { left: `${level * 100}%`, backgroundColor: MAIN_COLOR }]} />
            </View>
          );
        })()}
      </Pressable>
      {gb.hasMixer && (
        <Pressable
          onPress={() => gb.selectMixer()}
          style={[styles.tab, { flex: 0.85, borderColor: m.mixer ? INPUT_COLOR : FAINT, backgroundColor: m.mixer ? tint(INPUT_COLOR, 0.12) : 'transparent' }]}
        >
          <Text adjustsFontSizeToFit numberOfLines={1} style={[styles.tabText, { color: INPUT_COLOR }]}>MIXER</Text>
          <View style={styles.meter} />
        </Pressable>
      )}
    </View>
  );
}

/** Each track's sound now, 0..1: its last notes' velocities, fading as the Pi
 *  screen's energy does. Redraws only while something is sounding. */
function useEnergy(m: Model): number[] {
  const [, tick] = useState(0);
  const now = Date.now();
  const energy = [0, 0, 0, 0];
  for (const h of m.hits) {
    const age = now - h.at;
    if (age >= 0 && age < 1500) energy[h.t] = Math.max(energy[h.t], (h.vel / 127) * Math.exp(-age / 260));
  }
  const sounding = energy.some((e) => e > 0.01);
  useEffect(() => {
    if (!sounding) return;
    let id = 0;
    const loop = () => {
      tick((n) => n + 1);
      id = requestAnimationFrame(loop);
    };
    id = requestAnimationFrame(loop);
    return () => cancelAnimationFrame(id);
  }, [sounding]);
  return energy;
}

function Pages({ m, width }: { m: Model; width: number }) {
  const t = m.main ? -1 : m.track;
  const color = trackColor(t);
  const pages = pagesOf(t);
  const pg = Math.min(m.page, pages.length - 1);
  const page = pages[pg];
  const size = Math.min(92, (width - 4 * 16) / 4);
  // The page's title kept in view, whether it was picked here or on the Rodeo
  const scroll = useRef<ComponentRef<typeof ScrollView>>(null);
  const xs = useRef<Record<string, { x: number; w: number }>>({});
  useEffect(() => {
    const at = xs.current[`${t}:${pg}`];
    if (at) scroll.current?.scrollTo({ x: Math.max(0, at.x + at.w / 2 - width / 2), animated: true });
  }, [t, pg, width]);
  return (
    <View style={{ marginTop: 10 }}>
      <ScrollView ref={scroll} horizontal showsHorizontalScrollIndicator={false} contentContainerStyle={styles.row}>
        {pages.map((p, i) => (
          <Pressable
            key={p.title}
            onPress={() => gb.selectPage(i)}
            onLayout={(e) => {
              const { x, width: w } = e.nativeEvent.layout;
              xs.current[`${t}:${i}`] = { x, w };
              if (i === pg) scroll.current?.scrollTo({ x: Math.max(0, x + w / 2 - width / 2), animated: false });
            }}
            hitSlop={4}
            style={[styles.page, { borderBottomColor: i === pg ? color : 'transparent' }]}>
            <Text style={[styles.pageText, { color: i === pg ? color : DIM }]}>{p.title}</Text>
          </Pressable>
        ))}
      </ScrollView>
      {page.items[0]?.key === 'phoneout' ? <PhoneOut m={m} /> : (
      <View style={[styles.row, { justifyContent: 'space-between', marginTop: 8 }]}>
        {page.items.map((it) => {
          const p = m.params[it.key];
          const v = m.values[it.key] ?? p?.def ?? 0;
          const choices = p ? (p.names?.length ? p.names.length : p.max - p.min <= 12 ? p.max - p.min + 1 : 0) : 0;
          const kits = it.key === 'drums.kit' ? m.kits.length : 0;
          return (
            <Knob
              key={it.key}
              label={itemLabel(it, m.values)}
              text={p ? show(it.key, p, v, m.values, m.kits, m.kit) : '—'}
              norm={p ? (kits ? v / Math.max(1, kits - 1) : norm(it.key, p, v)) : 0}
              color={color}
              choices={kits || choices}
              size={size}
              onTurn={(x) => {
                if (!p) return;
                if (kits || choices) gb.set(it.key, v + x);
                else gb.set(it.key, denorm(it.key, p, x));
              }}
              onReset={() => p && gb.set(it.key, p.def)}
            />
          );
        })}
      </View>
      )}
    </View>
  );
}

// On a Mac the one output is the Mac's (whatever its sound settings say)
const OUTS =
  platform === 'mac'
    ? ([['off', 'OFF'], ['speaker', 'THIS MAC']] as const)
    : ([['off', 'OFF'], ['speaker', 'SPEAKER'], ['headphones', 'HEADPHONES']] as const);
const OUT_STATES: Record<string, string> = {
  off: "THE RODEO'S OUTPUTS ONLY",
  speaker: platform === 'mac' ? "THE RODEO'S SOUND IS PLAYING ON THIS MAC" : "THE RODEO'S SOUND IS PLAYING ON THE PHONE'S SPEAKER",
  headphones: "THE RODEO'S SOUND IS PLAYING ON YOUR HEADPHONES",
  'no-audio': "NO SOUND FROM THE RODEO: IS ITS USB CABLE IN?",
  'no-headphones': 'NO HEADPHONES: CONNECT BLUETOOTH ONES (THE RODEO HAS THE PORT)',
  'no-speaker': "THE SPEAKER ISN'T AVAILABLE RIGHT NOW",
  'no-mac-input': 'SET THE MAC\'S SOUND INPUT TO "RODEO AUDIO" (SYSTEM SETTINGS → SOUND → INPUT), THEN TRY AGAIN',
  'no-mic': 'ALLOW THE MICROPHONE IN SETTINGS: IOS COUNTS THE RODEO AS ONE',
  unsupported: 'NOT ON THIS PHONE YET',
};

// The Main page's OUTPUT in the app: the Rodeo's sound out of the phone too, its
// speaker or headphones (the Pi screen has HDMI in this place)
function PhoneOut({ m }: { m: Model }) {
  return (
    <View style={{ marginTop: 14, minHeight: 96 }}>
      <View style={styles.row}>
        {OUTS.map(([mode, label]) => {
          const on = m.out.mode === mode;
          return (
            <Pressable
              key={mode}
              onPress={() => void setPhoneOut(mode)}
              style={[styles.patBtn, { paddingVertical: 14, borderColor: on ? MAIN_COLOR : FAINT, backgroundColor: on ? tint(MAIN_COLOR, 0.15) : 'transparent' }]}
            >
              <Text style={[styles.tabText, { color: on ? MAIN_COLOR : INK }]}>{label}</Text>
            </Pressable>
          );
        })}
      </View>
      <Text style={[styles.small, { marginTop: 10, color: m.out.state === m.out.mode ? DIM : MAIN_COLOR }]}>
        {OUT_STATES[m.out.state.split(':')[0]] ?? m.out.state.toUpperCase()}
      </Text>
      {m.out.state.includes(':') && (
        <Text style={[styles.small, { color: FAINT }]}>{m.out.state.split(':').slice(1).join(':').toUpperCase()}</Text>
      )}
    </View>
  );
}

function Patterns({ m }: { m: Model }) {
  const t = m.track;
  const color = trackColor(t);
  return (
    <View style={{ marginTop: 10 }}>
      <View style={styles.row}>
        <Text style={[styles.small, { width: 44 }]}>PAT</Text>
        {Array.from({ length: PATTERNS }, (_, n) => {
          const on = m.pat[t] === n, queued = m.next[t] === n;
          return (
            <Pressable
              key={n}
              onPress={() => gb.selectPattern(t, n)}
              style={[styles.patBtn, { borderColor: on ? color : queued ? tint(color, 0.6) : FAINT, borderStyle: queued ? 'dashed' : 'solid', backgroundColor: on ? tint(color, 0.2) : 'transparent' }]}
            >
              <Text style={[styles.tabText, { color: on ? color : INK }]}>{'ABCDEFGH'[n]}</Text>
            </Pressable>
          );
        })}
      </View>
    </View>
  );
}

const styles = StyleSheet.create({
  root: { flex: 1, backgroundColor: BG, userSelect: 'none' },
  fill: { flex: 1, backgroundColor: BG },
  row: { flexDirection: 'row', alignItems: 'center' },
  top: { paddingBottom: 8, borderBottomWidth: 1, borderBottomColor: FAINT },
  light: { width: 9, height: 9, borderRadius: 4.5, marginLeft: 10, shadowRadius: 5, shadowOffset: { width: 0, height: 0 } },
  brand: { fontFamily: MONO, color: INK, fontSize: 15, letterSpacing: 3, fontWeight: '600' },
  small: { fontFamily: MONO, color: DIM, fontSize: 10, letterSpacing: 1.5, marginTop: 2 },
  tempo: { fontFamily: MONO, color: INK, fontSize: 26, fontWeight: '600', textAlign: 'right' },
  transport: { width: 46, height: 46, borderRadius: 23, borderWidth: 1.5, alignItems: 'center', justifyContent: 'center', marginLeft: 10 },
  transportText: { fontSize: 18, fontFamily: MONO },
  tab: { flex: 1, alignItems: 'center', justifyContent: 'center', borderWidth: 1, borderRadius: 6, paddingVertical: 10, paddingHorizontal: 2, marginRight: 4, overflow: 'hidden' },
  tabText: { fontFamily: MONO, fontSize: 12, letterSpacing: 1.2, fontWeight: '600' },
  meter: { alignSelf: 'stretch', height: 12, marginTop: 6, marginHorizontal: 4 },
  meterLine: { position: 'absolute', left: 0, top: 5, height: 2, width: '100%' },
  meterPot: { position: 'absolute', top: 0, width: 4, height: 12, marginLeft: -2 },
  meterSound: { position: 'absolute', left: 0, top: 9, height: 3 },
  page: { paddingHorizontal: 8, paddingVertical: 6, borderBottomWidth: 2, marginRight: 2 },
  pageText: { fontFamily: MONO, fontSize: 12, letterSpacing: 1.5 },
  patBtn: { flex: 1, borderWidth: 1, borderRadius: 4, paddingVertical: 8, alignItems: 'center', marginRight: 4 },
});
