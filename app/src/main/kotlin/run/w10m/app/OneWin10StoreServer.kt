package run.w10m.app

import java.io.BufferedInputStream
import java.io.BufferedReader
import java.io.File
import java.io.FileOutputStream
import java.io.InputStreamReader
import java.net.HttpURLConnection
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.net.URL
import java.net.URLDecoder
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean

/**
 * In-Windows "OneWIN" companion hub & built-in Store server (`http://127.0.0.1:8088`).
 *
 * Opened directly inside Windows 10 Mobile when the user taps the "OneWIN" tile on Start:
 * - System Dashboard: live CPU/SoC temperature, Battery temp & %, Wi-Fi, resolution & 120 Hz status
 * - Settings: display brightness slider (writes Linux backlight sysfs)
 * - Live Logs: session.log, host.log, kernel.log viewer
 * - OneWIN Store: direct .appx/.appxbundle/.msix/.xap downloader + live `setup.exe install-queue`
 * - Return to One UI: requires explicit confirmation dialog so the user never exits accidentally!
 */
class OneWin10StoreServer(
    private val driveRoot: File,
    private val stageDir: File,
    private val width: Int,
    private val height: Int,
    private val refreshHz: Int,
    private val onTriggerInstall: () -> Unit,
    private val onReturnToOneUi: () -> Unit,
) {
    private val running = AtomicBoolean(false)
    private val pool = Executors.newCachedThreadPool()
    @Volatile private var server: ServerSocket? = null
    @Volatile private var lastMessage: String = "OneWIN is active · Windows 10 Mobile (${width}x${height} @ ${refreshHz} Hz)"

    fun start(port: Int = 8088) {
        if (!running.compareAndSet(false, true)) return
        pool.execute {
            runCatching {
                val ss = ServerSocket(port, 16, InetAddress.getByName("127.0.0.1"))
                server = ss
                println("[OneWIN] Control Center & Store listening on http://127.0.0.1:$port")
                while (running.get()) {
                    val client = ss.accept()
                    pool.execute { handle(client) }
                }
            }.onFailure {
                if (running.get()) System.err.println("[OneWIN] Server error: ${it.message}")
            }
        }
    }

    fun stop() {
        running.set(false)
        runCatching { server?.close() }
        pool.shutdownNow()
    }

    private fun handle(sock: Socket) {
        sock.use { s ->
            s.soTimeout = 10_000
            val reader = BufferedReader(InputStreamReader(s.getInputStream(), Charsets.UTF_8))
            val reqLine = reader.readLine() ?: return
            val parts = reqLine.split(' ')
            if (parts.size < 2) return
            val fullPath = parts[1]
            while (true) {
                val h = reader.readLine() ?: break
                if (h.isEmpty()) break
            }

            val path = fullPath.substringBefore('?')
            val q = parseQuery(fullPath.substringAfter('?', ""))

            when (path) {
                "/confirm-return" -> sendHtml(s, renderConfirmReturnPage())
                "/do-return" -> {
                    sendHtml(s, "<html><body style='background:#000;color:#fff;font-family:Segoe UI,sans-serif;padding:28px;text-align:center'><h2>Returning to One UI...</h2><p style='color:#a0a0a4'>Shutting down Windows 10 Mobile cleanly.</p></body></html>")
                    pool.execute { onReturnToOneUi() }
                }
                "/brightness" -> {
                    val pct = q["pct"]?.toIntOrNull()?.coerceIn(10, 100)
                    if (pct != null) {
                        setBrightnessPercent(pct)
                        lastMessage = "Brightness set to $pct%"
                    }
                    sendRedirect(s, "/?tab=settings")
                }
                "/install" -> {
                    val url = q["url"].orEmpty().trim()
                    val name = q["name"].orEmpty().ifBlank { "Package" }
                    if (url.startsWith("http://") || url.startsWith("https://")) {
                        lastMessage = "Downloading $name..."
                        pool.execute { downloadAndQueue(url, name) }
                    } else {
                        lastMessage = "Invalid URL: must start with http:// or https://"
                    }
                    sendRedirect(s, "/?tab=store")
                }
                else -> {
                    val tab = q["tab"].orEmpty().ifBlank { "home" }
                    sendHtml(s, renderMainPage(tab))
                }
            }
        }
    }

    private fun readBatteryInfo(): Triple<Int, String, Double?> {
        val base = File("/sys/class/power_supply/battery")
        val pct = runCatching { File(base, "capacity").readText().trim().toInt() }.getOrDefault(-1)
        val status = runCatching { File(base, "status").readText().trim() }.getOrDefault("Unknown")
        val tempRaw = runCatching { File(base, "temp").readText().trim().toInt() }.getOrNull()
        val tempC = tempRaw?.let { it / 10.0 }
        return Triple(pct, status, tempC)
    }

    private fun readCpuTempC(): Double? = runCatching {
        val thermal = File("/sys/class/thermal")
        val zones = thermal.listFiles()?.filter { it.name.startsWith("thermal_zone") }.orEmpty()
        var best: Double? = null
        for (z in zones) {
            val type = runCatching { File(z, "type").readText().trim().lowercase() }.getOrDefault("")
            if (type.contains("cpu") || type.contains("soc") || type.contains("tsens") || type.contains("ap")) {
                val raw = runCatching { File(z, "temp").readText().trim().toDouble() }.getOrNull() ?: continue
                val c = if (raw > 200) raw / 1000.0 else raw
                if (c in 15.0..115.0 && (best == null || c > best)) best = c
            }
        }
        best
    }.getOrNull()

    private fun setBrightnessPercent(pct: Int) {
        runCatching {
            val dirs = listOf(
                File("/sys/class/backlight/panel0-backlight"),
                File("/sys/class/backlight/panel"),
                File("/sys/class/leds/lcd-backlight"),
            ) + (File("/sys/class/backlight").listFiles()?.toList().orEmpty())
            val dir = dirs.firstOrNull { File(it, "brightness").isFile } ?: return
            val max = runCatching { File(dir, "max_brightness").readText().trim().toInt() }.getOrDefault(255).coerceAtLeast(1)
            val target = (max * pct / 100).coerceIn(1, max)
            File(dir, "brightness").writeText("$target\n")
        }
    }

    private fun tailLog(name: String, lines: Int = 45): String {
        val f = File(stageDir, name)
        if (!f.isFile) return "(no $name yet)"
        return runCatching {
            val all = f.readLines()
            all.takeLast(lines).joinToString("\n")
        }.getOrElse { "(error reading $name: ${it.message})" }
    }

    private fun downloadAndQueue(urlStr: String, displayName: String) {
        runCatching {
            val sideload = File(driveRoot, "Data/Programs/W10MSideload")
            val queueDir = File(sideload, "Queue").apply { mkdirs() }
            val stage = File(sideload, "Stage").apply { mkdirs() }
            val statusDir = File(sideload, "Status").apply { mkdirs() }

            val jobId = "store_${System.currentTimeMillis()}"
            val jobStage = File(stage, jobId).apply { mkdirs() }

            val rawName = urlStr.substringAfterLast('/').substringBefore('?').ifBlank { "app.appx" }
            val safeName = rawName.replace(Regex("[^A-Za-z0-9._-]"), "_")
            val dstFile = File(jobStage, safeName)

            val conn = (URL(urlStr).openConnection() as HttpURLConnection).apply {
                instanceFollowRedirects = true
                connectTimeout = 15_000
                readTimeout = 60_000
                setRequestProperty("User-Agent", "OneWIN/1.0")
            }
            val code = conn.responseCode
            if (code !in 200..299) {
                lastMessage = "Download failed for $displayName (HTTP $code)"
                return
            }
            BufferedInputStream(conn.inputStream).use { input ->
                FileOutputStream(dstFile).use { out ->
                    val buf = ByteArray(32768)
                    while (true) {
                        val n = input.read(buf)
                        if (n <= 0) break
                        out.write(buf, 0, n)
                    }
                }
            }

            val winPath = "C:\\Data\\Programs\\W10MSideload\\Stage\\$jobId\\$safeName"
            val ext = safeName.substringAfterLast('.', "").lowercase()
            val mode = if (ext in setOf("appx", "appxbundle", "msix", "msixbundle")) "add" else "auto"
            File(statusDir, "$jobId.txt").writeText("state=queued\nstep=queued\nhr=0x00000000\nmethod=$mode\nmessage=Queued $displayName\n")
            File(queueDir, "$jobId.job").writeText("mode=$mode\nfile=$winPath\n")

            lastMessage = "Installing $displayName into Windows 10 Mobile..."
            onTriggerInstall()
        }.onFailure {
            lastMessage = "Install error ($displayName): ${it.message}"
        }
    }

    private fun renderConfirmReturnPage(): String = """<!DOCTYPE html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Return to One UI — OneWIN</title>
<style>
  body{margin:0;background:#000;color:#fff;font-family:"Segoe UI",sans-serif;padding:24px}
  .card{background:#161618;border-radius:22px;padding:22px;margin-top:32px}
  h2{margin:0 0 10px 0;font-size:22px}
  p{color:#a0a0a4;font-size:15px;line-height:1.45;margin:0 0 22px 0}
  .btn{display:block;text-align:center;text-decoration:none;padding:14px;border-radius:24px;font-weight:700;font-size:16px;margin-bottom:10px}
  .danger{background:#c42b22;color:#fff}
  .cancel{background:#333336;color:#fff}
</style></head><body>
  <div class="card">
    <h2>Return to One UI?</h2>
    <p>Windows 10 Mobile will shut down cleanly and Samsung One UI will restart. Make sure any open work in Windows is saved first.</p>
    <a class="btn danger" href="/do-return">Yes, return to One UI</a>
    <a class="btn cancel" href="/">Cancel — stay in Windows 10</a>
  </div>
</body></html>"""

    private fun renderMainPage(tab: String): String {
        val (batPct, batStatus, batTemp) = readBatteryInfo()
        val cpuTemp = readCpuTempC()
        val cpuStr = cpuTemp?.let { String.format(java.util.Locale.ROOT, "%.1f °C", it) } ?: "N/A"
        val batTempStr = batTemp?.let { String.format(java.util.Locale.ROOT, "%.1f °C", it) } ?: "N/A"
        val batStr = if (batPct >= 0) "$batPct% ($batStatus)" else "N/A"
        val status = escapeHtml(lastMessage)

        val bodyHtml = when (tab) {
            "logs" -> """
                <div class="card">
                  <h3>Session &amp; Host Logs <a class="smallbtn" href="/?tab=logs">Refresh</a></h3>
                  <pre>${escapeHtml(tailLog("session.log", 25))}\n---\n${escapeHtml(tailLog("host.log", 25))}</pre>
                </div>
                <div class="card">
                  <h3>NT Kernel Log (pocketnt)</h3>
                  <pre>${escapeHtml(tailLog("kernel.log", 40))}</pre>
                </div>
            """
            "store" -> """
                <div class="card">
                  <h3>Direct .appx / .appxbundle / .xap Installer</h3>
                  <p>Paste any direct package URL to download &amp; install onto your Windows 10 Mobile Start screen.</p>
                  <form action="/install" method="get">
                    <input type="text" name="url" placeholder="https://.../App.appxbundle">
                    <input type="hidden" name="name" value="App">
                    <button class="btn primary" type="submit">Download &amp; Install</button>
                  </form>
                </div>
                <div class="card">
                  <h3>W10M Community Archives</h3>
                  <p>Browse ARM / ARM64 / Neutral Windows 10 Mobile apps:</p>
                  <a class="btn primary" href="https://github.com/basharast/wut/releases">WUT Releases</a>
                  <a class="btn sec" href="https://www.appx4fun.com/">AppX4Fun</a>
                  <a class="btn sec" href="https://github.com/W10M-Group">W10M Group</a>
                </div>
            """
            "settings" -> """
                <div class="card">
                  <h3>Display Brightness</h3>
                  <p>Adjust screen backlight directly on the hardware panel:</p>
                  <div class="row">
                    <a class="btn sec" href="/brightness?pct=25">25%</a>
                    <a class="btn sec" href="/brightness?pct=50">50%</a>
                    <a class="btn sec" href="/brightness?pct=75">75%</a>
                    <a class="btn sec" href="/brightness?pct=100">100%</a>
                  </div>
                </div>
                <div class="card">
                  <h3>Session Configuration</h3>
                  <p>Display: <b>${width} × ${height} @ ${refreshHz} Hz</b><br>Engine: <b>PocketNT (Native ARM64) + Vulkan GPU</b><br>Hardware return: <b>Hold Vol Up + Vol Down (3s)</b></p>
                </div>
            """
            else -> """
                <div class="card">
                  <h3>System Telemetry <a class="smallbtn" href="/">Refresh</a></h3>
                  <div class="grid">
                    <div class="tile"><div class="lbl">CPU Temp</div><div class="val">$cpuStr</div></div>
                    <div class="tile"><div class="lbl">Battery Temp</div><div class="val">$batTempStr</div></div>
                    <div class="tile"><div class="lbl">Battery</div><div class="val">$batStr</div></div>
                    <div class="tile"><div class="lbl">Display</div><div class="val">${refreshHz} Hz</div></div>
                  </div>
                </div>
                <div class="card">
                  <h3>Return to One UI</h3>
                  <p>Cleanly shut down Windows 10 Mobile and bring Samsung One UI back. You will be asked to confirm.</p>
                  <a class="btn primary" href="/confirm-return">Return to One UI</a>
                </div>
            """
        }

        fun navCls(id: String) = if (tab == id) "tab active" else "tab"
        return """<!DOCTYPE html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>OneWIN</title>
<style>
  body{margin:0;background:#000;color:#fff;font-family:"Segoe UI",sans-serif;padding:16px}
  .hdr{display:flex;align-items:center;justify-content:space-between;margin-bottom:14px}
  h1{margin:0;font-size:26px;font-weight:700}
  .blue{color:#2f6fe0}
  .tabs{display:flex;gap:8px;margin-bottom:14px;flex-wrap:wrap}
  .tab{padding:8px 14px;border-radius:18px;background:#161618;color:#a0a0a4;text-decoration:none;font-size:14px;font-weight:600}
  .tab.active{background:#2f6fe0;color:#fff}
  .status{background:#121726;border-left:4px solid #2f6fe0;padding:10px 12px;border-radius:8px;margin-bottom:14px;font-size:13px;color:#d0dcf8}
  .card{background:#161618;border-radius:20px;padding:16px;margin-bottom:14px}
  .card h3{margin:0 0 10px 0;font-size:17px;display:flex;justify-content:space-between;align-items:center}
  .card p{margin:0 0 12px 0;color:#a0a0a4;font-size:13.5px;line-height:1.4}
  .grid{display:grid;grid-template-columns:1fr 1fr;gap:10px}
  .tile{background:#23272f;border-radius:14px;padding:12px}
  .lbl{color:#a0a0a4;font-size:12px}
  .val{font-size:18px;font-weight:700;margin-top:4px}
  .btn{display:inline-block;text-decoration:none;padding:12px 18px;border-radius:22px;font-weight:700;font-size:14.5px;border:none;margin:4px 6px 4px 0}
  .primary{background:#2f6fe0;color:#fff}
  .sec{background:#333336;color:#fff}
  .smallbtn{font-size:12px;color:#6e9bff;text-decoration:none}
  .row{display:flex;flex-wrap:wrap;gap:6px}
  pre{background:#0b0d12;color:#cfd6e4;padding:10px;border-radius:10px;font-size:11px;overflow-x:auto;white-space:pre-wrap;word-break:break-all;max-height:280px;overflow-y:auto}
  input[type=text]{width:100%;box-sizing:border-box;padding:11px;border-radius:10px;border:1px solid #333;background:#000;color:#fff;font-size:14px;margin-bottom:10px}
</style></head><body>
  <div class="hdr"><h1>One<span class="blue">WIN</span></h1><span style="color:#a0a0a4;font-size:12px">Windows 10 Mobile</span></div>
  <div class="tabs">
    <a class="${navCls("home")}" href="/">System</a>
    <a class="${navCls("logs")}" href="/?tab=logs">Logs</a>
    <a class="${navCls("settings")}" href="/?tab=settings">Settings</a>
    <a class="${navCls("store")}" href="/?tab=store">Store</a>
  </div>
  <div class="status">$status</div>
  $bodyHtml
</body></html>"""
    }

    private fun parseQuery(q: String): Map<String, String> = q.split('&')
        .mapNotNull { part ->
            val idx = part.indexOf('=')
            if (idx <= 0) null
            else runCatching {
                URLDecoder.decode(part.substring(0, idx), "UTF-8") to URLDecoder.decode(part.substring(idx + 1), "UTF-8")
            }.getOrNull()
        }.toMap()

    private fun escapeHtml(s: String): String = s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")

    private fun sendHtml(s: Socket, body: String) {
        val bytes = body.toByteArray(Charsets.UTF_8)
        val hdr = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: ${bytes.size}\r\nConnection: close\r\n\r\n"
        s.getOutputStream().apply {
            write(hdr.toByteArray(Charsets.US_ASCII))
            write(bytes)
            flush()
        }
    }

    private fun sendRedirect(s: Socket, location: String) {
        val hdr = "HTTP/1.1 302 Found\r\nLocation: $location\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"
        s.getOutputStream().apply {
            write(hdr.toByteArray(Charsets.US_ASCII))
            flush()
        }
    }
}
