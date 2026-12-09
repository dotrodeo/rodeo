export type RodeoMidiEvents = {
  /** Bytes from the device, base64: whole messages or pieces of one. */
  onData(event: { data: string }): void;
  /** A device came or went. */
  onDevices(event: Record<string, never>): void;
  /** The phone's output of the Rodeo's sound changed by itself (a device came
   *  or went): what's playing now, as audioOut() returns it. iOS only. */
  onAudio(event: { state: string }): void;
};
