// The world: the Pi screen's picture of the music (screen-web/index.html's
// drawWorld(), screen/src/main.cpp's DrawWorld()), moving with the notes.
//   drums: a cluster of shapes, the kick a ring out of the circle, the snare a
//     turning triangle, the hats sparks
//   bass: hills rising out of the contours, where the note is
//   lead: a swimmer, its height the note, a ripple at each one
//   chords: the moon and its halo, the stars twinkling with them
// Drawn in the Pi's own 820 x 360 and scaled to fit; in the piano roll it gives
// up height, squashed rather than cropped, as the Pi's does.
import { useEffect, useRef, useState } from 'react';
import { View } from 'react-native';
import Svg, { Circle, G, Path, Rect } from 'react-native-svg';

import type { Model } from '../groovebox';
import { BG, trackColor, tint } from './theme';

const W = 820, H = 360;
const FPS = 40;

type Ring = { x: number; y: number; r: number; v: number; life: number; max: number; t: number; kind: 'circle' | 'tri' | 'ripple'; a?: number };
type Spark = { x: number; y: number; life: number; max: number; r: number };
type Hill = { x: number; h: number; w: number };

const CLUSTER = [
  { kind: 'circle', x: 150, y: 124, r: 58, spin: 0 },
  { kind: 'square', x: 260, y: 204, r: 34, spin: 0.3 },
  { kind: 'tri', x: 280, y: 72, r: 46, spin: -0.2 },
  { kind: 'bars', x: 70, y: 234, r: 30, spin: 0.1 },
  { kind: 'dot', x: 210, y: 54, r: 14, spin: 0 },
] as const;

class Scene {
  clock = 0;
  energy = [0, 0, 0, 0];
  rings: Ring[] = [];
  sparks: Spark[] = [];
  hills: Hill[] = [];
  punch = 0;
  turn = 0;
  halo = 0;
  swim = { x: 480, y: 124, ty: 124, trail: [] as { x: number; y: number }[] };
  stars = Array.from({ length: 110 }, () => ({ x: (Math.random() * 2.2 - 0.6) * W, y: Math.random() * H * 0.55, p: Math.random() * 6.28, s: 0.5 + Math.random() * 1.3 }));

  hit(t: number, note: number, vel: number) {
    this.energy[t] = Math.min(1.3, this.energy[t] + 0.45 + 0.6 * vel);
    if (t === 0) {
      const lane = note - 36;
      if (lane === 0) {
        this.rings.push({ x: 150, y: 124, r: 60, v: 260 + 160 * vel, life: 0, max: 1.1, t: 0, kind: 'circle' });
        this.punch = 1;
      } else if (lane === 1) {
        this.rings.push({ x: 280, y: 72, r: 46, v: 80, life: 0, max: 0.6, t: 0, kind: 'tri', a: this.turn });
        this.turn += 0.7;
      } else {
        for (let n = 0; n < (lane === 3 ? 7 : 3); n++)
          this.sparks.push({ x: 50 + Math.random() * 300, y: 24 + Math.random() * 250, life: 0, max: 0.35 + Math.random() * 0.3, r: 5 + Math.random() * 9 });
      }
    } else if (t === 1) {
      const f = Math.max(0, Math.min(1, (note - 28) / 24));
      this.hills.push({ x: 80 + f * (W - 160), h: 40 + 50 * vel, w: 70 + 40 * vel });
    } else if (t === 2) {
      const f = Math.max(0, Math.min(1, (note - 60) / 24));
      this.swim.ty = H * (0.78 - 0.6 * f);
      this.rings.push({ x: this.swim.x, y: this.swim.y, r: 6, v: 90, life: 0, max: 1.2, t: 2, kind: 'ripple' });
    } else {
      this.halo = 1;
    }
  }

  step(dt: number) {
    this.clock += dt;
    for (let t = 0; t < 4; t++) this.energy[t] *= Math.pow(0.08, dt);
    this.punch *= Math.pow(0.02, dt);
    this.halo *= Math.pow(0.15, dt);
    for (const h of this.hills) h.h *= Math.pow(0.35, dt);
    this.hills = this.hills.filter((h) => h.h > 1);
    this.rings = this.rings.filter((r) => (r.life += dt) < r.max);
    this.sparks = this.sparks.filter((s) => (s.life += dt) < s.max);
    const s = this.swim;
    const tx = W * (0.45 + 0.2 * Math.sin(this.clock * 0.9));
    s.x += (tx - s.x) * Math.min(1, dt * 3);
    s.y += (s.ty - s.y) * Math.min(1, dt * 4);
    s.trail.unshift({ x: s.x, y: s.y + Math.sin(this.clock * 7) * 3 });
    if (s.trail.length > 40) s.trail.pop();
  }
}

const poly = (cx: number, cy: number, r: number, n: number, a: number) => {
  let d = '';
  for (let k = 0; k <= n; k++) {
    const ang = a + (k * Math.PI * 2) / n;
    d += `${k ? 'L' : 'M'}${(cx + Math.cos(ang) * r).toFixed(1)} ${(cy + Math.sin(ang) * r).toFixed(1)}`;
  }
  return d + 'Z';
};

export function World({ m, width, height }: { m: Model; width: number; height: number }) {
  const scene = useRef(new Scene()).current;
  const seen = useRef(new WeakSet<object>()).current;
  const [, tick] = useState(0);
  const squash = useRef(1);

  // the notes played since the last look
  for (const h of m.hits) {
    if (!seen.has(h)) {
      seen.add(h);
      if (Date.now() - h.at < 300) scene.hit(h.t, h.note, h.vel / 127);
    }
  }

  useEffect(() => {
    let last = Date.now();
    const id = setInterval(() => {
      const now = Date.now();
      const dt = Math.min(0.1, (now - last) / 1000);
      last = now;
      scene.step(dt);
      squash.current += ((m.view === 1 ? 0.5 : 1) - squash.current) * Math.min(1, dt * 6);
      tick((n) => (n + 1) % 1e6);
    }, 1000 / FPS);
    return () => clearInterval(id);
  }, [scene, m.view]);

  const c = [0, 1, 2, 3].map(trackColor);
  const t = (k: number, a: number) => tint(c[k], a);
  const e = scene.energy.map((x) => Math.min(1, x));
  const clock = scene.clock;
  const h = height * squash.current;
  // a wider window shows more of the world at its sides, not a stretched one
  const VW = Math.max(W, (H * width) / height), X0 = (W - VW) / 2;

  // contours: six lines of hills, the bass's rising out of them
  const contours = [];
  for (let k = 5; k >= 0; k--) {
    let d = '';
    for (let x = Math.floor(X0 / 10) * 10; x <= W - X0 + 10; x += 10) {
      let hh = 14 + 8 * Math.sin((x + 40) * 0.012 + clock * 0.4) + 6 * Math.sin((x + 40) * 0.031 - clock * 0.25);
      for (const hl of scene.hills) hh += hl.h * Math.exp(-Math.pow((x - hl.x) / hl.w, 2));
      const y = H - 8 - Math.max(0, hh - k * 11) * (1 - k * 0.06) - k * 3;
      d += `${d ? 'L' : 'M'}${x} ${y.toFixed(1)}`;
    }
    contours.push(<Path key={`c${k}`} d={d} stroke={t(1, 0.9 - k * 0.14)} strokeWidth={k === 0 ? 3 : 2} fill="none" />);
  }

  // the moon, its halo of arcs
  const moon = [];
  const mx = 660, my = 140, mr = 50;
  for (let k = 0; k < 4; k++) {
    const rr = mr + 16 + k * 13 + scene.halo * 14 * (k + 1) * 0.5;
    const gap = 0.6 + k * 0.25, rot = clock * 0.05 * (k % 2 ? -1 : 1);
    const a0 = -Math.PI / 2 + gap + rot, a1 = Math.PI * 1.5 - gap + rot;
    const large = a1 - a0 > Math.PI ? 1 : 0;
    moon.push(
      <Path key={`h${k}`} d={`M${mx + rr * Math.cos(a0)} ${my + rr * Math.sin(a0)} A${rr} ${rr} 0 ${large} 1 ${mx + rr * Math.cos(a1)} ${my + rr * Math.sin(a1)}`}
        stroke={t(3, 0.55 - k * 0.11 + scene.halo * 0.3)} strokeWidth={2} fill="none" />,
    );
  }

  // the drums' cluster, a shadow under each shape
  const cluster = [];
  for (const s of CLUSTER) {
    const r = s.r * (1 + 0.12 * scene.punch);
    const a = s.spin * clock + (s.kind === 'tri' ? scene.turn * 0.4 : 0);
    for (const [off, alpha] of [[5, 0.25], [0, 0.9]] as const) {
      const x = s.x + off, y = s.y - off;
      const color = t(0, alpha * (0.6 + 0.4 * e[0]));
      const sw = off ? 1.5 : 2.5;
      const key = `${s.kind}${off}`;
      if (s.kind === 'circle' || s.kind === 'dot') cluster.push(<Circle key={key} cx={x} cy={y} r={r} stroke={color} strokeWidth={sw} fill="none" />);
      else if (s.kind === 'square') cluster.push(<Path key={key} d={poly(x, y, r * 1.2, 4, a + Math.PI / 4)} stroke={color} strokeWidth={sw} fill="none" />);
      else if (s.kind === 'tri') cluster.push(<Path key={key} d={poly(x, y, r * 1.2, 3, a - Math.PI / 2)} stroke={color} strokeWidth={sw} fill="none" />);
      else
        for (let k = 0; k < 3; k++)
          cluster.push(<Rect key={`${key}${k}`} x={x - r} y={y - r * 0.7 + k * r * 0.6} width={r * 2} height={r * 0.32} stroke={color} strokeWidth={sw} fill="none" />);
    }
  }
  const sparks = scene.sparks.map((sp, i) => {
    const a = 1 - sp.life / sp.max, r = sp.r * (0.6 + (0.6 * sp.life) / sp.max);
    let d = '';
    for (let k = 0; k < 4; k++) {
      const ang = (k * Math.PI) / 4;
      d += `M${sp.x - Math.cos(ang) * r} ${sp.y - Math.sin(ang) * r}L${sp.x + Math.cos(ang) * r} ${sp.y + Math.sin(ang) * r}`;
    }
    return <Path key={`s${i}`} d={d} stroke={t(0, a)} strokeWidth={1.5} />;
  });
  const rings = scene.rings.map((r, i) => {
    const f = r.life / r.max, a = (1 - f) * (1 - f), rad = r.r + r.v * r.life;
    return r.kind === 'tri' ? (
      <Path key={`r${i}`} d={poly(r.x, r.y, rad * 1.2, 3, (r.a ?? 0) - Math.PI / 2 + f * 1.2)} stroke={t(r.t, a * 0.9)} strokeWidth={2} fill="none" />
    ) : (
      <Circle key={`r${i}`} cx={r.x} cy={r.y} r={rad} stroke={t(r.t, a * 0.9)} strokeWidth={2} fill="none" />
    );
  });
  const trail = [];
  const tr = scene.swim.trail;
  for (let k = tr.length - 1; k >= 0; k -= 3) {
    const f = 1 - k / tr.length;
    trail.push(<Circle key={`w${k}`} cx={tr[k].x} cy={tr[k].y} r={2 + 11 * f * f} stroke={t(2, 0.15 + 0.75 * f)} strokeWidth={2} fill="none" />);
  }
  const head = tr[0];

  return (
    <View style={{ width, height: h, overflow: 'hidden' }}>
      <Svg style={{ overflow: "hidden" }} width={width} height={h} viewBox={`${X0} 0 ${VW} ${H}`} preserveAspectRatio="none">
        <G>
          {scene.stars.map((s, i) => (
            <Rect key={`st${i}`} x={s.x} y={s.y} width={2} height={2}
              fill={t(3, (0.35 + 0.35 * Math.sin(clock * s.s + s.p) + 0.3 * e[3]) * 0.7)} />
          ))}
          {moon}
          <Circle cx={mx} cy={my} r={mr} fill={t(3, 0.85 + 0.15 * e[3])} />
          <Circle cx={mx - 26 - 6 * Math.sin(clock * 0.3)} cy={my - 6} r={mr * 0.92} fill={BG} />
          {contours}
          {cluster}
          {sparks}
          {rings}
          {trail}
          {head && <Circle cx={head.x} cy={head.y} r={5 + 3 * e[2]} fill={t(2, 0.9)} />}
        </G>
      </Svg>
    </View>
  );
}
