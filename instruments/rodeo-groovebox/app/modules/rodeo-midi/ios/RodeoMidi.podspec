Pod::Spec.new do |s|
  s.name           = 'RodeoMidi'
  s.version        = '0.1.0'
  s.summary        = 'The Rodeo over USB MIDI, through CoreMIDI'
  s.description    = 'Finds a MIDI device by name and passes its bytes, SysEx included, to JavaScript and back'
  s.author         = 'DOT RODEO LLC'
  s.homepage       = 'https://rodeooh.rodeo'
  s.license        = 'MIT'
  s.platforms      = { :ios => '16.4' }
  s.source         = { git: '' }
  s.static_framework = true
  s.dependency 'ExpoModulesCore'
  s.frameworks     = 'CoreMIDI'
  s.source_files   = '**/*.swift'
end
