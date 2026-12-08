// The screen's look (screen-web/index.html's palette): line art on black, one
// pastel per track, a large uppercase monospace.
import { Platform } from 'react-native';

import { TRACKS } from '../groovebox';

export const BG = '#000000';
export const INK = '#e9e6f2';
export const DIM = '#5d5a6c';
export const FAINT = '#2a2833';
export const MAIN_COLOR = '#f3e6a6'; // the Main page: a pastel of its own

export const MONO = Platform.select({ ios: 'Menlo', android: 'monospace', default: 'ui-monospace, Menlo, monospace' });

export const trackColor = (t: number) => (t < 0 ? MAIN_COLOR : TRACKS[t].color);

/** A track's colour at an opacity, as #rrggbbaa. */
export const tint = (color: string, a: number) =>
  color + Math.round(Math.max(0, Math.min(1, a)) * 255).toString(16).padStart(2, '0');

const NOTE_NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
export const noteName = (n: number) => `${NOTE_NAMES[n % 12]}${Math.floor(n / 12) - 1}`;
