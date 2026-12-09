// The native module (ios/, android/)
import { NativeModule, requireOptionalNativeModule } from 'expo';

import type { RodeoMidiEvents } from './RodeoMidi.types';

export declare class RodeoMidi extends NativeModule<RodeoMidiEvents> {
  /** Every MIDI device's name. */
  devices(): string[];
  /** Opens the first device whose name contains one of `words`, any case: its
   *  name, or null. */
  connect(words: string[]): Promise<string | null>;
  disconnect(): void;
  /** Whole messages. False when nothing is connected or the send failed. */
  send(bytes: number[]): boolean;
  /** iOS only: the Rodeo's sound (its USB audio) out of the phone: 'speaker',
   *  'headphones' or 'off'. Resolves to what's playing now, or why not:
   *  'no-audio', 'no-headphones', 'no-mic'. Missing on Android and the web. */
  /** iOS only: 'mac' when the iPhone app runs on a Mac, else 'ios'. */
  platform?(): 'mac' | 'ios';
  audioOut?(mode: 'off' | 'speaker' | 'headphones'): Promise<string>;
}

// Optional: in Expo Go, or a build made before the module, it's missing, and the
// app runs its demo instead of failing
export default requireOptionalNativeModule<RodeoMidi>('RodeoMidi');
