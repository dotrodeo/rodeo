// The Rodeo over USB MIDI, through CoreMIDI. iOS takes a class-compliant USB MIDI
// device with no driver; this finds the first source and destination whose name
// has one of the given words in it and passes bytes both ways. It knows nothing of
// the protocol: the JavaScript side (@dotrodeo/rodeo-host) reassembles SysEx that
// CoreMIDI splits across packets.
import CoreMIDI
import ExpoModulesCore

public class RodeoMidiModule: Module {
  private var client = MIDIClientRef()
  private var inPort = MIDIPortRef()
  private var outPort = MIDIPortRef()
  private var source: MIDIEndpointRef = 0
  private var destination: MIDIEndpointRef = 0
  private var connectedName: String?

  public func definition() -> ModuleDefinition {
    Name("RodeoMidi")

    // onData: { data: base64 bytes }; onDevices: the list changed (plugged in or out)
    Events("onData", "onDevices")

    OnCreate {
      self.setUp()
    }

    OnDestroy {
      self.disconnect()
      if self.client != 0 { MIDIClientDispose(self.client) }
    }

    /** Every MIDI destination's name: what can be sent to. */
    Function("devices") { () -> [String] in
      (0..<MIDIGetNumberOfDestinations()).map { RodeoMidiModule.name(of: MIDIGetDestination($0)) }
    }

    /** Opens the first device whose name contains one of `words` (any case), both
     *  ways. Returns its name, or null when there is none. */
    AsyncFunction("connect") { (words: [String]) -> String? in
      self.disconnect()
      let match = { (name: String) in words.contains { name.localizedCaseInsensitiveContains($0) } }
      for i in 0..<MIDIGetNumberOfDestinations() {
        let e = MIDIGetDestination(i)
        if match(RodeoMidiModule.name(of: e)) { self.destination = e; break }
      }
      for i in 0..<MIDIGetNumberOfSources() {
        let e = MIDIGetSource(i)
        if match(RodeoMidiModule.name(of: e)) { self.source = e; break }
      }
      guard self.source != 0, self.destination != 0 else {
        self.source = 0
        self.destination = 0
        return nil
      }
      MIDIPortConnectSource(self.inPort, self.source, nil)
      self.connectedName = RodeoMidiModule.name(of: self.destination)
      return self.connectedName
    }

    Function("disconnect") {
      self.disconnect()
    }

    /** Bytes to the device: whole messages, SysEx of any length included. */
    Function("send") { (bytes: [Int]) -> Bool in
      self.send(bytes.map { UInt8(truncatingIfNeeded: $0) })
    }
  }

  private func setUp() {
    MIDIClientCreateWithBlock("Rodeo" as CFString, &client) { [weak self] note in
      guard let self = self else { return }
      if note.pointee.messageID == .msgSetupChanged {
        // A device left: drop it, so the next connect looks again
        if self.destination != 0 && !RodeoMidiModule.stillThere(self.destination) {
          self.disconnect()
        }
        self.sendEvent("onDevices", [:])
      }
    }
    MIDIInputPortCreateWithBlock(client, "Rodeo in" as CFString, &inPort) { [weak self] list, _ in
      guard let self = self else { return }
      var bytes = Data()
      // Every packet, each read through its pointer: a packet in a list can be
      // longer than MIDIPacket's 256-byte data field, which a copy would cut. A
      // SysEx message may also span packets; the JavaScript parser joins them.
      let dataOffset = MemoryLayout<MIDIPacket>.offset(of: \MIDIPacket.data)!
      for packet in list.unsafeSequence() {
        let start = UnsafeRawPointer(packet).advanced(by: dataOffset).assumingMemoryBound(to: UInt8.self)
        bytes.append(start, count: Int(packet.pointee.length))
      }
      if !bytes.isEmpty {
        self.sendEvent("onData", ["data": bytes.base64EncodedString()])
      }
    }
    MIDIOutputPortCreate(client, "Rodeo out" as CFString, &outPort)
  }

  private func send(_ bytes: [UInt8]) -> Bool {
    guard destination != 0, !bytes.isEmpty else { return false }
    // A packet list big enough for the message: CoreMIDI splits nothing on the
    // way out, and MIDIPacketListAdd won't take more than the list holds
    let size = 1024 + bytes.count
    let buffer = UnsafeMutableRawPointer.allocate(byteCount: size, alignment: MemoryLayout<MIDIPacketList>.alignment)
    defer { buffer.deallocate() }
    let list = buffer.bindMemory(to: MIDIPacketList.self, capacity: 1)
    let first = MIDIPacketListInit(list)
    _ = MIDIPacketListAdd(list, size, first, 0, bytes.count, bytes)
    return MIDISend(outPort, destination, list) == noErr
  }

  private func disconnect() {
    if source != 0 { MIDIPortDisconnectSource(inPort, source) }
    source = 0
    destination = 0
    connectedName = nil
  }

  private static func name(of endpoint: MIDIEndpointRef) -> String {
    var name: Unmanaged<CFString>?
    if MIDIObjectGetStringProperty(endpoint, kMIDIPropertyDisplayName, &name) == noErr, let n = name {
      return n.takeRetainedValue() as String
    }
    return ""
  }

  private static func stillThere(_ endpoint: MIDIEndpointRef) -> Bool {
    for i in 0..<MIDIGetNumberOfDestinations() where MIDIGetDestination(i) == endpoint { return true }
    return false
  }
}
