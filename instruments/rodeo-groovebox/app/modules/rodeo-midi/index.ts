// The Rodeo's USB MIDI port, both ways: CoreMIDI on iOS, android.media.midi on
// Android, Web MIDI in a browser. Bytes only; the protocol is @dotrodeo/rodeo-host's.
export { default, type RodeoMidi } from './src/RodeoMidiModule';
