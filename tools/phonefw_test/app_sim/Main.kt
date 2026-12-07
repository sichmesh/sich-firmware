// The app's firmware update (FwUpdate.kt + FwFeed.kt + Device.kt, unchanged) against the simulated device (sim.cpp),
// with the real signed release files served as if from flasher.sichmesh.org.
//   java ... org.sichmesh.sim.MainKt <firmware dir (web-flasher public/firmware)> <sim-s3 old> <sim-heltec old> <sim-s3 release> [old version]
// (the sims from build.sh: RUN=<old version>, default 2.0.0-beta.13, and RUN=<the release's version>)
package org.sichmesh.sim

import org.json.JSONObject
import org.sichmesh.app.LinkHub
import org.sichmesh.app.data.FwUpdate
import org.sichmesh.app.data.FwUpdate.Phase
import org.sichmesh.app.link.DeviceLink
import java.io.ByteArrayInputStream
import java.io.File
import java.io.InputStream
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLStreamHandler
import java.net.URLStreamHandlerFactory
import java.security.MessageDigest

var ok = 0; var failed = 0
fun check(name: String, c: Boolean, info: Any? = "") { if (c) ok++ else { failed++; println("FAIL $name $info") } }

// ---------------------------------------------------------------- flasher.sichmesh.org on the PC
object Site {
    lateinit var root: File
    val override = HashMap<String, ByteArray>()      // a path served differently (a changed feed, a cut file)
    val gets = ArrayList<String>()
    fun bytes(path: String): ByteArray? = override[path] ?: File(root, path.removePrefix("/firmware/")).takeIf { it.isFile }?.readBytes()
}
class SiteConn(u: URL) : HttpURLConnection(u) {
    private val body: ByteArray? = if (u.host == "flasher.sichmesh.org") Site.bytes(u.path) else null
    init { Site.gets += u.toString() }
    override fun connect() {}
    override fun disconnect() {}
    override fun usingProxy() = false
    override fun getResponseCode() = if (body != null) 200 else 404
    override fun getInputStream(): InputStream = ByteArrayInputStream(body ?: error("404"))
}

fun sha(b: ByteArray) = MessageDigest.getInstance("SHA-256").digest(b).joinToString("") { "%02x".format(it) }

fun waitFor(ms: Long = 120_000, cond: () -> Boolean): Boolean {
    val until = System.currentTimeMillis() + ms
    while (System.currentTimeMillis() < until) { if (cond()) return true; Thread.sleep(20) }
    return cond()
}
// runs f on the main thread, then waits until what f launched there has run its first part (FwUpdate's own phase)
fun onMain(f: () -> Unit) { SimMain.ex.submit(f).get(); SimMain.ex.submit {}.get() }

/** A device on the link, with the status the real firmware sends (putStatus: node.board, node.fw, node.feed). */
fun connect(exe: String, board: String, fw: String): DeviceLink {
    val l = DeviceLink(exe)
    val feed = if (board == "s3") "https://flasher.sichmesh.org/firmware/sich-s3/latest.json" else "https://flasher.sichmesh.org/firmware/heltec-v4/latest.json"
    l.status = JSONObject().put("node", JSONObject().put("board", board).put("fw", fw).put("feed", feed))
    LinkHub.link = l
    return l
}

lateinit var REL: String       // the release on the site (its latest.json)
lateinit var OLD: String       // what the "old" sims run

fun checkAndInstall(name: String, l: DeviceLink, expectRestart: Boolean = true): Phase {
    onMain { FwUpdate.check(force = true) }
    waitFor { FwUpdate.phase != Phase.CHECKING && FwUpdate.phase != Phase.IDLE }
    check("$name: offered", FwUpdate.phase == Phase.OFFER && FwUpdate.offer?.version == REL, "${FwUpdate.phase} ${FwUpdate.error}")
    onMain { FwUpdate.install() }
    waitFor { !FwUpdate.busy && FwUpdate.phase != Phase.OFFER }
    if (expectRestart) check("$name: RESTARTING", FwUpdate.phase == Phase.RESTARTING, "${FwUpdate.phase} ${FwUpdate.error}")
    return FwUpdate.phase
}

fun main(args: Array<String>) {
    Site.root = File(args[0])
    val (s3Old, hOld, s3Same) = Triple(args[1], args[2], args[3])
    URL.setURLStreamHandlerFactory(URLStreamHandlerFactory { proto ->
        if (proto == "https") object : URLStreamHandler() { override fun openConnection(u: URL) = SiteConn(u) } else null
    })
    OLD = args.getOrElse(4) { "2.0.0-beta.13" }
    val feedS3 = JSONObject(File(args[0], "sich-s3/latest.json").readText()); val feedH = JSONObject(File(args[0], "heltec-v4/latest.json").readText())
    REL = feedS3.getString("version")
    val s3Path = "/firmware/" + feedS3.getString("url").substringAfter("/firmware/")
    val hPath = "/firmware/" + feedH.getString("url").substringAfter("/firmware/")
    val s3Img = Site.bytes(s3Path)!!.let { it.copyOfRange(192, it.size) }
    val hImg = Site.bytes(hPath)!!.let { it.copyOfRange(192, it.size) }

    // 1. SICH-S3 on an older version: the app finds the release, downloads it, sends it; the device takes it
    run {
        val l = connect(s3Old, "s3", OLD)
        checkAndInstall("S3", l)
        val st = l.state()
        check("S3: other slot = the release image", st.getInt("otherLen") == s3Img.size && st.getString("otherSha") == sha(s3Img), st)
        check("S3: bootloader check ok, boots app1, restart set", st.getString("verify") == "ok" && st.getString("boot") == "app1" && st.getBoolean("restartSet"), st)
        check("S3: fast link during the transfer, normal after", !l.fastOn)
        check("S3: notes offered (uk)", FwUpdate.offer?.notesUk?.isNotEmpty() == true)
        val blocks = l.ops.count { it == "fw.data" }
        check("S3: one fw.begin, ${blocks} fw.data, one fw.end", l.ops.count { it == "fw.begin" } == 1 && l.ops.count { it == "fw.end" } == 1 && blocks == (s3Img.size + 4095) / 4096, l.ops.groupingBy { it }.eachCount())
        l.close()
    }

    // 2. the same over a bad link: lost requests, lost answers, the link gone for 3 s in the middle, fw.end's answer lost
    run {
        val l = connect(s3Old, "s3", OLD)
        l.beforeCall = { n, op ->
            if (op == "fw.begin" && l.dropAnswer.isEmpty()) { l.dropAnswer += setOf(n + 5, n + 300); l.dropRequest += setOf(n + 9, n + 500); l.outage[n + 200] = 3000 }
            if (op == "fw.end") l.dropAnswer += n
        }
        checkAndInstall("bad link", l)
        val st = l.state()
        val sent = l.ops.count { it == "fw.data" }
        check("bad link: faults really happened (blocks sent again)", sent > (s3Img.size + 4095) / 4096 + 2, sent)
        check("bad link: image intact", st.getString("otherSha") == sha(s3Img) && st.getString("verify") == "ok" && st.getString("boot") == "app1", st)
        l.close()
    }

    // 3. Heltec V4 on an older version: its own feed and file
    run {
        val l = connect(hOld, "heltec-v4", OLD)
        checkAndInstall("Heltec", l)
        val st = l.state()
        check("Heltec: other slot = its release image", st.getString("otherSha") == sha(hImg) && st.getString("verify") == "ok" && st.getString("boot") == "app1", st)
        l.close()
    }

    // 4. a device already on the release: up to date, nothing downloaded or sent
    run {
        val l = connect(s3Same, "s3", REL)
        Site.gets.clear()
        onMain { FwUpdate.check(force = true) }
        waitFor { FwUpdate.phase != Phase.CHECKING && FwUpdate.phase != Phase.IDLE }
        check("up to date: UPTODATE", FwUpdate.phase == Phase.UPTODATE, FwUpdate.phase)
        check("up to date: only the feed read", Site.gets.none { it.endsWith(".sfw") } && l.calls == 0, Site.gets)
        l.close()
    }

    // 5. a changed feed (newer version written in by hand): the signature fails, nothing offered
    run {
        val l = connect(s3Old, "s3", OLD)
        val p = "/firmware/sich-s3/latest.json"
        Site.override[p] = String(Site.bytes(p)!!).replace(REL, "9.9.9").toByteArray()
        onMain { FwUpdate.check(force = true) }
        waitFor { FwUpdate.phase != Phase.CHECKING && FwUpdate.phase != Phase.IDLE }
        check("changed feed: FAILED, no offer", FwUpdate.phase == Phase.FAILED && FwUpdate.offer == null, "${FwUpdate.phase} ${FwUpdate.error}")
        Site.override.clear()
        // the device names a feed somewhere else: refused before any download
        l.status = JSONObject().put("node", JSONObject().put("board", "s3").put("fw", OLD).put("feed", "https://example.com/latest.json"))
        Site.gets.clear()
        onMain { FwUpdate.check(force = true) }
        Thread.sleep(200)
        check("feed not on flasher.sichmesh.org: FAILED, nothing read", FwUpdate.phase == Phase.FAILED && Site.gets.isEmpty(), "${FwUpdate.phase} ${Site.gets}")
        // the Heltec feed for an S3: not for this board
        l.status = JSONObject().put("node", JSONObject().put("board", "s3").put("fw", OLD).put("feed", "https://flasher.sichmesh.org/firmware/heltec-v4/latest.json"))
        onMain { FwUpdate.check(force = true) }
        waitFor { FwUpdate.phase != Phase.CHECKING }
        check("another board's feed: FAILED", FwUpdate.phase == Phase.FAILED && FwUpdate.offer == null, FwUpdate.phase)
        l.close()
    }

    // 6. a cut download: the size is not the feed's, nothing goes to the device
    run {
        val l = connect(s3Old, "s3", OLD)
        val p = s3Path
        Site.override[p] = Site.bytes(p)!!.copyOfRange(0, 1_000_000)
        checkAndInstall("cut download", l, expectRestart = false)
        check("cut download: FAILED, the device never asked", FwUpdate.phase == Phase.FAILED && l.calls == 0, "${FwUpdate.phase} ${FwUpdate.error} ${l.ops}")
        Site.override.clear()
        l.close()
    }

    // 7. the device says no (an SOS is on): the app shows the device's reason
    run {
        val l = connect(s3Old, "s3", OLD)
        l.cmd("SOS 1")
        checkAndInstall("SOS", l, expectRestart = false)
        check("SOS: FAILED with the device's reason", FwUpdate.phase == Phase.FAILED && FwUpdate.error.contains("SOS"), "${FwUpdate.phase} ${FwUpdate.error}")
        check("SOS: nothing open on the device", !l.state().getBoolean("phoneOn"))
        l.close()
    }

    // 8. the device drops the transfer in the middle (30 s without the phone): the app stops, cancels, says so
    run {
        val l = connect(s3Old, "s3", OLD)
        var begin = -1
        l.beforeCall = { n, op -> if (op == "fw.begin") begin = n; if (begin > 0 && n == begin + 100) { l.cmd("ADV 31000"); l.cmd("TICK") } }
        checkAndInstall("dropped", l, expectRestart = false)
        val st = l.state()
        check("dropped: FAILED", FwUpdate.phase == Phase.FAILED, "${FwUpdate.phase} ${FwUpdate.error}")
        check("dropped: the app cancelled on the device", l.ops.lastOrNull() == "fw.abort", l.ops.takeLast(3))
        check("dropped: device clean, still boots app0", !st.getBoolean("phoneOn") && !st.getBoolean("fwActive") && st.getString("boot") == "app0", st)
        // and the user tries again: it works from the start
        l.beforeCall = null
        onMain { FwUpdate.install() }
        waitFor { !FwUpdate.busy && FwUpdate.phase != Phase.FAILED }
        waitFor { !FwUpdate.busy }
        check("dropped: the second try works", FwUpdate.phase == Phase.RESTARTING && l.state().getString("otherSha") == sha(s3Img), "${FwUpdate.phase} ${FwUpdate.error}")
        l.close()
    }

    println("app + device sim: $ok passed, $failed failed")
    System.exit(if (failed > 0) 1 else 0)
}
