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
 * Built-in local Windows 10 Mobile App Store server (`http://127.0.0.1:8088`) running inside
 * OneWin10TakeoverHost while Windows 10 Mobile is active.
 *
 * Accessible directly from Microsoft Edge or Browser+ inside Windows 10 Mobile:
 * - Downloads `.appx`, `.appxbundle`, `.msix`, `.msixbundle`, `.xap`, or `.zip` packages over Linux sockets
 * - Writes `.job` files directly to `C:\Data\Programs\W10MSideload\Queue\`
 * - Triggers `setup.exe install-queue` inside the running Windows 10 Mobile session for live installation
 * - Provides a one-tap "Back to One UI" button inside the browser as well.
 */
class OneWin10StoreServer(
    private val driveRoot: File,
    private val onTriggerInstall: () -> Unit,
    private val onReturnToOneUi: () -> Unit,
) {
    private val running = AtomicBoolean(false)
    private val pool = Executors.newCachedThreadPool()
    @Volatile private var server: ServerSocket? = null
    @Volatile private var lastMessage: String = "Ready — tap any app or paste a direct .appx/.xap URL to install."

    fun start(port: Int = 8088) {
        if (!running.compareAndSet(false, true)) return
        pool.execute {
            runCatching {
                val ss = ServerSocket(port, 16, InetAddress.getByName("127.0.0.1"))
                server = ss
                println("[OneWin10Store] Listening on http://127.0.0.1:$port")
                while (running.get()) {
                    val client = ss.accept()
                    pool.execute { handle(client) }
                }
            }.onFailure {
                if (running.get()) System.err.println("[OneWin10Store] Server error: ${it.message}")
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
            val query = fullPath.substringAfter('?', "")

            when (path) {
                "/return" -> {
                    sendHtml(s, "<html><body style='background:#000;color:#fff;font-family:Segoe UI,sans-serif;padding:24px'><h2>Returning to One UI...</h2></body></html>")
                    pool.execute { onReturnToOneUi() }
                }
                "/install" -> {
                    val url = parseQuery(query)["url"].orEmpty().trim()
                    val name = parseQuery(query)["name"].orEmpty().ifBlank { "Package" }
                    if (url.startsWith("http://") || url.startsWith("https://")) {
                        lastMessage = "Downloading $name..."
                        pool.execute { downloadAndQueue(url, name) }
                    } else {
                        lastMessage = "Invalid URL: must start with http:// or https://"
                    }
                    sendRedirect(s, "/")
                }
                else -> {
                    sendHtml(s, renderStorePage())
                }
            }
        }
    }

    private fun downloadAndQueue(urlStr: String, displayName: String) {
        runCatching {
            val sideload = File(driveRoot, "Data/Programs/W10MSideload")
            val queueDir = File(sideload, "Queue").apply { mkdirs() }
            val stageDir = File(sideload, "Stage").apply { mkdirs() }
            val statusDir = File(sideload, "Status").apply { mkdirs() }

            val jobId = "store_${System.currentTimeMillis()}"
            val jobStage = File(stageDir, jobId).apply { mkdirs() }

            val rawName = urlStr.substringAfterLast('/').substringBefore('?').ifBlank { "app.appx" }
            val safeName = rawName.replace(Regex("[^A-Za-z0-9._-]"), "_")
            val dstFile = File(jobStage, safeName)

            val conn = (URL(urlStr).openConnection() as HttpURLConnection).apply {
                instanceFollowRedirects = true
                connectTimeout = 15_000
                readTimeout = 60_000
                setRequestProperty("User-Agent", "OneWin10-Store/1.0")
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
            val mode = when (ext) {
                "appx", "appxbundle", "msix", "msixbundle" -> "add"
                else -> "auto"
            }
            File(statusDir, "$jobId.txt").writeText("state=queued\nstep=queued\nhr=0x00000000\nmethod=$mode\nmessage=Queued $displayName\n")
            File(queueDir, "$jobId.job").writeText("mode=$mode\nfile=$winPath\n")

            lastMessage = "Installing $displayName into Windows 10 Mobile..."
            onTriggerInstall()
        }.onFailure {
            lastMessage = "Error installing $displayName: ${it.message}"
        }
    }

    private fun renderStorePage(): String {
        val status = escapeHtml(lastMessage)
        return """<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>OneWin10 Store</title>
<style>
  body{margin:0;background:#0b0e14;color:#fff;font-family:"Segoe UI",sans-serif;padding:16px}
  .top{display:flex;justify-content:space-between;align-items:center;margin-bottom:14px}
  h1{margin:0;font-size:24px;font-weight:600}
  .accent{color:#4cc2ff}
  .btn{display:inline-block;background:#1c5fd6;color:#fff;text-decoration:none;padding:10px 16px;border-radius:6px;font-weight:600;border:none;font-size:14px}
  .btn-sec{background:#23272f;color:#fff}
  .status{background:#171c26;border-left:4px solid #1c5fd6;padding:12px;margin-bottom:16px;font-size:14px;border-radius:4px}
  .card{background:#171717;border-radius:10px;padding:14px;margin-bottom:12px}
  .card h3{margin:0 0 4px 0;font-size:16px}
  .card p{margin:0 0 10px 0;color:#a6a6a6;font-size:13px}
  input[type=text]{width:100%;box-sizing:border-box;padding:10px;border-radius:6px;border:1px solid #333;background:#0b0e14;color:#fff;font-size:14px;margin-bottom:10px}
</style>
</head>
<body>
  <div class="top">
    <h1>One<span class="accent">Win10</span> Store</h1>
    <a class="btn btn-sec" href="/return">Back to One UI</a>
  </div>
  <div class="status">$status</div>

  <div class="card">
    <h3>Direct .appx / .appxbundle / .xap Installer</h3>
    <p>Paste any direct package URL to download &amp; install straight onto your Windows 10 Mobile Start screen.</p>
    <form action="/install" method="get">
      <input type="text" name="url" placeholder="https://.../App.appxbundle">
      <input type="hidden" name="name" value="Custom App">
      <button class="btn" type="submit">Download &amp; Install</button>
    </form>
  </div>

  <div class="card">
    <h3>Community App Archives (Browse in Edge / Browser+)</h3>
    <p>Browse verified Windows 10 Mobile ARM / ARM64 / Neutral app catalogs:</p>
    <a class="btn" href="https://github.com/basharast/wut/releases">WUT Releases</a>
    <a class="btn btn-sec" href="https://www.appx4fun.com/">AppX4Fun</a>
    <a class="btn btn-sec" href="https://github.com/W10M-Group">W10M Group</a>
  </div>
</body>
</html>"""
    }

    private fun parseQuery(q: String): Map<String, String> = q.split('&')
        .mapNotNull { part ->
            val idx = part.indexOf('=')
            if (idx <= 0) null
            else runCatching {
                URLDecoder.decode(part.substring(0, idx), "UTF-8") to URLDecoder.decode(part.substring(idx + 1), "UTF-8")
            }.getOrNull()
        }.toMap()

    private fun escapeHtml(s: String): String = s
        .replace("&", "&amp;")
        .replace("<", "&lt;")
        .replace(">", "&gt;")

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
