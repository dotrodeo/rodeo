export type RodeoMidiEvents = {
  /** Bytes from the device, base64: whole messages or pieces of one. */
  onData(event: { data: string }): void;
  /** A device came or went. */
  onDevices(event: Record<string, never>): void;
};
