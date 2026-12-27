# rodeo-groovebox app

rodeo-groovebox on a phone or tablet, over the Rodeo's USB cable. It shows what
the Pi screen shows (the tracks, each track's pages of four parameters, the
patterns, the playhead) and makes every part of it touchable. React Native with
Expo; iPhone and iPad first, Android from the same code.

The Rodeo has no Wi-Fi, and a phone can't open its serial port, so everything
travels as USB MIDI: the host protocol over SysEx, the same conversation the Pi
screen has (`../screen/src/link.h`). iOS (CoreMIDI) and Android
(`android.media.midi`) both take the Rodeo as a class-compliant MIDI device, no
driver.

## What it does

- **Tracks:** tap DRUMS, BASS, LEAD or CHORDS to select one; hold one to mute
  it. MAIN is the global pages (tempo, swing, meter, master; sync, MIDI out, send
  FX, HDMI).
- **Pages and knobs:** the selected track's pages as the screen lays them out,
  four knobs each, one per encoder. Drag up or down on a knob to turn it; a
  choice moves a notch at a time. Double-tap a knob to put it back to the
  firmware's default.
- **Patterns:** the track's eight, A to H (a dashed one is queued for the next
  bar). Shift, length and clear are the Rodeo's encoders' job.
- **Levels:** each track's tab shows its level and its sound moving under it,
  as the Pi screen's mixer does; MAIN's shows the master.
- **Mixer:** a strip for each audio input (IN 1 to 4), each track and the master:
  drag the fader for the level, the knobs for the pan and the reverb send, tap the
  name to mute. The meters are before the levels, so an input shows what's plugged
  into it even when it's down. It needs a firmware with the inputs; without them the
  MIXER tab isn't there.
- **Output (Main's OUTPUT page):** the Rodeo's sound out of the phone too, its
  speaker or Bluetooth headphones (the USB-C port is the Rodeo's). On iOS the
  module plays the Rodeo's USB audio input (its mix, channels 1 and 2) straight
  through; iOS calls that recording, so it asks for the microphone once. Where
  the Pi screen has HDMI in this place, the app has the phone.
- **Sequencer:** the drum track's eight lanes; the other tracks' steps or piano
  roll (STEPS / ROLL). Tap a cell to put a hit or a note in or take it out, hold
  one to accent it. The chords hold up to three notes a step. It shows bars of
  the time signature, grouped by the beat, as many as fit across (one on a
  phone held upright, up to four, like the Pi screen, on a tablet), and pages
  through longer patterns following the playhead unless you pick a page. LEN
  steps a bar of the time signature.
- **Transport:** play and stop, record, the tempo (tap it for MAIN).

Selecting a track or a page selects it on the Rodeo too, as its panel would, so
the encoders and the Pi screen follow the phone and the other way round. With no
Rodeo plugged in, the app plays a demo groove to itself.

## How it's built

- `modules/rodeo-midi/`: a local Expo module that finds the MIDI device whose
  name has "Groovebox" or "Rodeo" in it and passes bytes both ways: Swift over
  CoreMIDI (`ios/`), Kotlin over `android.media.midi` (`android/`), and Web MIDI
  in a browser (`src/RodeoMidiModule.web.ts`).
- `@dotrodeo/rodeo-host` (`rodeo-sdk/host-js`, by `file:` path): the protocol
  client, shared with the console and the editor.
- `src/groovebox.ts`: rodeo-groovebox's side: the pages, how a value shows, the
  pattern commands, the model the UI draws. No React Native in it; `npm test`
  runs it in Node.
- `src/ui/`: the screen.

The firmware commands it uses are in `../firmware/src/remote.h`. Select (29)
and mute (2A) were added for the app; the meters (2B) are the mixer's.

## Run it

```sh
npm install
npm test               # the protocol side, in Node
npx tsc --noEmit
npm run web            # in Chrome at localhost:5174: the demo, or a Rodeo over Web MIDI
```

The web build is the quickest way to try it against a Rodeo from a computer.
Chrome allows Web MIDI with SysEx on localhost:5174 (the repo's CLAUDE.md).

On a phone it needs a development build, not Expo Go, which can't load the MIDI
module (without the module the app runs its demo). With a Mac and Xcode,
`npx expo run:ios --device` builds and installs it. Without one, the build runs
in the cloud: see [Building without a Mac](#building-without-a-mac).

## On a Mac

The iPhone app runs on an Apple Silicon Mac as it is ("Designed for iPad"):
build for that destination, then wrap the app the way the Mac runs iPhone apps.

```sh
cd ios
xcodebuild -workspace RodeoGroovebox.xcworkspace -scheme RodeoGroovebox -configuration Release \
  -destination 'platform=macOS,arch=arm64,variant=Designed for iPad' build
rm -rf "/Applications/Rodeo Groovebox.app"   # whole: macOS refuses a wrapper updated in place
mkdir -p "/Applications/Rodeo Groovebox.app/Wrapper"
ditto <products>/Release-iphoneos/RodeoGroovebox.app "/Applications/Rodeo Groovebox.app/Wrapper/RodeoGroovebox.app"
ln -s Wrapper/RodeoGroovebox.app "/Applications/Rodeo Groovebox.app/WrappedBundle"
```

The first build needs the Mac among the team's devices: run it once from Xcode
on "My Mac (Designed for iPad)". On a Mac, OUTPUT plays the Rodeo out of the
Mac's own sound output, whichever the system has.

## Building without a Mac

Not set up yet. The options: EAS Build (Expo's cloud) or a GitHub Actions macOS
runner, either one uploading to TestFlight, which needs a paid Apple Developer
account. An Android APK builds anywhere and installs directly.

## Not yet

- Per-note velocity and gate editing (the firmware takes them; the touch
  gestures aren't designed yet).
- The scope and the LFO's live drawing, and the animated world.
- Save and load to the card's slots (24, 25).
- Editing a bass or lead step clears the extra notes its arpeggiator holds:
  set step (21) carries other notes only on the chord track.
- Not yet run on a phone. The web build has been run against the demo only.
