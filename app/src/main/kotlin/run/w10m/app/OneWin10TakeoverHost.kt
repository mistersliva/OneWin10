package run.w10m.app

import android.graphics.PixelFormat
import android.graphics.Rect
import android.net.LocalSocket
import android.net.LocalSocketAddress
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import android.os.Looper
import android.os.ParcelFileDescriptor
import android.os.Process
import android.os.SystemClock
import android.system.Os
import android.view.Surface
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.FileDescriptor
import java.io.FileInputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.channels.FileChannel
import java.util.TimeZone
import java.util.concurrent.CountDownLatch
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicLong
import java.util.concurrent.atomic.AtomicReference

/**
 * Standalone SurfaceFlinger + Linux evdev host for OneWin10's real OneOS takeover mode.
 *
 * Launched via `app_process64` as root AFTER One UI (`zygote` + `system_server`) has been stopped.
 * Creates a fullscreen 120 Hz Surface directly on SurfaceFlinger via SurfaceControl reflection,
 * renders pocketnt's framebuffer via `libw10mscreen.so`, plays audio via `libw10msound.so` (AAudio),
 * reads raw multi-touch & volume keys directly from `/dev/input/event*`, and exits cleanly when
 * Windows shuts down or the user holds Volume Up + Volume Down for 3 seconds (OneOS return combo).
 */
object OneWin10TakeoverHost {
    private val running = AtomicBoolean(true)
    private val exitLatch = CountDownLatch(1)

    @JvmStatic
    fun main(args: Array<String>) {
        if (args.size < 4) {
            System.err.println("usage: OneWin10TakeoverHost <socket> <width> <height> <refreshHz>")
            kotlin.system.exitProcess(2)
        }
        val socketName = args[0]
        val width = args[1].toIntOrNull()?.coerceIn(640, 3840) ?: 1080
        val height = args[2].toIntOrNull()?.coerceIn(800, 3840) ?: 2340
        val refreshHz = args[3].toIntOrNull()?.coerceIn(30, 240) ?: 120
        val drivePath = args.getOrNull(4)

        println("[OneWin10Takeover] Starting SurfaceFlinger host: ${width}x${height} @ ${refreshHz}Hz socket=$socketName")

        @Suppress("DEPRECATION")
        if (Looper.myLooper() == null) Looper.prepareMainLooper()

        val sfLayer = createSurfaceFlingerLayer(width, height, refreshHz)
        if (sfLayer == null) {
            System.err.println("[OneWin10Takeover] FATAL: failed to create SurfaceFlinger SurfaceControl")
            kotlin.system.exitProcess(1)
        }

        val drawThread = HandlerThread("onewin10-draw", Process.THREAD_PRIORITY_URGENT_DISPLAY).apply { start() }
        val drawHandler = Handler(drawThread.looper)
        var nativeWin = 0L
        val openLatch = CountDownLatch(1)
        drawHandler.post {
            nativeWin = Native.open(sfLayer.surface)
            openLatch.countDown()
        }
        openLatch.await()
        if (nativeWin == 0L) {
            System.err.println("[OneWin10Takeover] FATAL: Native.open(surface) returned 0")
            sfLayer.release()
            kotlin.system.exitProcess(1)
        }
        println("[OneWin10Takeover] SurfaceFlinger EGL/AHB window opened (handle=$nativeWin)")

        val outExec = Executors.newSingleThreadExecutor()
        val activeSocket = AtomicReference<LocalSocket?>(null)
        fun sendLine(line: String) {
            if (!running.get()) return
            runCatching {
                outExec.execute {
                    runCatching { activeSocket.get()?.outputStream?.write("$line\n".toByteArray()) }
                }
            }
        }

        // Native SurfaceFlinger "OneWIN" control center overlay (zero crash, live temp, logs, brightness & confirmed Return to One UI)
        val overlayUi = OneWin10OverlayUi(
            width = width,
            height = height,
            refreshHz = refreshHz,
            stageDir = File("/data/local/tmp/onewin10"),
            onConfirmReturnToOneUi = {
                sendLine("X")
                runCatching { Thread.sleep(1500L) }
                running.set(false)
                exitLatch.countDown()
            },
        )

        // Start raw Linux evdev touch + hardware volume key readers
        val inputDevices = discoverInputDevices()
        println("[OneWin10Takeover] Discovered touch=${inputDevices.touchPath} (${inputDevices.maxX}x${inputDevices.maxY}), keys=${inputDevices.keyPaths}")
        inputDevices.touchPath?.let { path ->
            Thread({
                readTouchLoop(path, inputDevices.minX, inputDevices.maxX, inputDevices.minY, inputDevices.maxY, width, height) { ms, fingers ->
                    if (overlayUi.visible) {
                        // Route finger-up taps to the native OneWIN overlay instead of Windows
                        for (f in fingers) {
                            val parts = f.split(' ')
                            if (parts.size == 4 && parts[1] == "u") {
                                overlayUi.onTap(parts[2].toInt(), parts[3].toInt())
                            }
                        }
                    } else {
                        sendLine("T $ms ${fingers.size}" + fingers.joinToString("") { " $it" })
                    }
                }
            }, "onewin10-touch").apply {
                isDaemon = true
                priority = Thread.MAX_PRIORITY
            }.start()
        }

        // Hardware volume key watcher:
        // - Quick press Vol Up + Vol Down together (< 1.5s) -> toggles native OneWIN Control Center overlay!
        // - Hold Vol Up + Vol Down for 3 seconds -> directly returns to One UI!
        val volUpHeld = AtomicBoolean(false)
        val volDownHeld = AtomicBoolean(false)
        val comboSince = AtomicLong(0L)
        val comboTriggeredReturn = AtomicBoolean(false)
        for (keyPath in inputDevices.keyPaths) {
            Thread({
                readKeysLoop(keyPath) { code, down ->
                    if (code == 115) volUpHeld.set(down) // KEY_VOLUMEUP
                    if (code == 114) volDownHeld.set(down) // KEY_VOLUMEDOWN
                    if (volUpHeld.get() && volDownHeld.get()) {
                        comboTriggeredReturn.set(false)
                        comboSince.compareAndSet(0L, SystemClock.uptimeMillis())
                    } else {
                        val startedAt = comboSince.getAndSet(0L)
                        if (startedAt > 0L && !comboTriggeredReturn.get()) {
                            val heldMs = SystemClock.uptimeMillis() - startedAt
                            if (heldMs in 40L..1800L) {
                                println("[OneWin10Takeover] Quick VolUp+VolDown (${heldMs}ms) -> toggling OneWIN overlay")
                                if (overlayUi.visible) overlayUi.hide() else overlayUi.show()
                            }
                        } else if (!overlayUi.visible) {
                            val vk = when (code) {
                                115 -> 0xAF // VK_VOLUME_UP
                                114 -> 0xAE // VK_VOLUME_DOWN
                                else -> 0
                            }
                            if (vk != 0) sendLine("k $vk ${if (down) 1 else 0}")
                        }
                    }
                }
            }, "onewin10-keys").apply { isDaemon = true }.start()
        }

        // Combo watchdog thread (3 seconds of Vol Up + Vol Down -> clean Windows shutdown -> return to One UI)
        Thread({
            while (running.get()) {
                val since = comboSince.get()
                if (since > 0L && volUpHeld.get() && volDownHeld.get() && SystemClock.uptimeMillis() - since >= 3000L) {
                    comboTriggeredReturn.set(true)
                    println("[OneWin10Takeover] Volume Up + Volume Down held for 3s -> returning to One UI")
                    sendLine("X")
                    runCatching { Thread.sleep(1500L) }
                    running.set(false)
                    exitLatch.countDown()
                    break
                }
                runCatching { Thread.sleep(100L) }
            }
        }, "onewin10-combo").apply { isDaemon = true }.start()

        // Battery, Timezone & Wi-Fi/Network telemetry thread (reads Linux sysfs & wlan0 while One UI is stopped)
        val netSeq = AtomicInteger(1)
        val lastBattery = AtomicReference("")
        val lastNet = AtomicReference("")
        val lastWifi = AtomicReference("")
        fun pushTelemetry(force: Boolean) {
            if (!running.get() || activeSocket.get() == null) return
            if (force) {
                runCatching { sendLine("Z ${TimeZone.getDefault().id}") }
            }
            val bat = readBatteryLine()
            if (bat != null && (force || bat != lastBattery.get())) {
                lastBattery.set(bat)
                sendLine(bat)
            }
            val (netLine, wifiLine) = readNetworkAndWifi(netSeq)
            if (force || netLine != lastNet.get()) {
                lastNet.set(netLine)
                sendLine(netLine)
            }
            if (force || wifiLine != lastWifi.get()) {
                lastWifi.set(wifiLine)
                sendLine(wifiLine)
            }
        }
        Thread({
            while (running.get()) {
                runCatching { pushTelemetry(force = false) }
                runCatching { Thread.sleep(3000L) }
            }
        }, "onewin10-telemetry").apply { isDaemon = true }.start()

        // Start built-in OneWIN Control Center & Store server (http://127.0.0.1:8088) directly inside Windows 10 Mobile
        val storeServer = drivePath?.let { path ->
            OneWin10StoreServer(
                driveRoot = File(path),
                stageDir = File("/data/local/tmp/onewin10"),
                width = width,
                height = height,
                refreshHz = refreshHz,
                onTriggerInstall = {
                    sendLine("r\t--no-console\t--system\tC:\\Programs\\W10M\\setup.exe\tinstall-queue")
                },
                onReturnToOneUi = {
                    sendLine("X")
                    runCatching { Thread.sleep(1500L) }
                    running.set(false)
                    exitLatch.countDown()
                },
            ).also { it.start(8088) }
        }

        // Main pocketnt session socket loop
        val changed = Rect()
        val currentFrame = AtomicReference<Frame?>(null)
        var speakerHandle = 0L
        var cameraMem = 0L

        val drawTask = Runnable {
            val part = synchronized(changed) { Rect(changed).also { changed.setEmpty() } }
            val f = currentFrame.get() ?: return@Runnable
            if (nativeWin != 0L && !part.isEmpty) {
                Native.draw(nativeWin, f.memory, f.stride, f.width, f.height, part.left, part.top, part.right, part.bottom)
            }
        }

        Thread({
            var attempts = 0
            while (running.get()) {
                val s = LocalSocket(LocalSocket.SOCKET_STREAM)
                try {
                    s.connect(LocalSocketAddress(socketName, LocalSocketAddress.Namespace.ABSTRACT))
                    activeSocket.set(s)
                    attempts = 0
                    println("[OneWin10Takeover] Connected to pocketnt session socket")
                    s.outputStream.write("z $width $height\n".toByteArray())
                    runCatching { pushTelemetry(force = true) }
                    runCatching {
                        val camLine = TakeoverCam.safeProbe()
                        if (camLine.isNotEmpty()) {
                            println("[OneWin10Takeover] NDK cameras: $camLine")
                            sendLine(camLine)
                            sendLine("Q 1")
                        }
                    }
                    val input = s.inputStream
                    val buf = ByteArrayOutputStream()
                    while (running.get()) {
                        val b = input.read()
                        if (b < 0) break
                        if (b != '\n'.code) {
                            buf.write(b)
                            continue
                        }
                        val line = buf.toString("UTF-8")
                        buf.reset()
                        val fds = runCatching { s.ancillaryFileDescriptors }.getOrNull()
                        val fd0 = fds?.firstOrNull()
                        when {
                            line.startsWith("f ") -> {
                                val p = line.split(' ')
                                if (p.size >= 5 && fd0 != null) {
                                    val fw = p[1].toInt()
                                    val fh = p[2].toInt()
                                    val stride = p[3].toInt()
                                    val offset = p[4].toLong()
                                    val map = FileInputStream(fd0).channel.map(FileChannel.MapMode.READ_ONLY, offset, stride.toLong() * fh)
                                    runCatching { Os.close(fd0) }
                                    currentFrame.set(Frame(fw, fh, stride, map))
                                    synchronized(changed) {
                                        val idle = changed.isEmpty
                                        changed.set(0, 0, fw, fh)
                                        if (idle) drawHandler.post(drawTask)
                                    }
                                }
                            }
                            line.startsWith("d ") -> {
                                val p = line.split(' ')
                                val f = currentFrame.get()
                                if (p.size >= 5 && f != null) {
                                    val x = p[1].toInt().coerceIn(0, f.width)
                                    val y = p[2].toInt().coerceIn(0, f.height)
                                    val rw = p[3].toInt().coerceAtLeast(0)
                                    val rh = p[4].toInt().coerceAtLeast(0)
                                    synchronized(changed) {
                                        val idle = changed.isEmpty
                                        changed.union(x, y, (x + rw).coerceAtMost(f.width), (y + rh).coerceAtMost(f.height))
                                        if (idle && !changed.isEmpty) drawHandler.post(drawTask)
                                    }
                                }
                            }
                            line.startsWith("c ") -> {
                                if (fd0 != null) {
                                    val dupFd = ParcelFileDescriptor.dup(fd0).detachFd()
                                    runCatching { Os.close(fd0) }
                                    TakeoverCam.safeStop()
                                    if (cameraMem != 0L) Pictures.close(cameraMem)
                                    cameraMem = Pictures.open(dupFd)
                                }
                                if (line == "c ask") {
                                    sendLine("Q 1")
                                } else {
                                    val p = line.split(' ').drop(1).mapNotNull { it.toIntOrNull() }
                                    TakeoverCam.safeStop()
                                    if (p.size == 5 && cameraMem != 0L) {
                                        val ok = TakeoverCam.safeStart(p[1], p[2], p[3], p[0], cameraMem)
                                        sendLine("S ${p[0]} ${if (ok) 2 else 4}")
                                    }
                                }
                            }
                            line.startsWith("a ") -> {
                                if (fd0 != null) {
                                    val dupFd = ParcelFileDescriptor.dup(fd0).detachFd()
                                    runCatching { Os.close(fd0) }
                                    if (speakerHandle != 0L) Speaker.close(speakerHandle)
                                    speakerHandle = Speaker.open(dupFd)
                                    if (speakerHandle != 0L) Speaker.loudness(speakerHandle, 100)
                                } else if (speakerHandle != 0L) {
                                    val on = line.getOrNull(2) == '1'
                                    Speaker.loudness(speakerHandle, if (on) 100 else 0)
                                }
                            }
                            line.startsWith("s A settings") -> {
                                // "OneWIN" tile tapped inside Windows 10 Mobile -> show native SurfaceFlinger OneWIN Control Center!
                                println("[OneWin10Takeover] OneWIN tile tapped -> showing native OneWIN overlay")
                                overlayUi.show()
                            }
                            line.startsWith("s W look") -> {
                                runCatching { pushTelemetry(force = true) }
                            }
                            line.startsWith("s W panel") -> {
                                sendLine("W back")
                            }
                            line.startsWith("x ") -> {
                                val restart = line.trim().endsWith("1")
                                println("[OneWin10Takeover] pocketnt ended (restart=$restart)")
                                if (!restart) {
                                    running.set(false)
                                    exitLatch.countDown()
                                }
                            }
                            else -> {
                                fds?.forEach { runCatching { Os.close(it) } }
                            }
                        }
                    }
                } catch (_: Throwable) {
                    attempts++
                    if (attempts > 120) {
                        System.err.println("[OneWin10Takeover] Could not connect to pocketnt after 30s, exiting")
                        running.set(false)
                        exitLatch.countDown()
                        break
                    }
                    runCatching { Thread.sleep(250L) }
                } finally {
                    activeSocket.set(null)
                    runCatching { s.close() }
                }
            }
        }, "onewin10-link").start()

        exitLatch.await()

        println("[OneWin10Takeover] Cleaning up SurfaceFlinger layer and audio")
        TakeoverCam.safeStop()
        if (cameraMem != 0L) runCatching { Pictures.close(cameraMem) }
        overlayUi.release()
        storeServer?.stop()
        if (speakerHandle != 0L) runCatching { Speaker.close(speakerHandle) }
        val closeLatch = CountDownLatch(1)
        drawHandler.post {
            if (nativeWin != 0L) {
                Native.close(nativeWin)
                nativeWin = 0L
            }
            closeLatch.countDown()
        }
        closeLatch.await()
        drawThread.quitSafely()
        sfLayer.release()
        outExec.shutdownNow()
        kotlin.system.exitProcess(0)
    }

    private class SfLayer(val surfaceControl: Any, val surface: Surface) {
        fun release() {
            runCatching { surface.release() }
            runCatching {
                val txCls = Class.forName("android.view.SurfaceControl\$Transaction")
                val tx = txCls.getDeclaredConstructor().newInstance()
                txCls.getMethod("remove", Class.forName("android.view.SurfaceControl")).invoke(tx, surfaceControl)
                txCls.getMethod("apply").invoke(tx)
                txCls.getMethod("close").invoke(tx)
            }
            runCatching {
                Class.forName("android.view.SurfaceControl").getMethod("release").invoke(surfaceControl)
            }
        }
    }

    /** Creates a top-most fullscreen SurfaceControl directly on SurfaceFlinger (works with zygote stopped). */
    private fun createSurfaceFlingerLayer(width: Int, height: Int, refreshHz: Int): SfLayer? = runCatching {
        val scCls = Class.forName("android.view.SurfaceControl")
        val builderCls = Class.forName("android.view.SurfaceControl\$Builder")
        val txCls = Class.forName("android.view.SurfaceControl\$Transaction")

        val builder = builderCls.getDeclaredConstructor().newInstance()
        builderCls.getMethod("setName", String::class.java).invoke(builder, "OneWin10")
        builderCls.getMethod("setBufferSize", Int::class.javaPrimitiveType, Int::class.javaPrimitiveType).invoke(builder, width, height)
        runCatching {
            builderCls.getMethod("setFormat", Int::class.javaPrimitiveType).invoke(builder, PixelFormat.RGBX_8888)
        }
        runCatching {
            builderCls.getMethod("setBLASTLayer").invoke(builder)
        }
        val sc = builderCls.getMethod("build").invoke(builder) ?: return null

        val tx = txCls.getDeclaredConstructor().newInstance()
        runCatching { txCls.getMethod("setLayer", scCls, Int::class.javaPrimitiveType).invoke(tx, sc, 0x3FFFFFFF) }
        runCatching { txCls.getMethod("setBufferSize", scCls, Int::class.javaPrimitiveType, Int::class.javaPrimitiveType).invoke(tx, sc, width, height) }
        runCatching { txCls.getMethod("setPosition", scCls, Float::class.javaPrimitiveType, Float::class.javaPrimitiveType).invoke(tx, sc, 0f, 0f) }
        runCatching { txCls.getMethod("setAlpha", scCls, Float::class.javaPrimitiveType).invoke(tx, sc, 1.0f) }
        runCatching { txCls.getMethod("show", scCls).invoke(tx, sc) }
        txCls.getMethod("apply").invoke(tx)
        runCatching { txCls.getMethod("close").invoke(tx) }

        val surface = Surface::class.java.getConstructor(scCls).newInstance(sc)
        if (Build.VERSION.SDK_INT >= 31) {
            runCatching {
                surface.setFrameRate(
                    refreshHz.toFloat(),
                    if (refreshHz >= 90) Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE else Surface.FRAME_RATE_COMPATIBILITY_DEFAULT,
                    Surface.CHANGE_FRAME_RATE_ALWAYS,
                )
            }
        }
        SfLayer(sc, surface)
    }.onFailure { it.printStackTrace() }.getOrNull()

    private data class InputDevices(
        val touchPath: String?,
        val minX: Int,
        val maxX: Int,
        val minY: Int,
        val maxY: Int,
        val keyPaths: List<String>,
    )

    /** Discovers touchscreen (ABS_MT_POSITION_X/Y) and volume key evdev nodes using Android's `getevent -lp`. */
    private fun discoverInputDevices(): InputDevices {
        val out = runCatching {
            ProcessBuilder("/system/bin/getevent", "-lp").redirectErrorStream(true).start().inputStream.bufferedReader().readText()
        }.getOrDefault("")

        var currentDev: String? = null
        var currentName = ""
        var hasMtX = false
        var hasMtY = false
        var minX = 0; var maxX = 0; var minY = 0; var maxY = 0
        var hasVol = false

        var bestTouch: String? = null
        var bestScore = -1
        var bestMinX = 0; var bestMaxX = 1080; var bestMinY = 0; var bestMaxY = 2340
        val keyDevs = mutableListOf<String>()

        fun flush() {
            val dev = currentDev ?: return
            if (hasMtX && hasMtY && maxX > minX && maxY > minY) {
                val lower = currentName.lowercase()
                val score = when {
                    lower.contains("touchscreen") || lower.contains("fts") || lower.contains("goodix") || lower.contains("synaptics") -> 100
                    lower.contains("touchpad") || lower.contains("mouse") || lower.contains("pen") -> 1
                    else -> 50
                }
                if (score > bestScore) {
                    bestScore = score
                    bestTouch = dev; bestMinX = minX; bestMaxX = maxX; bestMinY = minY; bestMaxY = maxY
                }
            }
            if (hasVol) keyDevs += dev
        }

        val minRx = Regex("min\\s+(-?\\d+)")
        val maxRx = Regex("max\\s+(-?\\d+)")

        for (raw in out.lineSequence()) {
            val line = raw.trim()
            if (line.startsWith("add device ")) {
                flush()
                currentDev = line.substringAfter(": ").trim()
                currentName = ""
                hasMtX = false; hasMtY = false; minX = 0; maxX = 0; minY = 0; maxY = 0; hasVol = false
            } else if (line.startsWith("name:")) {
                currentName = line.substringAfter("name:").trim().trim('"')
            } else if (line.contains("ABS_MT_POSITION_X")) {
                hasMtX = true
                minX = minRx.find(line)?.groupValues?.get(1)?.toIntOrNull() ?: 0
                maxX = maxRx.find(line)?.groupValues?.get(1)?.toIntOrNull() ?: 0
            } else if (line.contains("ABS_MT_POSITION_Y")) {
                hasMtY = true
                minY = minRx.find(line)?.groupValues?.get(1)?.toIntOrNull() ?: 0
                maxY = maxRx.find(line)?.groupValues?.get(1)?.toIntOrNull() ?: 0
            } else if (line.contains("KEY_VOLUMEUP") || line.contains("KEY_VOLUMEDOWN")) {
                hasVol = true
            }
        }
        flush()
        return InputDevices(bestTouch, bestMinX, bestMaxX, bestMinY, bestMaxY, keyDevs.distinct())
    }

    /** Reads Linux MT Protocol B events (24-byte `struct input_event` on arm64) and emits Windows touch frames. */
    private fun readTouchLoop(
        path: String,
        minX: Int,
        maxX: Int,
        minY: Int,
        maxY: Int,
        screenW: Int,
        screenH: Int,
        onTouch: (ms: Long, fingers: List<String>) -> Unit,
    ) {
        val spanX = (maxX - minX).coerceAtLeast(1)
        val spanY = (maxY - minY).coerceAtLeast(1)
        val active = BooleanArray(10)
        val trackId = IntArray(10) { -1 }
        val posX = IntArray(10)
        val posY = IntArray(10)
        val slotState = CharArray(10) { 'm' }
        var slot = 0
        var dirty = false

        val raw = ByteArray(24)
        val bb = ByteBuffer.wrap(raw).order(ByteOrder.LITTLE_ENDIAN)

        runCatching {
            FileInputStream(path).use { fis ->
                while (running.get()) {
                    var read = 0
                    while (read < 24) {
                        val n = fis.read(raw, read, 24 - read)
                        if (n <= 0) return@use
                        read += n
                    }
                    val type = bb.getShort(16).toInt() and 0xFFFF
                    val code = bb.getShort(18).toInt() and 0xFFFF
                    val value = bb.getInt(20)

                    when (type) {
                        3 -> when (code) { // EV_ABS
                            0x2F -> slot = value.coerceIn(0, 9) // ABS_MT_SLOT
                            0x39 -> { // ABS_MT_TRACKING_ID
                                if (value >= 0) {
                                    active[slot] = true
                                    trackId[slot] = value
                                    slotState[slot] = 'd'
                                    dirty = true
                                } else if (active[slot]) {
                                    slotState[slot] = 'u'
                                    dirty = true
                                }
                            }
                            0x35 -> { // ABS_MT_POSITION_X
                                posX[slot] = ((value - minX).toLong() * screenW / spanX).toInt().coerceIn(0, screenW - 1)
                                dirty = true
                            }
                            0x36 -> { // ABS_MT_POSITION_Y
                                posY[slot] = ((value - minY).toLong() * screenH / spanY).toInt().coerceIn(0, screenH - 1)
                                dirty = true
                            }
                        }
                        0 -> if (code == 0 && dirty) { // EV_SYN / SYN_REPORT
                            dirty = false
                            val fingers = ArrayList<String>(4)
                            for (i in 0 until 10) {
                                if (!active[i]) continue
                                val st = slotState[i]
                                fingers += "$i $st ${posX[i]} ${posY[i]}"
                                if (st == 'u') {
                                    active[i] = false
                                    trackId[i] = -1
                                    slotState[i] = 'm'
                                } else if (st == 'd') {
                                    slotState[i] = 'm'
                                }
                            }
                            if (fingers.isNotEmpty()) {
                                onTouch(SystemClock.uptimeMillis(), fingers)
                            }
                        }
                    }
                }
            }
        }
    }

    /** Reads battery percentage & charging status directly from Linux sysfs (`/sys/class/power_supply/battery`). */
    private fun readBatteryLine(): String? = runCatching {
        val base = File("/sys/class/power_supply/battery")
        val capFile = File(base, "capacity")
        if (!capFile.isFile) return null
        val pct = capFile.readText().trim().toIntOrNull()?.coerceIn(0, 100) ?: return null
        val status = runCatching { File(base, "status").readText().trim().lowercase() }.getOrDefault("")
        val charging = status == "charging"
        val plugged = charging || status == "full" ||
            runCatching { File("/sys/class/power_supply/usb/online").readText().trim() == "1" }.getOrDefault(false) ||
            runCatching { File("/sys/class/power_supply/ac/online").readText().trim() == "1" }.getOrDefault(false)
        "B $pct ${if (plugged) 1 else 0} ${if (charging) 1 else 0}"
    }.getOrNull()

    /** Reads Wi-Fi / mobile interface state + full nearby Wi-Fi scan list from snapshot/wpa_cli. */
    private fun readNetworkAndWifi(seq: AtomicInteger): Pair<String, String> {
        val operUp = runCatching { File("/sys/class/net/wlan0/operstate").readText().trim() == "up" }.getOrDefault(false)
        val hasWlanIp = runCatching {
            ProcessBuilder("/system/bin/sh", "-c", "ip -4 addr show wlan0 2>/dev/null").start().inputStream.bufferedReader().readText().contains("inet ")
        }.getOrDefault(false)
        val wlanUp = operUp || hasWlanIp
        var connectedSsid = ""
        var connectedRssi = -55
        var connectedFreq = 5180

        if (wlanUp) {
            runCatching {
                val stText = File("/data/local/tmp/onewin10/wifi_status.txt").takeIf { it.isFile }?.readText().orEmpty()
                Regex("SSID:\\s*\"([^\"]+)\"").find(stText)?.groupValues?.get(1)?.takeIf { it.isNotBlank() }?.let { connectedSsid = it }
                Regex("RSSI:\\s*(-?\\d+)").find(stText)?.groupValues?.get(1)?.toIntOrNull()?.let { connectedRssi = it }
                Regex("Frequency:\\s*(\\d+)").find(stText)?.groupValues?.get(1)?.toIntOrNull()?.let { connectedFreq = it }
            }
            if (connectedSsid.isEmpty()) connectedSsid = "Wi-Fi"
        }

        // Parse nearby Wi-Fi scan results captured from `cmd wifi list-scan-results` before stopping zygote
        val networks = LinkedHashMap<String, Triple<Int, Int, Int>>() // ssid -> (sec, rssi, freq)
        if (wlanUp && connectedSsid.isNotEmpty()) {
            networks[connectedSsid] = Triple(1, connectedRssi, connectedFreq)
        }
        runCatching {
            val scanFile = File("/data/local/tmp/onewin10/wifi_scan.txt")
            if (scanFile.isFile) {
                val rx = Regex("^\\s*[0-9a-fA-F:]{17}\\s+(\\d+)\\s+(-?\\d+)\\S*\\s+\\S+\\s+(.*?)\\s+(\\[.+\\])\\s*$")
                for (line in scanFile.readLines()) {
                    val m = rx.find(line) ?: continue
                    val freq = m.groupValues[1].toIntOrNull() ?: 2412
                    val rssi = m.groupValues[2].toIntOrNull() ?: -75
                    val ssid = m.groupValues[3].trim()
                    val flags = m.groupValues[4]
                    if (ssid.isEmpty()) continue
                    val sec = when {
                        flags.contains("EAP") -> 2
                        flags.contains("WPA") || flags.contains("RSN") || flags.contains("WEP") -> 1
                        else -> 0
                    }
                    val prev = networks[ssid]
                    if (prev == null || rssi > prev.second) {
                        networks[ssid] = Triple(sec, rssi, freq)
                    }
                }
            }
        }

        val wifiLine = if (networks.isNotEmpty()) {
            val sb = StringBuilder("W 1")
            for ((ssid, info) in networks.entries.take(24)) {
                val used = if (wlanUp && ssid == connectedSsid) 1 else 0
                val hex = ssid.toByteArray(Charsets.UTF_8).joinToString("") { "%02x".format(it) }
                sb.append(" $used ${info.first} ${info.second} ${info.third} $hex")
            }
            sb.toString()
        } else if (wlanUp) {
            val hex = connectedSsid.toByteArray(Charsets.UTF_8).joinToString("") { "%02x".format(it) }
            "W 1 1 1 $connectedRssi $connectedFreq $hex"
        } else {
            "W 0"
        }

        if (wlanUp) {
            return "N wifi 0 1 wlan0 ${seq.get()}" to wifiLine
        }
        val cellIface = listOf("rmnet_data0", "rmnet_data1", "rmnet0", "ccmni0").firstOrNull { iface ->
            runCatching { File("/sys/class/net/$iface/operstate").readText().trim() == "up" }.getOrDefault(false)
        }
        if (cellIface != null) {
            return "N cell 1 1 $cellIface ${seq.get()}" to wifiLine
        }
        return "N none 0 0 - ${seq.get()}" to wifiLine
    }

    /** Reads Linux EV_KEY hardware events (Volume Up/Down) from `/dev/input/event*`. */
    private fun readKeysLoop(path: String, onKey: (code: Int, down: Boolean) -> Unit) {
        val raw = ByteArray(24)
        val bb = ByteBuffer.wrap(raw).order(ByteOrder.LITTLE_ENDIAN)
        runCatching {
            FileInputStream(path).use { fis ->
                while (running.get()) {
                    var read = 0
                    while (read < 24) {
                        val n = fis.read(raw, read, 24 - read)
                        if (n <= 0) return@use
                        read += n
                    }
                    val type = bb.getShort(16).toInt() and 0xFFFF
                    val code = bb.getShort(18).toInt() and 0xFFFF
                    val value = bb.getInt(20)
                    if (type == 1 && (value == 0 || value == 1)) { // EV_KEY
                        onKey(code, value == 1)
                    }
                }
            }
        }
    }
}
