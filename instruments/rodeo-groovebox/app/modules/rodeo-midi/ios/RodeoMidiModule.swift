// The Rodeo over USB MIDI, through CoreMIDI. iOS takes a class-compliant USB MIDI
// device with no driver; this finds the first source and destination whose name
// has one of the given words in it and passes bytes both ways. It knows nothing of
// the protocol: the JavaScript side (@dotrodeo/rodeo-host) reassembles SysEx that
// CoreMIDI splits across packets.
import AVFoundation
import CoreMIDI
import ExpoModulesCore

public class RodeoMidiModule: Module {
  private var client = MIDIClientRef()
  private var inPort = MIDIPortRef()
  private var outPort = MIDIPortRef()
  private var source: MIDIEndpointRef = 0
  private var destination: MIDIEndpointRef = 0
  private var connectedName: String?
  private var engine: AVAudioEngine?
  private var audioMode = "off"
  private var routeObserver: NSObjectProtocol?
  private let audioQueue = DispatchQueue(label: "rodeo.audio") // the route takes a moment to settle: off the main thread

  public func definition() -> ModuleDefinition {
    Name("RodeoMidi")

    // onData: { data: base64 bytes }; onDevices: the list changed (plugged in or out)
    Events("onData", "onDevices", "onAudio")

    OnCreate {
      self.setUp()
    }

    OnDestroy {
      self.stopAudio()
      if let o = self.routeObserver { NotificationCenter.default.removeObserver(o) }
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

    /** The Rodeo's sound on the phone: its USB audio (inputs 1 and 2 are its mix)
     *  played out of the phone's speaker ("speaker") or the headphones it has
     *  ("headphones": Bluetooth, the USB-C port being the Rodeo's), or not
     *  ("off"). Returns what's playing now: the mode, or why not ("no-audio": the
     *  Rodeo's USB audio isn't there, "no-headphones", "no-mic": the microphone
     *  permission, which iOS asks for to read any input, was refused). */
    AsyncFunction("audioOut") { (mode: String, promise: Promise) in
      self.audioMode = mode
      let start = { self.audioQueue.async { promise.resolve(self.startAudio()) } }
      // Reading the Rodeo's USB input counts as recording: iOS asks once
      if mode != "off" && AVAudioSession.sharedInstance().recordPermission == .undetermined {
        AVAudioSession.sharedInstance().requestRecordPermission { _ in start() }
      } else {
        start()
      }
    }

    /** "mac" when this is the iPhone app running on a Mac, else "ios": the Mac
     *  has one output, whatever the system's is, and no speaker of the phone's. */
    Function("platform") { () -> String in
      ProcessInfo.processInfo.isiOSAppOnMac ? "mac" : "ios"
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

  // ---- the sound

  private func stopAudio() {
    engine?.stop()
    engine = nil
  }

  private func startAudio() -> String {
    stopAudio()
    let session = AVAudioSession.sharedInstance()
    if audioMode != "speaker" && audioMode != "headphones" {
      try? session.setActive(false, options: .notifyOthersOnDeactivation)
      return "off"
    }
    if session.recordPermission == .denied { return "no-mic" }
    let speaker = audioMode == "speaker"
    // On a Mac, "speaker" is the Mac's own output, whichever the system has:
    // only the input is checked, so the Mac's microphone is never played
    let mac = ProcessInfo.processInfo.isiOSAppOnMac
    let wanted: [AVAudioSession.Port] = speaker
      ? [.builtInSpeaker]
      : [.bluetoothA2DP, .bluetoothLE, .bluetoothHFP, .headphones, .airPlay]
    // Ways to ask iOS for the Rodeo's input and the phone's output, tried in
    // turn until the route is that (other apps get it; iOS doesn't say which
    // way it takes). The route settles a moment after each ask.
    typealias Way = (opts: AVAudioSession.CategoryOptions, mode: AVAudioSession.Mode, force: Bool)
    let ways: [Way] = mac ? [([], .default, false)] : speaker
      ? [([], .default, false), ([.defaultToSpeaker], .default, false), ([], .default, true),
         ([.defaultToSpeaker], .measurement, false), ([], .measurement, true), ([.defaultToSpeaker], .videoRecording, false)]
      : [([.allowBluetoothA2DP], .default, false), ([.allowBluetoothA2DP, .allowBluetooth], .default, false)]
    var tried: [String] = []
    var found = false
    for w in ways {
      do {
        try session.setCategory(.playAndRecord, mode: w.mode, options: w.opts)
        try? session.setPreferredIOBufferDuration(0.005)
        try session.setActive(true)
        guard let usb = session.availableInputs?.first(where: RodeoMidiModule.isRodeo) else {
          try? session.setActive(false)
          return "no-audio"
        }
        try session.setPreferredInput(usb)
        if w.force {
          try? session.overrideOutputAudioPort(.speaker)
          Thread.sleep(forTimeInterval: 0.15)
          try? session.setPreferredInput(usb)
        }
        try? session.setPreferredInputNumberOfChannels(2) // the mix: the first two of its four
        Thread.sleep(forTimeInterval: 0.25)
        // Play only the Rodeo's input, and only where it was asked: never the
        // phone's microphone (the room feeds back), never back out of the Rodeo
        let rodeoIn = session.currentRoute.inputs.count == 1 && session.currentRoute.inputs.allSatisfy(RodeoMidiModule.isRodeo)
        let outs = session.currentRoute.outputs.map { $0.portType }
        if rodeoIn && (mac || outs.contains(where: { wanted.contains($0) })) {
          found = true
          break
        }
        tried.append("\(tried.count + 1): in " + session.currentRoute.inputs.map { $0.portName }.joined(separator: "+")
          + " out " + session.currentRoute.outputs.map { $0.portName }.joined(separator: "+"))
        try? session.overrideOutputAudioPort(.none)
      } catch {
        tried.append("\(tried.count + 1): \(error.localizedDescription)")
      }
    }
    if !found {
      try? session.setActive(false)
      if mac { return "no-mac-input:" + tried.joined(separator: " / ") }
      return (speaker ? "no-speaker:" : "no-headphones:") + tried.joined(separator: " / ")
    }
    do {
      let e = AVAudioEngine()
      let input = e.inputNode
      let format = input.inputFormat(forBus: 0)
      guard format.channelCount > 0, format.sampleRate > 0 else { return "no-audio" }
      let stereo = AVAudioFormat(standardFormatWithSampleRate: format.sampleRate, channels: min(2, format.channelCount))
      e.connect(input, to: e.mainMixerNode, format: stereo)
      try e.start()
      engine = e
      watchRoute()
      return audioMode
    } catch {
      stopAudio()
      return "no-audio"
    }
  }

  // The route changes (the Rodeo unplugged, headphones gone): start again, or
  // stop, and tell the app
  private func watchRoute() {
    if routeObserver != nil { return }
    routeObserver = NotificationCenter.default.addObserver(
      forName: AVAudioSession.routeChangeNotification, object: nil, queue: .main
    ) { [weak self] note in
      guard let self = self, self.audioMode != "off" else { return }
      let reason = (note.userInfo?[AVAudioSessionRouteChangeReasonKey] as? UInt)
        .flatMap { AVAudioSession.RouteChangeReason(rawValue: $0) }
      if reason == .newDeviceAvailable || reason == .oldDeviceUnavailable {
        self.audioQueue.async { self.sendEvent("onAudio", ["state": self.startAudio()]) }
      } else if self.engine != nil
        && !AVAudioSession.sharedInstance().currentRoute.inputs.allSatisfy(RodeoMidiModule.isRodeo) {
        // The input moved off the Rodeo by itself: stop before the room feeds back
        self.audioQueue.async {
          self.stopAudio()
          self.sendEvent("onAudio", ["state": "no-audio"])
        }
      }
    }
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

  /** The Rodeo's own USB audio, by its name, not any USB audio: a USB
   *  microphone is one too, and playing that would feed back. */
  private static func isRodeo(_ port: AVAudioSessionPortDescription) -> Bool {
    guard port.portType == .usbAudio else { return false }
    if ["rodeo", "groovebox"].contains(where: { port.portName.localizedCaseInsensitiveContains($0) }) { return true }
    // A phone has one USB-C port, the Rodeo's: there a USB input of another name
    // is still the Rodeo. A Mac can have several, so there only the name counts
    return !ProcessInfo.processInfo.isiOSAppOnMac
      && (AVAudioSession.sharedInstance().availableInputs ?? []).filter { $0.portType == .usbAudio }.count == 1
  }

  private static func stillThere(_ endpoint: MIDIEndpointRef) -> Bool {
    for i in 0..<MIDIGetNumberOfDestinations() where MIDIGetDestination(i) == endpoint { return true }
    return false
  }
}
