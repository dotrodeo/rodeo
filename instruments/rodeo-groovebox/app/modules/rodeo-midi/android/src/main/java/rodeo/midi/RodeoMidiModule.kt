// The Rodeo over USB MIDI, through android.media.midi: the first device whose
// name has one of the given words in it, bytes both ways. The JavaScript side
// (@dotrodeo/rodeo-host) reassembles SysEx that arrives in pieces.
package rodeo.midi

import android.content.Context
import android.media.midi.MidiDevice
import android.media.midi.MidiDeviceInfo
import android.media.midi.MidiInputPort
import android.media.midi.MidiManager
import android.media.midi.MidiOutputPort
import android.media.midi.MidiReceiver
import android.os.Handler
import android.os.Looper
import android.util.Base64
import expo.modules.kotlin.Promise
import expo.modules.kotlin.modules.Module
import expo.modules.kotlin.modules.ModuleDefinition

class RodeoMidiModule : Module() {
  private val handler = Handler(Looper.getMainLooper())
  private var device: MidiDevice? = null
  private var input: MidiInputPort? = null // we send into it
  private var output: MidiOutputPort? = null // it sends to us

  private val manager: MidiManager?
    get() = appContext.reactContext?.getSystemService(Context.MIDI_SERVICE) as MidiManager?

  private val receiver = object : MidiReceiver() {
    override fun onSend(msg: ByteArray, offset: Int, count: Int, timestamp: Long) {
      sendEvent("onData", mapOf("data" to Base64.encodeToString(msg, offset, count, Base64.NO_WRAP)))
    }
  }

  private val callback = object : MidiManager.DeviceCallback() {
    override fun onDeviceAdded(info: MidiDeviceInfo) {
      sendEvent("onDevices", mapOf<String, Any>())
    }

    override fun onDeviceRemoved(info: MidiDeviceInfo) {
      if (device?.info?.id == info.id) close()
      sendEvent("onDevices", mapOf<String, Any>())
    }
  }

  override fun definition() = ModuleDefinition {
    Name("RodeoMidi")

    Events("onData", "onDevices")

    OnCreate {
      @Suppress("DEPRECATION")
      manager?.registerDeviceCallback(callback, handler)
    }

    OnDestroy {
      manager?.unregisterDeviceCallback(callback)
      close()
    }

    Function("devices") {
      @Suppress("DEPRECATION")
      (manager?.devices ?: emptyArray()).map { nameOf(it) }
    }

    // Opens the first device whose name contains one of `words`, any case.
    // Resolves with its name, or null when there is none or it won't open.
    AsyncFunction("connect") { words: List<String>, promise: Promise ->
      close()
      val mm = manager
      @Suppress("DEPRECATION")
      val info = mm?.devices?.firstOrNull { d ->
        val n = nameOf(d)
        d.inputPortCount > 0 && d.outputPortCount > 0 && words.any { n.contains(it, ignoreCase = true) }
      }
      if (mm == null || info == null) {
        promise.resolve(null)
        return@AsyncFunction
      }
      mm.openDevice(info, { opened ->
        if (opened == null) {
          promise.resolve(null)
          return@openDevice
        }
        device = opened
        input = opened.openInputPort(0)
        output = opened.openOutputPort(0)
        output?.connect(receiver)
        promise.resolve(nameOf(info))
      }, handler)
    }

    Function("disconnect") {
      close()
    }

    Function("send") { bytes: List<Int> ->
      val port = input ?: return@Function false
      val data = ByteArray(bytes.size) { bytes[it].toByte() }
      try {
        port.send(data, 0, data.size)
        true
      } catch (e: java.io.IOException) {
        false
      }
    }
  }

  private fun close() {
    try {
      output?.disconnect(receiver)
      output?.close()
      input?.close()
      device?.close()
    } catch (_: java.io.IOException) {
    }
    output = null
    input = null
    device = null
  }

  private fun nameOf(info: MidiDeviceInfo): String {
    val p = info.properties
    return p.getString(MidiDeviceInfo.PROPERTY_NAME)
      ?: p.getString(MidiDeviceInfo.PROPERTY_PRODUCT)
      ?: ""
  }
}
