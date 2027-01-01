package run.w10m.app

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.PixelFormat
import android.graphics.RectF
import android.graphics.Typeface
import android.view.Surface
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * Native SurfaceFlinger overlay UI for the in-Windows "OneWIN" control center.
 *
 * Uses the EXACT same proven `Native.open(surface)` + `Native.draw(...)` EGL/AHB pipeline that
 * renders Windows 10 Mobile on Android 17 / One UI 9 — rendering into an offscreen ARGB Bitmap
 * and blitting directly to the top SurfaceFlinger layer (zero `lockCanvas` / BLAST crashes).
 */
class OneWin10OverlayUi(
    private val width: Int,
    private val height: Int,
    private val refreshHz: Int,
    private val stageDir: File,
    private val onConfirmReturnToOneUi: () -> Unit,
) {
    private var sc: Any? = null
    private var surface: Surface? = null
    private var nativeWin: Long = 0L
    private var bitmap: Bitmap? = null
    private var pixelBuf: ByteBuffer? = null
    private var intPixels: IntArray? = null

    @Volatile var visible: Boolean = false
        private set

    private var confirmingReturn = false
    private var statusBanner = "OneWIN · Store active at http://127.0.0.1:8088"
    private val buttons = mutableListOf<Btn>()

    private data class Btn(val rect: RectF, val label: String, val fill: Int, val onClick: () -> Unit)

    @Synchronized
    fun show() {
        runCatching {
            if (visible) {
                render()
                return
            }
            confirmingReturn = false
            if (nativeWin == 0L) createLayer()
            if (nativeWin == 0L) {
                System.err.println("[OneWIN-Overlay] Cannot show: nativeWin == 0")
                visible = false
                return
            }
            setLayerVisible(true)
            if (render()) {
                visible = true
                println("[OneWIN-Overlay] Overlay visible!")
            } else {
                setLayerVisible(false)
                visible = false
            }
        }.onFailure {
            System.err.println("[OneWIN-Overlay] show() error: $it")
            it.printStackTrace()
            visible = false
        }
    }

    @Synchronized
    fun hide() {
        visible = false
        confirmingReturn = false
        setLayerVisible(false)
    }

    @Synchronized
    fun release() {
        visible = false
        if (nativeWin != 0L) {
            runCatching { Native.close(nativeWin) }
            nativeWin = 0L
        }
        runCatching { bitmap?.recycle() }
        bitmap = null
        pixelBuf = null
        intPixels = null
        runCatching { surface?.release() }
        surface = null
        sc?.let { ctrl ->
            runCatching {
                val txCls = Class.forName("android.view.SurfaceControl\$Transaction")
                val tx = txCls.getDeclaredConstructor().newInstance()
                txCls.getMethod("remove", Class.forName("android.view.SurfaceControl")).invoke(tx, ctrl)
                txCls.getMethod("apply").invoke(tx)
                txCls.getMethod("close").invoke(tx)
            }
            runCatching { Class.forName("android.view.SurfaceControl").getMethod("release").invoke(ctrl) }
        }
        sc = null
    }

    fun onTap(x: Int, y: Int) {
        if (!visible) return
        val hit = synchronized(buttons) {
            buttons.firstOrNull { it.rect.contains(x.toFloat(), y.toFloat()) }
        }
        if (hit != null) {
            println("[OneWIN-Overlay] Button tapped: ${hit.label}")
            runCatching { hit.onClick.invoke() }.onFailure { it.printStackTrace() }
        }
    }

    private fun createLayer() {
        runCatching {
            val scCls = Class.forName("android.view.SurfaceControl")
            val builderCls = Class.forName("android.view.SurfaceControl\$Builder")
            val txCls = Class.forName("android.view.SurfaceControl\$Transaction")

            val builder = builderCls.getDeclaredConstructor().newInstance()
            builderCls.getMethod("setName", String::class.java).invoke(builder, "OneWIN-Overlay")
            builderCls.getMethod("setBufferSize", Int::class.javaPrimitiveType, Int::class.javaPrimitiveType).invoke(builder, width, height)
            runCatching { builderCls.getMethod("setFormat", Int::class.javaPrimitiveType).invoke(builder, PixelFormat.RGBX_8888) }
            runCatching { builderCls.getMethod("setBLASTLayer").invoke(builder) }
            val ctrl = builderCls.getMethod("build").invoke(builder) ?: return

            val tx = txCls.getDeclaredConstructor().newInstance()
            runCatching { txCls.getMethod("setLayer", scCls, Int::class.javaPrimitiveType).invoke(tx, ctrl, 0x7FFFFFFE) }
            runCatching { txCls.getMethod("setBufferSize", scCls, Int::class.javaPrimitiveType, Int::class.javaPrimitiveType).invoke(tx, ctrl, width, height) }
            runCatching { txCls.getMethod("setPosition", scCls, Float::class.javaPrimitiveType, Float::class.javaPrimitiveType).invoke(tx, ctrl, 0f, 0f) }
            runCatching { txCls.getMethod("setAlpha", scCls, Float::class.javaPrimitiveType).invoke(tx, ctrl, 1.0f) }
            txCls.getMethod("apply").invoke(tx)
            runCatching { txCls.getMethod("close").invoke(tx) }

            val s = Surface::class.java.getConstructor(scCls).newInstance(ctrl)
            val win = Native.open(s)
            if (win == 0L) {
                s.release()
                System.err.println("[OneWIN-Overlay] Native.open() returned 0")
                return
            }
            sc = ctrl
            surface = s
            nativeWin = win
            bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
            intPixels = IntArray(width * height)
            pixelBuf = ByteBuffer.allocateDirect(width * height * 4).order(ByteOrder.LITTLE_ENDIAN)
            println("[OneWIN-Overlay] Native EGL/AHB overlay created (win=$win)")
        }.onFailure {
            System.err.println("[OneWIN-Overlay] createLayer failed: $it")
            it.printStackTrace()
        }
    }

    private fun setLayerVisible(show: Boolean) {
        val ctrl = sc ?: return
        runCatching {
            val scCls = Class.forName("android.view.SurfaceControl")
            val txCls = Class.forName("android.view.SurfaceControl\$Transaction")
            val tx = txCls.getDeclaredConstructor().newInstance()
            txCls.getMethod(if (show) "show" else "hide", scCls).invoke(tx, ctrl)
            txCls.getMethod("apply").invoke(tx)
            runCatching { txCls.getMethod("close").invoke(tx) }
        }
    }

    @Synchronized
    fun render(): Boolean = runCatching {
        val bmp = bitmap ?: return false
        val ints = intPixels ?: return false
        val buf = pixelBuf ?: return false
        if (nativeWin == 0L) return false

        val canvas = Canvas(bmp)
        val scScale = width / 360f
        fun px(dp: Float) = dp * scScale

        val boldTf = runCatching {
            listOf("/system/fonts/Roboto-Bold.ttf", "/system/fonts/Roboto-Medium.ttf", "/system/fonts/Roboto-Regular.ttf")
                .firstOrNull { File(it).isFile }?.let { Typeface.createFromFile(it) }
        }.getOrNull()
        val regTf = runCatching {
            listOf("/system/fonts/Roboto-Regular.ttf", "/system/fonts/DroidSans.ttf")
                .firstOrNull { File(it).isFile }?.let { Typeface.createFromFile(it) }
        }.getOrNull()
        val monoTf = runCatching {
            listOf("/system/fonts/DroidSansMono.ttf", "/system/fonts/Roboto-Regular.ttf")
                .firstOrNull { File(it).isFile }?.let { Typeface.createFromFile(it) }
        }.getOrNull()

        val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = 0xFF090B10.toInt() }
        val cardPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = 0xFF161618.toInt() }
        val tilePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = 0xFF23272F.toInt() }
        val titlePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.WHITE
            textSize = px(26f)
            if (boldTf != null) typeface = boldTf
            isFakeBoldText = true
        }
        val blueTitlePaint = Paint(titlePaint).apply { color = 0xFF2F6FE0.toInt() }
        val hPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.WHITE
            textSize = px(16f)
            if (boldTf != null) typeface = boldTf
            isFakeBoldText = true
        }
        val mutedPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = 0xFFA0A0A4.toInt()
            textSize = px(12.5f)
            if (regTf != null) typeface = regTf
        }
        val valPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.WHITE
            textSize = px(17.5f)
            if (boldTf != null) typeface = boldTf
            isFakeBoldText = true
        }
        val logPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = 0xFFD0DAE8.toInt()
            textSize = px(10.5f)
            if (monoTf != null) typeface = monoTf
        }
        val btnTextPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.WHITE
            textSize = px(14.5f)
            if (boldTf != null) typeface = boldTf
            isFakeBoldText = true
            textAlign = Paint.Align.CENTER
        }

        canvas.drawRect(0f, 0f, width.toFloat(), height.toFloat(), bgPaint)

        val pad = px(18f)
        val newButtons = mutableListOf<Btn>()

        fun drawBtn(rect: RectF, label: String, fill: Int, onClick: () -> Unit) {
            val p = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = fill }
            canvas.drawRoundRect(rect, px(22f), px(22f), p)
            val ty = rect.centerY() - (btnTextPaint.descent() + btnTextPaint.ascent()) / 2f
            canvas.drawText(label, rect.centerX(), ty, btnTextPaint)
            newButtons += Btn(rect, label, fill, onClick)
        }

        var y = px(48f)
        canvas.drawText("One", pad, y, titlePaint)
        canvas.drawText("WIN", pad + titlePaint.measureText("One"), y, blueTitlePaint)

        val closeRect = RectF(width - pad - px(122f), y - px(26f), width - pad, y + px(12f))
        drawBtn(closeRect, "Back to Win10", 0xFF333336.toInt()) { hide() }
        y += px(24f)

        canvas.drawText(statusBanner, pad, y, mutedPaint)
        y += px(18f)

        if (confirmingReturn) {
            val cRect = RectF(pad, y + px(40f), width - pad, y + px(270f))
            canvas.drawRoundRect(cRect, px(24f), px(24f), cardPaint)
            canvas.drawText("Return to One UI?", cRect.left + px(20f), cRect.top + px(42f), titlePaint)
            canvas.drawText("Windows 10 Mobile will shut down cleanly", cRect.left + px(20f), cRect.top + px(74f), mutedPaint)
            canvas.drawText("and Samsung One UI will restart.", cRect.left + px(20f), cRect.top + px(94f), mutedPaint)

            drawBtn(
                RectF(cRect.left + px(20f), cRect.top + px(125f), cRect.right - px(20f), cRect.top + px(173f)),
                "Yes, Return to One UI",
                0xFFC42B22.toInt(),
            ) {
                statusBanner = "Returning to One UI…"
                confirmingReturn = false
                render()
                onConfirmReturnToOneUi()
            }
            drawBtn(
                RectF(cRect.left + px(20f), cRect.top + px(185f), cRect.right - px(20f), cRect.top + px(231f)),
                "Cancel",
                0xFF333336.toInt(),
            ) {
                confirmingReturn = false
                render()
            }
        } else {
            val (batPct, batStatus, batTemp) = readBattery()
            val cpuTemp = readCpuTemp()
            val card1 = RectF(pad, y, width - pad, y + px(152f))
            canvas.drawRoundRect(card1, px(22f), px(22f), cardPaint)
            canvas.drawText("System Telemetry", card1.left + px(16f), card1.top + px(28f), hPaint)

            val colW = (card1.width() - px(42f)) / 2f
            val tTop1 = card1.top + px(40f)
            val tH = px(46f)
            fun drawTile(col: Int, row: Int, lbl: String, v: String) {
                val tx = card1.left + px(16f) + col * (colW + px(10f))
                val ty = tTop1 + row * (tH + px(8f))
                canvas.drawRoundRect(RectF(tx, ty, tx + colW, ty + tH), px(12f), px(12f), tilePaint)
                canvas.drawText(lbl, tx + px(10f), ty + px(16f), mutedPaint)
                canvas.drawText(v, tx + px(10f), ty + px(37f), valPaint)
            }
            drawTile(0, 0, "CPU Temp", cpuTemp?.let { String.format(java.util.Locale.ROOT, "%.1f °C", it) } ?: "N/A")
            drawTile(1, 0, "Battery Temp", batTemp?.let { String.format(java.util.Locale.ROOT, "%.1f °C", it) } ?: "N/A")
            drawTile(0, 1, "Battery", if (batPct >= 0) "$batPct% ($batStatus)" else "N/A")
            drawTile(1, 1, "Display", "${width}×${height} · ${refreshHz} Hz")
            y = card1.bottom + px(12f)

            val card2 = RectF(pad, y, width - pad, y + px(92f))
            canvas.drawRoundRect(card2, px(22f), px(22f), cardPaint)
            canvas.drawText("Display Brightness", card2.left + px(16f), card2.top + px(28f), hPaint)
            val bW = (card2.width() - px(52f)) / 4f
            val presets = intArrayOf(25, 50, 75, 100)
            for (i in presets.indices) {
                val bx = card2.left + px(16f) + i * (bW + px(6.5f))
                val pct = presets[i]
                drawBtn(RectF(bx, card2.top + px(40f), bx + bW, card2.top + px(78f)), "$pct%", 0xFF23272F.toInt()) {
                    setBrightness(pct)
                    statusBanner = "Brightness set to $pct%"
                    render()
                }
            }
            y = card2.bottom + px(12f)

            val bottomReserve = px(82f)
            val card3Bottom = (height - bottomReserve - px(12f)).coerceAtLeast(y + px(140f))
            val card3 = RectF(pad, y, width - pad, card3Bottom)
            canvas.drawRoundRect(card3, px(22f), px(22f), cardPaint)
            canvas.drawText("Live Logs", card3.left + px(16f), card3.top + px(28f), hPaint)
            drawBtn(
                RectF(card3.right - px(96f), card3.top + px(8f), card3.right - px(12f), card3.top + px(36f)),
                "Refresh",
                0xFF23272F.toInt(),
            ) { render() }

            val lines = collectRecentLogs(18)
            var ly = card3.top + px(54f)
            val lineStep = px(14f)
            for (ln in lines) {
                if (ly > card3.bottom - px(10f)) break
                val clipped = if (ln.length > 52) ln.substring(0, 52) + "…" else ln
                canvas.drawText(clipped, card3.left + px(14f), ly, logPaint)
                ly += lineStep
            }

            drawBtn(
                RectF(pad, height - px(74f), width - pad, height - px(22f)),
                "Return to One UI",
                0xFF2F6FE0.toInt(),
            ) {
                confirmingReturn = true
                render()
            }
        }

        // Convert Android ARGB_8888 ints (little-endian = B,G,R,A bytes, exact format expected by Native.draw!)
        bmp.getPixels(ints, 0, width, 0, 0, width, height)
        buf.clear()
        buf.asIntBuffer().put(ints)
        val rc = Native.draw(nativeWin, buf, width * 4, width, height, 0, 0, width, height)

        synchronized(buttons) {
            buttons.clear()
            buttons.addAll(newButtons)
        }
        rc >= 0
    }.onFailure {
        System.err.println("[OneWIN-Overlay] render() exception: $it")
        it.printStackTrace()
    }.getOrDefault(false)

    private fun collectRecentLogs(maxLines: Int): List<String> {
        val out = mutableListOf<String>()
        for (name in listOf("session.log", "host.log", "kernel.log")) {
            val f = File(stageDir, name)
            if (!f.isFile) continue
            val lines = runCatching { f.readLines() }.getOrDefault(emptyList())
            out += "[$name]"
            out += lines.takeLast(5)
        }
        return out.takeLast(maxLines)
    }

    private fun readBattery(): Triple<Int, String, Double?> {
        val base = File("/sys/class/power_supply/battery")
        val pct = runCatching { File(base, "capacity").readText().trim().toInt() }.getOrDefault(-1)
        val st = runCatching { File(base, "status").readText().trim() }.getOrDefault("")
        val temp = runCatching { File(base, "temp").readText().trim().toInt() / 10.0 }.getOrNull()
        return Triple(pct, st, temp)
    }

    private fun readCpuTemp(): Double? = runCatching {
        val zones = File("/sys/class/thermal").listFiles()?.filter { it.name.startsWith("thermal_zone") }.orEmpty()
        var best: Double? = null
        for (z in zones) {
            val t = runCatching { File(z, "type").readText().trim().lowercase() }.getOrDefault("")
            if (t.contains("cpu") || t.contains("soc") || t.contains("tsens") || t.contains("ap")) {
                val raw = runCatching { File(z, "temp").readText().trim().toDouble() }.getOrNull() ?: continue
                val c = if (raw > 200) raw / 1000.0 else raw
                if (c in 15.0..115.0 && (best == null || c > best)) best = c
            }
        }
        best
    }.getOrNull()

    private fun setBrightness(pct: Int) {
        runCatching {
            val dirs = listOf(
                File("/sys/class/backlight/panel0-backlight"),
                File("/sys/class/backlight/panel"),
                File("/sys/class/leds/lcd-backlight"),
            ) + (File("/sys/class/backlight").listFiles()?.toList().orEmpty())
            val dir = dirs.firstOrNull { File(it, "brightness").isFile } ?: return
            val max = runCatching { File(dir, "max_brightness").readText().trim().toInt() }.getOrDefault(255).coerceAtLeast(1)
            File(dir, "brightness").writeText("${(max * pct / 100).coerceIn(1, max)}\n")
        }
    }
}
