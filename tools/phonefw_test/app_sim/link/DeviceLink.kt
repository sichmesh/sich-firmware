package org.sichmesh.app.link

import org.json.JSONObject
import java.io.BufferedReader
import java.io.InputStreamReader
import java.io.OutputStreamWriter

/** Stands in for the BLE DeviceLink: the same api() contract, the same chunks, a simulated device on a pipe. */
class DeviceLink(exe: String, var mtu: Int = 256) {
    enum class State { IDLE, CONNECTING, PAIRING, READY, LOST }

    class Answer(val status: Int, val json: JSONObject) {      // copied from the app's DeviceLink.kt
        val ok get() = status == 200
        val error: String get() = json.optString("error", "HTTP $status")
    }

    @Volatile var state = State.READY
    var error = ""; var deviceName = "SIM"; val address = "00:00:00:00:00:00"
    @Volatile var status: JSONObject? = null
    var netExchanges = 0; var netLastError = ""; var pairFailed = false
    var fastOn = false

    // faults: by the number of the API call (1, 2, ...)
    val dropRequest = HashSet<Int>()          // never reaches the device: "no answer"
    val dropAnswer = HashSet<Int>()           // the device does it, its answer is lost: "no answer"
    val outage = HashMap<Int, Long>()         // before this call the link goes down for so many ms
    var beforeCall: ((Int, String) -> Unit)? = null
    var calls = 0; val ops = ArrayList<String>()

    private val p = ProcessBuilder(exe).redirectError(ProcessBuilder.Redirect.DISCARD).start()
    private val w = OutputStreamWriter(p.outputStream)
    private val r = BufferedReader(InputStreamReader(p.inputStream))
    private var id = 0
    private val inbox = Assembler()

    @Synchronized fun cmd(line: String): List<String> {
        w.write(line); w.write("\n"); w.flush()
        val out = ArrayList<String>()
        while (true) { val l = r.readLine() ?: error("the simulated device stopped"); if (l == ".") return out; out += l }
    }

    fun fast(on: Boolean) { fastOn = on }

    fun api(op: String, body: Any? = null, done: (Answer) -> Unit) {
        val n = ++calls; ops += op
        beforeCall?.invoke(n, op)
        outage[n]?.let { ms -> state = State.LOST; Thread { Thread.sleep(ms); state = State.READY }.start() }
        if (state != State.READY) return done(Answer(0, JSONObject().put("error", "not connected")))
        if (n in dropRequest) return done(Answer(0, JSONObject().put("error", "no answer")))
        id = (id + 1) and 0xFF
        val b = when (body) { null -> ""; is String -> body; else -> body.toString() }
        val chunks = Chunks.split(Proto.API, id, "$op\n$b".toByteArray(), mtu) ?: return done(Answer(0, JSONObject().put("error", "too big")))
        var msg: Message? = null
        for (c in chunks) for (l in cmd("C " + hex(c))) if (l.startsWith("C ")) inbox.feed(unhex(l.substring(2)))?.let { msg = it }
        if (n in dropAnswer) return done(Answer(0, JSONObject().put("error", "no answer")))
        val m = msg ?: return done(Answer(0, JSONObject().put("error", "no answer")))
        if (m.type != Proto.API_ANSWER || m.id != id) return done(Answer(0, JSONObject().put("error", "wrong answer")))
        // the app's DeviceLink: the same decoding of an API_ANSWER
        if (m.data.size < 2) return done(Answer(0, JSONObject().put("error", "empty answer")))
        val code = ((m.data[0].toInt() and 0xFF) shl 8) or (m.data[1].toInt() and 0xFF)
        val j = runCatching { JSONObject(String(m.data, 2, m.data.size - 2)) }.getOrElse { JSONObject() }
        done(Answer(code, j))
    }

    fun state(): JSONObject = JSONObject(cmd("STATE").first().substring(2))
    fun close() { runCatching { w.close() }; p.waitFor() }

    private fun hex(b: ByteArray) = b.joinToString("") { "%02x".format(it) }
    private fun unhex(s: String) = ByteArray(s.length / 2) { s.substring(it * 2, it * 2 + 2).toInt(16).toByte() }
}
