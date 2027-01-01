package run.w10m.app

import android.graphics.PixelFormat
import android.view.Surface
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * 100% pure-Kotlin software SurfaceFlinger overlay UI for the in-Windows "OneWIN" control center.
 *
 * ZERO dependency on Android `Canvas`, `Paint`, `Typeface`, `Bitmap`, or `libhwui.so` (which
 * aborts with `Assertion failed: src == nullptr && gDefaultTypeface == nullptr` in standalone
 * `app_process64` without zygote font preloading). Renders directly into a little-endian BGRA
 * `ByteBuffer` and blits via the proven `Native.open(surface)` + `Native.draw(...)` EGL/AHB path.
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
    private var pixels: IntArray? = null
    private var pixelBuf: ByteBuffer? = null

    @Volatile var visible: Boolean = false
        private set

    private var confirmingReturn = false
    private var statusBanner = "Store: http://127.0.0.1:8088"
    private val buttons = mutableListOf<Btn>()

    private data class RectI(val l: Int, val t: Int, val r: Int, val b: Int) {
        fun contains(x: Int, y: Int): Boolean = x in l..r && y in t..b
        val cx: Int get() = (l + r) / 2
        val cy: Int get() = (t + b) / 2
    }

    private data class Btn(val rect: RectI, val label: String, val onClick: () -> Unit)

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
        pixels = null
        pixelBuf = null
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
            buttons.firstOrNull { it.rect.contains(x, y) }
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
            pixels = IntArray(width * height)
            pixelBuf = ByteBuffer.allocateDirect(width * height * 4).order(ByteOrder.LITTLE_ENDIAN)
            println("[OneWIN-Overlay] Pure-software EGL/AHB overlay created (win=$win)")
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

    // ---- Pure software 2D rasterizer (0% libhwui / Typeface / Canvas) ----

    private fun fillRect(fb: IntArray, l: Int, t: Int, r: Int, b: Int, color: Int) {
        val x0 = l.coerceIn(0, width)
        val x1 = r.coerceIn(0, width)
        val y0 = t.coerceIn(0, height)
        val y1 = b.coerceIn(0, height)
        if (x0 >= x1 || y0 >= y1) return
        for (yy in y0 until y1) {
            java.util.Arrays.fill(fb, yy * width + x0, yy * width + x1, color)
        }
    }

    private fun fillRoundRect(fb: IntArray, l: Int, t: Int, r: Int, b: Int, radius: Int, color: Int) {
        val rad = radius.coerceAtMost(((r - l) / 2).coerceAtMost((b - t) / 2)).coerceAtLeast(0)
        if (rad <= 1) {
            fillRect(fb, l, t, r, b, color)
            return
        }
        // Center body
        fillRect(fb, l, t + rad, r, b - rad, color)
        // Top & bottom rounded strips
        val r2 = rad * rad
        for (dy in 0 until rad) {
            val yOff = rad - 1 - dy
            val dx = rad - kotlin.math.sqrt((r2 - yOff * yOff).toDouble()).toInt()
            fillRect(fb, l + dx, t + dy, r - dx, t + dy + 1, color)
            fillRect(fb, l + dx, b - 1 - dy, r - dx, b - dy, color)
        }
    }

    private fun textWidth(text: String, scale: Int): Int =
        if (text.isEmpty()) 0 else text.length * 6 * scale - scale

    private fun drawText(fb: IntArray, text: String, startX: Int, startY: Int, scale: Int, color: Int) {
        var cx = startX
        val sc = scale.coerceAtLeast(1)
        for (ch in text) {
            val glyph = glyphFor(ch)
            for (row in 0 until 7) {
                val bits = glyph[row]
                if (bits == 0) continue
                val py = startY + row * sc
                if (py + sc <= 0 || py >= height) continue
                for (col in 0 until 5) {
                    if ((bits and (1 shl (4 - col))) != 0) {
                        fillRect(fb, cx + col * sc, py, cx + (col + 1) * sc, py + sc, color)
                    }
                }
            }
            cx += 6 * sc
        }
    }

    private fun drawTextCentered(fb: IntArray, text: String, rect: RectI, scale: Int, color: Int) {
        val tw = textWidth(text, scale)
        val th = 7 * scale
        drawText(fb, text, rect.cx - tw / 2, rect.cy - th / 2, scale, color)
    }

    @Synchronized
    fun render(): Boolean = runCatching {
        val fb = pixels ?: return false
        val buf = pixelBuf ?: return false
        if (nativeWin == 0L) return false

        val dp = width / 360f
        fun px(v: Float) = (v * dp).toInt()
        val sTitle = (dp * 3.2f).toInt().coerceIn(4, 14)
        val sHead = (dp * 1.9f).toInt().coerceIn(3, 9)
        val sVal = (dp * 2.0f).toInt().coerceIn(3, 9)
        val sBtn = (dp * 1.8f).toInt().coerceIn(3, 8)
        val sSub = (dp * 1.45f).toInt().coerceIn(2, 6)
        val sLog = (dp * 1.15f).toInt().coerceIn(2, 5)

        val cBg = 0xFF090B10.toInt()
        val cCard = 0xFF16181D.toInt()
        val cTile = 0xFF232730.toInt()
        val cBlue = 0xFF2F6FE0.toInt()
        val cRed = 0xFFC42B22.toInt()
        val cBtnDark = 0xFF31353E.toInt()
        val cWhite = 0xFFFFFFFF.toInt()
        val cMuted = 0xFFA2A8B4.toInt()
        val cLog = 0xFFD2DCEB.toInt()

        java.util.Arrays.fill(fb, cBg)

        val pad = px(18f)
        val newButtons = mutableListOf<Btn>()

        fun drawBtn(rect: RectI, label: String, fill: Int, onClick: () -> Unit) {
            fillRoundRect(fb, rect.l, rect.t, rect.r, rect.b, px(20f), fill)
            drawTextCentered(fb, label, rect, sBtn, cWhite)
            newButtons += Btn(rect, label, onClick)
        }

        // Header
        var y = px(44f)
        drawText(fb, "One", pad, y, sTitle, cWhite)
        drawText(fb, "WIN", pad + textWidth("One", sTitle) + sTitle, y, sTitle, cBlue)

        val closeRect = RectI(width - pad - px(132f), y - px(4f), width - pad, y + px(38f))
        drawBtn(closeRect, "Back to Win10", cBtnDark) { hide() }

        y += 7 * sTitle + px(14f)
        drawText(fb, statusBanner, pad, y, sSub, cMuted)
        y += 7 * sSub + px(18f)

        if (confirmingReturn) {
            val cRect = RectI(pad, y + px(36f), width - pad, y + px(270f))
            fillRoundRect(fb, cRect.l, cRect.t, cRect.r, cRect.b, px(24f), cCard)
            drawText(fb, "Return to One UI?", cRect.l + px(20f), cRect.t + px(24f), sHead + 1, cWhite)
            drawText(fb, "Windows 10 Mobile will shut down", cRect.l + px(20f), cRect.t + px(62f), sSub, cMuted)
            drawText(fb, "and Samsung One UI will restart.", cRect.l + px(20f), cRect.t + px(84f), sSub, cMuted)

            drawBtn(
                RectI(cRect.l + px(20f), cRect.t + px(120f), cRect.r - px(20f), cRect.t + px(170f)),
                "Yes, Return to One UI",
                cRed,
            ) {
                statusBanner = "Returning to One UI..."
                confirmingReturn = false
                render()
                onConfirmReturnToOneUi()
            }
            drawBtn(
                RectI(cRect.l + px(20f), cRect.t + px(184f), cRect.r - px(20f), cRect.t + px(234f)),
                "Cancel",
                cBtnDark,
            ) {
                confirmingReturn = false
                render()
            }
        } else {
            val (batPct, batStatus, batTemp) = readBattery()
            val cpuTemp = readCpuTemp()

            // Card 1: Telemetry
            val card1 = RectI(pad, y, width - pad, y + px(158f))
            fillRoundRect(fb, card1.l, card1.t, card1.r, card1.b, px(22f), cCard)
            drawText(fb, "System Telemetry", card1.l + px(16f), card1.t + px(14f), sHead, cWhite)

            val colW = (card1.r - card1.l - px(42f)) / 2
            val tTop1 = card1.t + px(42f)
            val tH = px(48f)
            fun drawTile(col: Int, row: Int, lbl: String, v: String) {
                val tx = card1.l + px(16f) + col * (colW + px(10f))
                val ty = tTop1 + row * (tH + px(8f))
                fillRoundRect(fb, tx, ty, tx + colW, ty + tH, px(12f), cTile)
                drawText(fb, lbl, tx + px(10f), ty + px(8f), sSub, cMuted)
                drawText(fb, v, tx + px(10f), ty + px(25f), sVal, cWhite)
            }
            drawTile(0, 0, "CPU Temp", cpuTemp?.let { String.format(java.util.Locale.ROOT, "%.1f C", it) } ?: "N/A")
            drawTile(1, 0, "Battery Temp", batTemp?.let { String.format(java.util.Locale.ROOT, "%.1f C", it) } ?: "N/A")
            drawTile(0, 1, "Battery", if (batPct >= 0) "$batPct% $batStatus".take(14) else "N/A")
            drawTile(1, 1, "Display", "${width}x${height} ${refreshHz}Hz")
            y = card1.b + px(12f)

            // Card 2: Brightness
            val card2 = RectI(pad, y, width - pad, y + px(96f))
            fillRoundRect(fb, card2.l, card2.t, card2.r, card2.b, px(22f), cCard)
            drawText(fb, "Display Brightness", card2.l + px(16f), card2.t + px(14f), sHead, cWhite)
            val bW = (card2.r - card2.l - px(52f)) / 4
            val presets = intArrayOf(25, 50, 75, 100)
            for (i in presets.indices) {
                val bx = card2.l + px(16f) + i * (bW + px(6.5f))
                val pct = presets[i]
                drawBtn(RectI(bx, card2.t + px(42f), bx + bW, card2.t + px(82f)), "$pct%", cTile) {
                    setBrightness(pct)
                    statusBanner = "Brightness set to $pct%"
                    render()
                }
            }
            y = card2.b + px(12f)

            // Card 3: Live Logs
            val bottomReserve = px(84f)
            val card3Bottom = (height - bottomReserve - px(12f)).coerceAtLeast(y + px(140f))
            val card3 = RectI(pad, y, width - pad, card3Bottom)
            fillRoundRect(fb, card3.l, card3.t, card3.r, card3.b, px(22f), cCard)
            drawText(fb, "Live Logs", card3.l + px(16f), card3.t + px(14f), sHead, cWhite)
            drawBtn(
                RectI(card3.r - px(96f), card3.t + px(8f), card3.r - px(12f), card3.t + px(38f)),
                "Refresh",
                cTile,
            ) { render() }

            val lines = collectRecentLogs(20)
            var ly = card3.t + px(48f)
            val lineStep = 7 * sLog + px(5f)
            val maxChars = ((card3.r - card3.l - px(28f)) / (6 * sLog)).coerceAtLeast(24)
            for (ln in lines) {
                if (ly + 7 * sLog > card3.b - px(10f)) break
                val clipped = if (ln.length > maxChars) ln.substring(0, maxChars - 2) + ".." else ln
                drawText(fb, clipped, card3.l + px(14f), ly, sLog, cLog)
                ly += lineStep
            }

            // Bottom Primary CTA: Return to One UI (2-step confirmation)
            drawBtn(
                RectI(pad, height - px(74f), width - pad, height - px(20f)),
                "Return to One UI",
                cBlue,
            ) {
                confirmingReturn = true
                render()
            }
        }

        buf.clear()
        buf.asIntBuffer().put(fb)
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

    companion object {
        // Minimal 5x7 ASCII bitmap font (each IntArray has 7 rows, 5 LSB bits per row)
        private val EMPTY = intArrayOf(0, 0, 0, 0, 0, 0, 0)
        private val FONT: Map<Char, IntArray> = mapOf(
            ' ' to intArrayOf(0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00),
            '!' to intArrayOf(0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04),
            '"' to intArrayOf(0x0A, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00),
            '#' to intArrayOf(0x0A, 0x1F, 0x0A, 0x0A, 0x1F, 0x0A, 0x00),
            '%' to intArrayOf(0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03),
            '&' to intArrayOf(0x0C, 0x12, 0x14, 0x08, 0x15, 0x12, 0x0D),
            '\'' to intArrayOf(0x04, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00),
            '(' to intArrayOf(0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02),
            ')' to intArrayOf(0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08),
            '*' to intArrayOf(0x00, 0x04, 0x15, 0x0E, 0x15, 0x04, 0x00),
            '+' to intArrayOf(0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00),
            ',' to intArrayOf(0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x08),
            '-' to intArrayOf(0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00),
            '.' to intArrayOf(0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C),
            '/' to intArrayOf(0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10),
            '0' to intArrayOf(0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E),
            '1' to intArrayOf(0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E),
            '2' to intArrayOf(0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F),
            '3' to intArrayOf(0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E),
            '4' to intArrayOf(0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02),
            '5' to intArrayOf(0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E),
            '6' to intArrayOf(0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E),
            '7' to intArrayOf(0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08),
            '8' to intArrayOf(0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E),
            '9' to intArrayOf(0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C),
            ':' to intArrayOf(0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00),
            ';' to intArrayOf(0x00, 0x04, 0x04, 0x00, 0x04, 0x04, 0x08),
            '<' to intArrayOf(0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02),
            '=' to intArrayOf(0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00),
            '>' to intArrayOf(0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08),
            '?' to intArrayOf(0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04),
            '@' to intArrayOf(0x0E, 0x11, 0x17, 0x15, 0x17, 0x10, 0x0E),
            'A' to intArrayOf(0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11),
            'B' to intArrayOf(0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E),
            'C' to intArrayOf(0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E),
            'D' to intArrayOf(0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C),
            'E' to intArrayOf(0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F),
            'F' to intArrayOf(0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10),
            'G' to intArrayOf(0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F),
            'H' to intArrayOf(0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11),
            'I' to intArrayOf(0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E),
            'J' to intArrayOf(0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C),
            'K' to intArrayOf(0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11),
            'L' to intArrayOf(0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F),
            'M' to intArrayOf(0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11),
            'N' to intArrayOf(0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11),
            'O' to intArrayOf(0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E),
            'P' to intArrayOf(0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10),
            'Q' to intArrayOf(0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D),
            'R' to intArrayOf(0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11),
            'S' to intArrayOf(0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E),
            'T' to intArrayOf(0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04),
            'U' to intArrayOf(0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E),
            'V' to intArrayOf(0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04),
            'W' to intArrayOf(0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11),
            'X' to intArrayOf(0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11),
            'Y' to intArrayOf(0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04),
            'Z' to intArrayOf(0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F),
            '[' to intArrayOf(0x0E, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0E),
            '\\' to intArrayOf(0x10, 0x10, 0x08, 0x04, 0x02, 0x01, 0x01),
            ']' to intArrayOf(0x0E, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0E),
            '_' to intArrayOf(0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F),
            'a' to intArrayOf(0x00, 0x00, 0x0E, 0x01, 0x0F, 0x11, 0x0F),
            'b' to intArrayOf(0x10, 0x10, 0x16, 0x19, 0x11, 0x11, 0x1E),
            'c' to intArrayOf(0x00, 0x00, 0x0E, 0x10, 0x10, 0x11, 0x0E),
            'd' to intArrayOf(0x01, 0x01, 0x0D, 0x13, 0x11, 0x11, 0x0F),
            'e' to intArrayOf(0x00, 0x00, 0x0E, 0x11, 0x1F, 0x10, 0x0E),
            'f' to intArrayOf(0x06, 0x09, 0x08, 0x1C, 0x08, 0x08, 0x08),
            'g' to intArrayOf(0x00, 0x0F, 0x11, 0x11, 0x0F, 0x01, 0x0E),
            'h' to intArrayOf(0x10, 0x10, 0x16, 0x19, 0x11, 0x11, 0x11),
            'i' to intArrayOf(0x04, 0x00, 0x0C, 0x04, 0x04, 0x04, 0x0E),
            'j' to intArrayOf(0x02, 0x00, 0x06, 0x02, 0x02, 0x12, 0x0C),
            'k' to intArrayOf(0x10, 0x10, 0x12, 0x14, 0x18, 0x14, 0x12),
            'l' to intArrayOf(0x0C, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E),
            'm' to intArrayOf(0x00, 0x00, 0x1A, 0x15, 0x15, 0x11, 0x11),
            'n' to intArrayOf(0x00, 0x00, 0x16, 0x19, 0x11, 0x11, 0x11),
            'o' to intArrayOf(0x00, 0x00, 0x0E, 0x11, 0x11, 0x11, 0x0E),
            'p' to intArrayOf(0x00, 0x00, 0x1E, 0x11, 0x1E, 0x10, 0x10),
            'q' to intArrayOf(0x00, 0x00, 0x0D, 0x13, 0x0F, 0x01, 0x01),
            'r' to intArrayOf(0x00, 0x00, 0x16, 0x19, 0x10, 0x10, 0x10),
            's' to intArrayOf(0x00, 0x00, 0x0E, 0x10, 0x0E, 0x01, 0x1E),
            't' to intArrayOf(0x08, 0x08, 0x1C, 0x08, 0x08, 0x09, 0x06),
            'u' to intArrayOf(0x00, 0x00, 0x11, 0x11, 0x11, 0x13, 0x0D),
            'v' to intArrayOf(0x00, 0x00, 0x11, 0x11, 0x11, 0x0A, 0x04),
            'w' to intArrayOf(0x00, 0x00, 0x11, 0x11, 0x15, 0x15, 0x0A),
            'x' to intArrayOf(0x00, 0x00, 0x11, 0x0A, 0x04, 0x0A, 0x11),
            'y' to intArrayOf(0x00, 0x00, 0x11, 0x11, 0x0F, 0x01, 0x0E),
            'z' to intArrayOf(0x00, 0x00, 0x1F, 0x02, 0x04, 0x08, 0x1F),
            '|' to intArrayOf(0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04),
        )

        private fun glyphFor(c: Char): IntArray = FONT[c] ?: FONT[c.uppercaseChar()] ?: EMPTY
    }
}
