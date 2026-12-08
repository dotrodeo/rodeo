// In a browser: Web MIDI with SysEx (Chrome; Safari has none). The same surface as
// the native module, so the app runs on a computer against a real Rodeo too.
import { NativeModule, registerWebModule } from 'expo';

import type { RodeoMidiEvents } from './RodeoMidi.types';

type Port = { name?: string | null; state?: string; id: string };
type Input = Port & { onmidimessage: ((e: { data: Uint8Array }) => void) | null };
type Output = Port & { send(data: number[]): void };
type Access = {
  inputs: Map<string, Input>;
  outputs: Map<string, Output>;
  onstatechange: (() => void) | null;
};

function base64(bytes: Uint8Array): string {
  let s = '';
  for (const b of bytes) s += String.fromCharCode(b);
  return btoa(s);
}

class RodeoMidiWeb extends NativeModule<RodeoMidiEvents> {
  private access: Access | null = null;
  private input: Input | null = null;
  private output: Output | null = null;

  private async open(): Promise<Access | null> {
    if (this.access) return this.access;
    const nav = globalThis.navigator as unknown as { requestMIDIAccess?: (o: { sysex: boolean }) => Promise<Access> };
    if (!nav?.requestMIDIAccess) return null;
    try {
      this.access = await nav.requestMIDIAccess({ sysex: true });
    } catch {
      return null;
    }
    this.access.onstatechange = () => {
      if (this.output && this.output.state === 'disconnected') this.disconnect();
      this.emit('onDevices', {});
    };
    return this.access;
  }

  devices(): string[] {
    return this.access ? [...this.access.outputs.values()].map((o) => o.name ?? '') : [];
  }

  async connect(words: string[]): Promise<string | null> {
    this.disconnect();
    const access = await this.open();
    if (!access) return null;
    const match = (p: Port) =>
      p.state !== 'disconnected' && words.some((w) => (p.name ?? '').toLowerCase().includes(w.toLowerCase()));
    const output = [...access.outputs.values()].find(match);
    const input = [...access.inputs.values()].find(match);
    if (!output || !input) return null;
    this.output = output;
    this.input = input;
    input.onmidimessage = (e) => this.emit('onData', { data: base64(e.data) });
    return output.name ?? '';
  }

  disconnect() {
    if (this.input) this.input.onmidimessage = null;
    this.input = null;
    this.output = null;
  }

  send(bytes: number[]): boolean {
    if (!this.output) return false;
    try {
      this.output.send(bytes);
      return true;
    } catch {
      return false;
    }
  }
}

export default registerWebModule(RodeoMidiWeb, 'RodeoMidi');
