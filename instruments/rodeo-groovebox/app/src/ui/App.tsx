// The app's one screen: the groovebox screen's parts, each one touchable.
//   top: what's connected, the tempo, play and record
//   tracks: tap to select, hold to mute; MAIN is the globals' pages
//   pages: the selected track's, each with four knobs (the Rodeo's encoders)
//   patterns: the selected track's eight, and what you can do to one
//   the sequencer: lanes, steps or the piano roll
// Selecting a track or a page selects it on the Rodeo too, as its own panel
// would, so the Pi screen and the encoders follow the phone and the other way round.
import { useKeepAwake } from 'expo-keep-awake';
import { StatusBar } from 'expo-status-bar';
import { Pressable, ScrollView, StyleSheet, Text, View, useWindowDimensions } from 'react-native';
import { SafeAreaProvider, SafeAreaView } from 'react-native-safe-area-context';

import { groovebox as gb, useGroovebox } from '../connection';
import { type Model, PATTERNS, TRACKS, denorm, itemLabel, meterBar, norm, pagesOf, show } from '../groovebox';
import { Knob } from './Knob';
import { Chip, Sequencer } from './Sequencer';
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

  const controls = (w: number) => (
    <View style={{ width: w }}>
      <Tracks m={m} />
      <Pages m={m} width={w} />
      <Patterns m={m} />
    </View>
  );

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
        <Said m={m} />
      </View>
    );
  }
  const w = width - 2 * pad;
  return (
    <ScrollView style={styles.fill} contentContainerStyle={{ padding: pad }}>
      <Top m={m} />
      {controls(w)}
      <Sequencer m={m} gb={gb} width={w} height={Math.max(300, Math.min(height * 0.5, w * 1.1))} />
      <Said m={m} />
    </ScrollView>
  );
}

function Top({ m }: { m: Model }) {
  const status =
    m.status === 'demo' ? 'DEMO · PLUG IN THE RODEO' : m.status === 'ready' ? `LIVE · ${(m.device ?? 'RODEO').toUpperCase()}` : m.status === 'connecting' ? 'CONNECTING' : m.status === 'not-rodeo' ? 'NOT A GROOVEBOX' : 'NO RODEO';
  return (
    <View style={[styles.row, styles.top]}>
      <View style={{ flex: 1 }}>
        <Text style={styles.brand}>RODEO GROOVEBOX</Text>
        <Text style={[styles.small, { color: m.status === 'ready' ? TRACKS[1].color : DIM }]} numberOfLines={1}>
          {status}
        </Text>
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

function Tracks({ m }: { m: Model }) {
  const now = Date.now();
  return (
    <View style={[styles.row, { marginTop: 10 }]}>
      {TRACKS.map((tr, t) => {
        const sel = !m.main && m.track === t;
        const muted = !!(m.mute & (1 << t));
        const hit = m.hits.some((h) => h.t === t && now - h.at < 140);
        return (
          <Pressable
            key={tr.key}
            onPress={() => gb.selectTrack(t)}
            onLongPress={() => gb.setMute(t, !muted)}
            delayLongPress={350}
            style={[styles.tab, { borderColor: sel ? tr.color : FAINT, backgroundColor: sel ? tint(tr.color, 0.12) : 'transparent' }]}
          >
            <View style={[styles.dot, { backgroundColor: hit && !muted ? tr.color : tint(tr.color, muted ? 0.1 : 0.3) }]} />
            <Text adjustsFontSizeToFit numberOfLines={1} style={[styles.tabText, { color: muted ? DIM : tr.color, textDecorationLine: muted ? 'line-through' : 'none' }]}>
              {tr.name}
            </Text>
          </Pressable>
        );
      })}
      <Pressable
        onPress={() => gb.selectMain()}
        style={[styles.tab, { flex: 0.8, borderColor: m.main ? MAIN_COLOR : FAINT, backgroundColor: m.main ? tint(MAIN_COLOR, 0.12) : 'transparent' }]}
      >
        <Text style={[styles.tabText, { color: MAIN_COLOR }]}>MAIN</Text>
      </Pressable>
    </View>
  );
}

function Pages({ m, width }: { m: Model; width: number }) {
  const t = m.main ? -1 : m.track;
  const color = trackColor(t);
  const pages = pagesOf(t);
  const pg = Math.min(m.page, pages.length - 1);
  const page = pages[pg];
  const size = Math.min(92, (width - 4 * 16) / 4);
  return (
    <View style={{ marginTop: 10 }}>
      <ScrollView horizontal showsHorizontalScrollIndicator={false} contentContainerStyle={styles.row}>
        {pages.map((p, i) => (
          <Pressable key={p.title} onPress={() => gb.selectPage(i)} hitSlop={4} style={[styles.page, { borderBottomColor: i === pg ? color : 'transparent' }]}>
            <Text style={[styles.pageText, { color: i === pg ? color : DIM }]}>{p.title}</Text>
          </Pressable>
        ))}
      </ScrollView>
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
    </View>
  );
}

function Patterns({ m }: { m: Model }) {
  const t = m.track;
  const bar = meterBar(m.values.meter ?? 0); // LEN steps a bar of the time signature, by ones under a bar
  const color = trackColor(t);
  const p = m.patterns[t];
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
      <View style={[styles.row, { marginTop: 8, flexWrap: 'wrap' }]}>
        <Text style={[styles.small, { width: 38 }]}>EDIT</Text>
        <Chip text="◀" color={color} onPress={() => gb.patternOp(t, 2)} />
        <Chip text="▶" color={color} onPress={() => gb.patternOp(t, 3)} />
        <Chip text="LEN−" color={color} onPress={() => p && gb.patternOp(t, 4, Math.max(1, p.len - (p.len > bar ? bar : 1)))} />
        <Chip text={`${p?.len ?? 16}`} color={color} on onPress={() => {}} />
        <Chip text="LEN+" color={color} onPress={() => p && gb.patternOp(t, 4, Math.min(64, p.len + (p.len >= bar ? bar : 1)))} />
        <Chip text="HOLD: CLEAR" color={color} onPress={() => {}} onLongPress={() => gb.patternOp(t, 0)} />
      </View>
    </View>
  );
}

function Said({ m }: { m: Model }) {
  if (!m.said) return null;
  return <Text style={[styles.small, { marginTop: 8 }]} numberOfLines={1}>{m.said.toUpperCase()}</Text>;
}

const styles = StyleSheet.create({
  root: { flex: 1, backgroundColor: BG, userSelect: 'none' },
  fill: { flex: 1, backgroundColor: BG },
  row: { flexDirection: 'row', alignItems: 'center' },
  top: { paddingBottom: 8, borderBottomWidth: 1, borderBottomColor: FAINT },
  brand: { fontFamily: MONO, color: INK, fontSize: 15, letterSpacing: 3, fontWeight: '600' },
  small: { fontFamily: MONO, color: DIM, fontSize: 10, letterSpacing: 1.5, marginTop: 2 },
  tempo: { fontFamily: MONO, color: INK, fontSize: 26, fontWeight: '600', textAlign: 'right' },
  transport: { width: 46, height: 46, borderRadius: 23, borderWidth: 1.5, alignItems: 'center', justifyContent: 'center', marginLeft: 10 },
  transportText: { fontSize: 18, fontFamily: MONO },
  tab: { flex: 1, flexDirection: 'row', alignItems: 'center', justifyContent: 'center', borderWidth: 1, borderRadius: 6, paddingVertical: 10, paddingHorizontal: 2, marginRight: 4, overflow: 'hidden' },
  tabText: { fontFamily: MONO, fontSize: 12, letterSpacing: 1.2, fontWeight: '600' },
  dot: { width: 6, height: 6, borderRadius: 3, marginRight: 5 },
  page: { paddingHorizontal: 8, paddingVertical: 6, borderBottomWidth: 2, marginRight: 2 },
  pageText: { fontFamily: MONO, fontSize: 12, letterSpacing: 1.5 },
  patBtn: { flex: 1, borderWidth: 1, borderRadius: 4, paddingVertical: 8, alignItems: 'center', marginRight: 4 },
});
