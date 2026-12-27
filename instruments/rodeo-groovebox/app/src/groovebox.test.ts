// The app's reading of rodeo-groovebox, against a fake Rodeo: the step encoding
// the firmware's set step (21) decodes, the pages, and the model the stream
// builds. `npm test`; no phone, no React Native.
import assert from 'node:assert/strict';
import { test } from 'node:test';

import { HEADER, RodeoClient, VERSION } from '@dotrodeo/rodeo-host';

import {
  Cmd,
  Groovebox,
  STRIPS,
  denorm,
  emptyStep,
  gateText,
  meterNorm,
  norm,
  pagesOf,
  parsePattern,
  rollRange,
  setStepPayload,
  show,
  stepNotes,
  stripMuted,
  toggleLane,
  toggleNote,
  trackStep,
} from './groovebox.ts';

const reply = (cmd: number, body: unknown) => [
  ...HEADER, VERSION, cmd, ...[...JSON.stringify(body)].map((c) => c.charCodeAt(0)), 0xf7,
];

test('set step: a plain step, as the protocol test sends it', () => {
  const s = { ...emptyStep(), note: 67, vel: 99, gate: 5, flags: 1 };
  assert.deepEqual(setStepPayload(2, 7, 3, s), [2, 7, 3, 67, 0, 99, 5, 1, 0]);
});

test('set step: drum lanes past seven bits, lane velocities and gates, a long gate', () => {
  const s = { ...emptyStep(), note: 255, gate: 300 };
  s.vels[0] = 127;
  s.gates[7] = 200;
  const d = setStepPayload(0, 1, 0, s);
  // the firmware's reading (remote.cpp): note = d3 | d4 << 7; vels at 8; gate high at 16
  assert.equal(d[3] | (d[4] << 7), 255);
  assert.equal(d[8], 127);
  assert.equal(d[6] | (d[16] << 7), 300);
  assert.equal(d[17 + 14] | (d[18 + 14] << 7), 200); // lane 7's gate
  assert.equal(d.length, 17 + 16);
  assert.ok(d.every((b) => b >= 0 && b < 128));
});

test('set step: chord notes and their velocities', () => {
  const s = { ...emptyStep(), note: 60, more: [64, 67] as [number, number], vels: [90, 80, 70, 0, 0, 0, 0, 0] };
  const d = setStepPayload(3, 0, 5, s);
  assert.deepEqual(d.slice(8, 13), [64, 67, 90, 80, 70]);
  assert.equal(d[13], 0); // the gate's high bits, where the firmware reads them
  assert.equal(d.length, 14 + 6);
});

test('patterns parse every shape of step', () => {
  const p = parsePattern({ t: 3, n: 2, rev: 4, len: 8, s: [[60, 100, 4, 0, 64, 67, 90, 0, 0, 0, 0, 0], [0], [62, 90, 8, 1]] });
  assert.equal(p.s.length, 64);
  assert.deepEqual(p.s[0].more, [64, 67]);
  assert.equal(p.s[0].vels[0], 90);
  assert.equal(p.s[1].note, 0);
  assert.equal(p.s[2].flags, 1);
  const d = parsePattern({ t: 0, n: 0, s: [[5, 100, 4, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16]] });
  assert.equal(d.s[0].vels[7], 8);
  assert.equal(d.s[0].gates[0], 9);
});

test('touch edits: lanes toggle, a mono note replaces, chords hold three', () => {
  assert.equal(toggleLane(toggleLane(emptyStep(), 2), 0).note, 5);
  assert.equal(toggleNote(1, { ...emptyStep(), note: 40 }, 43).note, 43);
  assert.equal(toggleNote(1, { ...emptyStep(), note: 40 }, 40).note, 0);
  let c = emptyStep();
  for (const n of [67, 60, 64]) c = toggleNote(3, c, n);
  assert.deepEqual([c.note, ...c.more], [60, 64, 67]);
  c = toggleNote(3, c, 64);
  assert.deepEqual([c.note, ...c.more], [60, 67, 0]);
});

test('pages: as the screen lays them out', () => {
  assert.deepEqual(pagesOf(0).map((p) => p.title), ['KIT', 'FILTER', 'FILTER ENV', 'LFO', 'FX', 'MIX']);
  assert.equal(pagesOf(1).length, 9);
  assert.equal(pagesOf(1)[4].title, 'OSC 2');
  assert.deepEqual(pagesOf(1)[4].items.map((i) => i.label), ['SHAPE', 'PITCH', 'FINE', 'LEVEL']);
  assert.deepEqual(pagesOf(2)[2].items.map((i) => i.label), ['ATTACK', 'DECAY', 'SUSTAIN', 'RELEASE']);
  // the chords have no OSC 2: their pages after OSC shift down one, as the firmware's page numbers do
  assert.deepEqual(pagesOf(3).map((p) => p.title), ['ENVELOPE', 'FILTER', 'FILTER ENV', 'OSC', 'ARP', 'LFO', 'FX', 'MIX']);
  assert.equal(pagesOf(3)[3].items[3].key, 'chords.chord');
  assert.equal(pagesOf(1)[8].items[3].key, 'fxtime');
  assert.deepEqual(pagesOf(-1).map((p) => p.items.map((i) => i.label)), [
    ['TEMPO', 'SWING', 'METER', 'BARS'],
    ['MASTER', 'SEND FX', 'SYNC', 'MIDI OUT'],
    ['PHONE'],
  ]);
});

test('values: log times round trip, per mille shows as percent, LFO divisions', () => {
  const attack = { min: 1, max: 4000 };
  for (const v of [1, 10, 300, 4000]) assert.equal(denorm('bass.attack', attack, norm('bass.attack', attack, v)), v);
  assert.equal(show('bass.cutoff', { min: 0, max: 1000, unit: '‰' }, 655, {}, [], ''), '66');
  assert.equal(show('bass.lforate', { min: 0, max: 1000 }, 500, { tempo: 120 }, [], ''), '1/4');
  assert.equal(show('bass.pan', { min: -100, max: 100 }, -20, {}, [], ''), 'L20');
  assert.equal(show('bass.osc2pitch', { min: -24, max: 24 }, 7, {}, [], ''), '+7 ST');
  const fd = { min: 1, max: 4000 };
  assert.equal(denorm('lead.fdecay', fd, norm('lead.fdecay', fd, 250)), 250);
});

test('the model: hello, state, patterns asked for and read, clock moves the playhead', () => {
  const sent: number[][] = [];
  const client = new RodeoClient();
  const gb = new Groovebox(client, () => 0);
  client.attach({ send: (b) => (sent.push(b), true), now: () => 0 });
  client.receive(reply(0x41, { fw: 'rodeo-groovebox', proto: 3, params: [{ id: 0, key: 'tempo', min: 40, max: 240, def: 120 }] }));
  assert.ok(sent.some((m) => m[5] === Cmd.kits));
  client.receive(reply(0x42, { p: { tempo: 128, track: 2, page: 1 }, play: 1, pat: [0, 1, 2, 3], rev: [1, 1, 1, 1], from: [0, 0, 0, 0], mute: 4 }));
  assert.equal(gb.model.track, 2);
  assert.equal(gb.model.mute, 4);
  const asked = sent.filter((m) => m[5] === Cmd.pattern).map((m) => [m[6], m[7]]);
  assert.deepEqual(asked, [[0, 0], [1, 1], [2, 2], [3, 3]]);
  client.receive(reply(0x60, { t: 1, n: 1, rev: 1, len: 4, s: [[36, 100, 4, 0]] }));
  assert.equal(gb.model.patterns[1]?.s[0].note, 36);
  client.receive([0xfa, ...Array(6 * 5 + 1).fill(0xf8)]); // Start, then five steps and a pulse
  assert.equal(gb.model.step, 5);
  assert.equal(trackStep(gb.model, 1), 1); // 5 % 4
  // an unchanged revision asks for nothing more (the three not yet read are
  // asked for again on a timer, not on every state)
  sent.length = 0;
  client.receive(reply(0x42, { p: { tempo: 128 }, play: 1, pat: [0, 1, 2, 3], rev: [1, 1, 1, 1], from: [0, 0, 0, 0] }));
  assert.deepEqual(sent.filter((m) => m[5] === Cmd.pattern), []);
  // a note added on the panel: the revision moves, the pattern is asked for and redrawn
  client.receive(reply(0x42, { p: { tempo: 128 }, play: 1, pat: [0, 1, 2, 3], rev: [1, 2, 1, 1], from: [0, 0, 0, 0] }));
  assert.deepEqual(sent.filter((m) => m[5] === Cmd.pattern).map((m) => m[6]), [1]);
  client.receive(reply(0x60, { t: 1, n: 1, rev: 2, len: 4, s: [[36, 100, 4, 0], [43, 100, 4, 0]] }));
  assert.equal(gb.model.patterns[1]?.s[1].note, 43);
  client.dispose();
});

test('the mixer: its place, the strips, their mutes and the meters', () => {
  const sent: number[][] = [];
  const client = new RodeoClient();
  let now = 0;
  const gb = new Groovebox(client, () => now);
  client.attach({ send: (b) => (sent.push(b), true), now: () => now });
  const params = [
    { id: 171, key: 'main', min: 0, max: 2, def: 0 },
    { id: 180, key: 'in1.level', min: 0, max: 1000, def: 0 },
    { id: 183, key: 'in1.mute', min: 0, max: 1, def: 0 },
  ];
  client.receive(reply(0x41, { fw: 'rodeo-groovebox', proto: 3, params }));
  client.receive(reply(0x42, { p: { main: 2, 'in1.level': 500, 'in1.mute': 1 }, mute: 2 }));
  assert.ok(gb.hasMixer && gb.model.mixer && !gb.model.main);
  assert.deepEqual(STRIPS.map((s) => s.name), ['IN 1', 'IN 2', 'IN 3', 'IN 4', 'DRUMS', 'BASS', 'LEAD', 'CHORDS', 'MASTER']);
  assert.deepEqual(STRIPS.map((s) => stripMuted(gb.model, s)), [true, false, false, false, false, true, false, false, false]);
  sent.length = 0;
  gb.setStripMute(STRIPS[0], false); // an input's is a parameter
  gb.setStripMute(STRIPS[6], true); // a track's the sequencer's
  assert.equal(gb.model.values['in1.mute'], 0);
  assert.ok(sent.some((m) => m[5] === Cmd.mute && m[6] === 2 && m[7] === 1));
  now = 1000;
  gb.askMeters();
  assert.ok(sent.some((m) => m[5] === Cmd.meters));
  client.receive(reply(0x6b, { in: [500, 0, 0, 0], tr: [0, 250, 0, 0], out: [600, 590] }));
  assert.deepEqual(gb.model.meters, [0.5, 0, 0, 0, 0, 0.25, 0, 0, 0.6, 0.59]);
  now = 1500; // half a second on, nothing in: 12 dB down
  client.receive(reply(0x6b, { in: [0, 0, 0, 0], tr: [0, 0, 0, 0], out: [0, 0] }));
  assert.ok(Math.abs(gb.model.meters[0] - 0.1255) < 0.001);
  assert.equal(meterNorm(1), 1);
  assert.equal(meterNorm(0), 0);
  client.receive(reply(0x42, { p: { main: 1 } }));
  assert.ok(gb.model.main && !gb.model.mixer);
  client.dispose();
});

test('a pattern reply that never comes is asked for again', async () => {
  const sent: number[][] = [];
  const client = new RodeoClient();
  const gb = new Groovebox(client, () => 0);
  client.attach({ send: (b) => (sent.push(b), true), now: () => 0 });
  client.receive(reply(0x41, { fw: 'rodeo-groovebox', proto: 3, params: [] }));
  client.receive(reply(0x42, { p: {}, pat: [0, 0, 0, 0], rev: [3, 3, 3, 3] }));
  for (let t = 0; t < 4; t++) client.receive(reply(0x60, { t, n: 0, rev: 3, len: 4, s: [] }));
  sent.length = 0;
  client.receive(reply(0x42, { p: {}, pat: [0, 0, 0, 0], rev: [3, 4, 3, 3] })); // its reply lost
  await new Promise((r) => setTimeout(r, 500));
  assert.deepEqual(sent.filter((m) => m[5] === Cmd.pattern).map((m) => m[6]), [1, 1]);
  client.receive(reply(0x60, { t: 1, n: 0, rev: 4, len: 4, s: [[50, 100, 4, 0]] }));
  sent.length = 0;
  await new Promise((r) => setTimeout(r, 500));
  assert.deepEqual(sent.filter((m) => m[5] === Cmd.pattern), []); // read: no more asking
  assert.equal(gb.model.patterns[1]?.s[0].note, 50);
  client.dispose();
});

test('the roll: the notes showing and the cursor, an octave at least, 31 rows at most', () => {
  const p = parsePattern({ t: 1, n: 0, len: 16, s: [[40], [], [], [], [47]] });
  assert.deepEqual(rollRange(1, p, 0, 16, null), [37, 49]); // 38..49, then grown to an octave
  assert.deepEqual(rollRange(1, p, 0, 16, 72), [57, 87]); // the cursor's far: 31 rows around it
  assert.deepEqual(rollRange(0, p, 0, 16, 60), [0, 7]);
  assert.equal(gateText(12), '1.5 ST');
  assert.equal(gateText(256), '2 BARS');
  // an arpeggiating bass holds three notes, a plain one replaces
  assert.deepEqual(stepNotes(1, toggleNote(1, { ...emptyStep(), note: 40 }, 43, true)), [40, 43]);
});
