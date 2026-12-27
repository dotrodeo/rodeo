// The Groovebox and the USB cable: finds the Rodeo through the rodeo-midi module,
// feeds its bytes to the client, and looks again when a device comes or goes.
// While there's no Rodeo, the demo plays.
import { useEffect, useState } from 'react';
import { AppState } from 'react-native';

import RodeoMidi from '../modules/rodeo-midi';
import { runDemo } from './demo';
import { Groovebox, type Model } from './groovebox';

// What the Rodeo calls itself over USB (the screen's link.h looks for the same)
const NAMES = ['Groovebox', 'Rodeo'];
const RETRY_MS = 2000;

const B64 = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';
const B64_INDEX = new Map([...B64].map((c, i) => [c, i]));

export function fromBase64(s: string): number[] {
  const out: number[] = [];
  let bits = 0, n = 0;
  for (const c of s) {
    const v = B64_INDEX.get(c);
    if (v === undefined) continue; // padding
    bits = (bits << 6) | v;
    n += 6;
    if (n >= 8) {
      n -= 8;
      out.push((bits >> n) & 0xff);
    }
  }
  return out;
}

export const groovebox = new Groovebox();

/** Where the app runs: a phone ('ios'), the iPhone app on a Mac ('mac'), or
 *  elsewhere (Android, the web). */
export const platform: 'ios' | 'mac' | 'other' = RodeoMidi?.platform?.() ?? 'other';

/** The Rodeo's sound out of the phone's speaker or headphones, or not (iOS: the
 *  module plays its USB audio input through; elsewhere there's no such thing). */
export async function setPhoneOut(mode: 'off' | 'speaker' | 'headphones') {
  const midi = RodeoMidi;
  groovebox.patch({ out: { mode, state: groovebox.model.out.state } });
  if (!midi?.audioOut) {
    groovebox.patch({ out: { mode, state: mode === 'off' ? 'off' : 'unsupported' } });
    return;
  }
  const state = await midi.audioOut(mode);
  groovebox.patch({ out: { mode, state } });
}

let started = false;

function start() {
  if (started) return;
  started = true;
  let stopDemo: (() => void) | null = runDemo(groovebox);
  let connecting = false;
  let connected = false;

  const demo = (on: boolean) => {
    if (on && !stopDemo) stopDemo = runDemo(groovebox);
    if (!on && stopDemo) {
      stopDemo();
      stopDemo = null;
    }
  };

  const midi = RodeoMidi;
  if (!midi) return; // a build without the module: the demo only

  const look = async () => {
    if (connecting || connected) return;
    connecting = true;
    try {
      const name = await midi.connect(NAMES);
      if (name) {
        connected = true;
        demo(false);
        groovebox.setDevice(name);
        groovebox.client.attach({
          send: (bytes) => {
            const ok = midi.send(bytes);
            if (!ok) lost();
            return ok;
          },
          now: () => Date.now(),
        });
      }
    } finally {
      connecting = false;
    }
  };

  const lost = () => {
    if (!connected) return;
    connected = false;
    midi.disconnect();
    groovebox.client.attach(null);
    groovebox.setDevice(null);
    demo(true);
  };

  midi.addListener('onAudio', (e) => groovebox.patch({ out: { ...groovebox.model.out, state: e.state } }));
  midi.addListener('onData', (e) => groovebox.client.receive(fromBase64(e.data)));
  midi.addListener('onDevices', () => {
    // the Rodeo may have gone: check it still answers to its name
    if (connected && !midi.devices().some((d) => NAMES.some((n) => d.toLowerCase().includes(n.toLowerCase())))) lost();
    void look();
  });
  setInterval(() => void look(), RETRY_MS);
  void look();

  AppState.addEventListener('change', (s) => groovebox.client.setActive(s === 'active'));
}

/** The model, re-rendering on each change. */
export function useGroovebox(): Model {
  const [m, setM] = useState(groovebox.model);
  useEffect(() => {
    start();
    setM(groovebox.model);
    return groovebox.subscribe(setM);
  }, []);
  return m;
}
