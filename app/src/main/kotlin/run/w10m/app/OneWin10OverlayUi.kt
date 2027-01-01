package run.w10m.app

import android.graphics.PixelFormat
import android.view.Surface
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * Native Windows 10 Mobile UWP-styled "OneWIN" Control Center.
 *
 * 100% pure-Kotlin software pixel-buffer renderer (zero Android Canvas/Paint/Typeface/libhwui,
 * completely immune to standalone `app_process64` assertions). Styled in authentic Windows 10
 * Mobile Dark Mode (`#000000` OLED, `#0078D7` accent, flat 0px Metro tiles, interactive drag
 * brightness slider, live logs, Windows 10 ContentDialog confirmation, and Windows 10 Mobile
 * bottom navigation bar with Back / Start / Close).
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
    private var brightnessPct = 70
    private var draggingSlider = false
    private var sliderRect = RectI(0, 0, 0, 0)
    private var lastSliderRenderMs = 0L
    private var statusBanner = "Store: http://127.0.0.1:8088"
    private val buttons = mutableListOf<Btn>()

    private data class RectI(val l: Int, val t: Int, val r: Int, val b: Int) {
        fun contains(x: Int, y: Int): Boolean = x in l..r && y in t..b
        val cx: Int get() = (l + r) / 2
        val cy: Int get() = (t + b) / 2
        val w: Int get() = (r - l).coerceAtLeast(1)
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
            draggingSlider = false
            brightnessPct = readBrightnessPct()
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
        draggingSlider = false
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

    /** Handles raw touch down ('d'), move ('m'), and up ('u') for smooth slider dragging and button taps. */
    fun onTouch(action: Char, x: Int, y: Int) {
        if (!visible) return
        when (action) {
            'd' -> {
                if (!confirmingReturn && sliderRect.contains(x, y)) {
                    draggingSlider = true
                    updateSliderFromX(x, forceRender = true)
                }
            }
            'm' -> {
                if (draggingSlider) {
                    updateSliderFromX(x, forceRender = false)
                }
            }
            'u' -> {
                if (draggingSlider) {
                    draggingSlider = false
                    updateSliderFromX(x, forceRender = true)
                    return
                }
                val hit = synchronized(buttons) {
                    buttons.firstOrNull { it.rect.contains(x, y) }
                }
                if (hit != null) {
                    println("[OneWIN-Overlay] Button tapped: ${hit.label}")
                    runCatching { hit.onClick.invoke() }.onFailure { it.printStackTrace() }
                }
            }
        }
    }

    private fun updateSliderFromX(x: Int, forceRender: Boolean) {
        val sr = sliderRect
        if (sr.w <= 1) return
        val pct = (((x - sr.l) * 100f) / sr.w).toInt().coerceIn(5, 100)
        if (pct != brightnessPct || forceRender) {
            brightnessPct = pct
            setBrightness(pct)
            val now = System.currentTimeMillis()
            if (forceRender || now - lastSliderRenderMs >= 32L) {
                lastSliderRenderMs = now
                render()
            }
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
            println("[OneWIN-Overlay] Windows 10 Mobile UWP overlay created (win=$win)")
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

    // ---- Pure software Windows 10 Mobile Metro 2D rasterizer ----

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

    private fun strokeRect(fb: IntArray, l: Int, t: Int, r: Int, b: Int, thick: Int, color: Int) {
        fillRect(fb, l, t, r, t + thick, color)
        fillRect(fb, l, b - thick, r, b, color)
        fillRect(fb, l, t, l + thick, b, color)
        fillRect(fb, r - thick, t, r, b, color)
    }

    private fun drawWinLogo(fb: IntArray, cx: Int, cy: Int, size: Int, color: Int) {
        val half = size / 2
        val gap = (size / 8).coerceAtLeast(2)
        val cell = half - gap / 2
        fillRect(fb, cx - half, cy - half, cx - half + cell, cy - half + cell, color)
        fillRect(fb, cx + gap / 2, cy - half, cx + half, cy - half + cell, color)
        fillRect(fb, cx - half, cy + gap / 2, cx - half + cell, cy + half, color)
        fillRect(fb, cx + gap / 2, cy + gap / 2, cx + half, cy + half, color)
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
        val sTitle = (dp * 2.8f).toInt().coerceIn(4, 12)
        val sHead = (dp * 1.65f).toInt().coerceIn(3, 8)
        val sVal = (dp * 2.1f).toInt().coerceIn(3, 10)
        val sBtn = (dp * 1.75f).toInt().coerceIn(3, 8)
        val sSub = (dp * 1.35f).toInt().coerceIn(2, 6)
        val sLog = (dp * 1.1f).toInt().coerceIn(2, 5)

        // Authentic Windows 10 Mobile Dark Mode palette
        val cBlack = 0xFF000000.toInt()
        val cChrome = 0xFF141414.toInt()
        val cTile = 0xFF1B1B1B.toInt()
        val cBorder = 0xFF2D2D2D.toInt()
        val cAccent = 0xFF0078D7.toInt()
        val cDanger = 0xFFC42B1C.toInt()
        val cTrack = 0xFF4A4A4A.toInt()
        val cWhite = 0xFFFFFFFF.toInt()
        val cMuted = 0xFF9E9E9E.toInt()
        val cLogText = 0xFFD4D4D4.toInt()
        val borderPx = px(1f).coerceAtLeast(2)

        java.util.Arrays.fill(fb, cBlack)

        val pad = px(16f)
        val navBarH = px(54f)
        val newButtons = mutableListOf<Btn>()

        fun drawFlatBtn(rect: RectI, label: String, fill: Int, border: Int = 0, onClick: () -> Unit) {
            fillRect(fb, rect.l, rect.t, rect.r, rect.b, fill)
            if (border != 0) strokeRect(fb, rect.l, rect.t, rect.r, rect.b, borderPx, border)
            drawTextCentered(fb, label, rect, sBtn, cWhite)
            newButtons += Btn(rect, label, onClick)
        }

        // Top Windows 10 Mobile app bar
        val headerTop = px(32f)
        val headerH = px(50f)
        fillRect(fb, 0, 0, width, headerTop + headerH, cChrome)
        fillRect(fb, 0, headerTop + headerH - borderPx, width, headerTop + headerH, cAccent)

        drawWinLogo(fb, pad + px(12f), headerTop + headerH / 2, px(20f), cAccent)
        drawText(fb, "ONEWIN", pad + px(30f), headerTop + (headerH - 7 * sTitle) / 2, sTitle, cWhite)

        // Top-right Close (X) button
        val closeBtn = RectI(width - pad - px(46f), headerTop + px(6f), width - pad, headerTop + headerH - px(8f))
        drawFlatBtn(closeBtn, "X", cTile, cBorder) { hide() }

        var y = headerTop + headerH + px(14f)

        // Subtitle / Store bar
        drawText(fb, statusBanner, pad, y, sSub, cMuted)
        y += 7 * sSub + px(14f)

        val (batPct, batStatus, batTemp) = readBattery()
        val cpuTemp = readCpuTemp()

        // Section 1: Windows 10 Mobile Live Tiles (2x2 sharp Metro grid)
        drawText(fb, "SYSTEM", pad, y, sHead, cAccent)
        y += 7 * sHead + px(8f)

        val gap = px(8f)
        val tileW = (width - pad * 2 - gap) / 2
        val tileH = px(62f)
        fun drawMetroTile(col: Int, row: Int, lbl: String, value: String, accentBar: Boolean = false) {
            val l = pad + col * (tileW + gap)
            val t = y + row * (tileH + gap)
            fillRect(fb, l, t, l + tileW, t + tileH, cTile)
            strokeRect(fb, l, t, l + tileW, t + tileH, borderPx, cBorder)
            if (accentBar) fillRect(fb, l, t, l + px(4f), t + tileH, cAccent)
            drawText(fb, lbl, l + px(12f), t + px(10f), sSub, cMuted)
            drawText(fb, value, l + px(12f), t + px(30f), sVal, cWhite)
        }
        drawMetroTile(0, 0, "CPU TEMP", cpuTemp?.let { String.format(java.util.Locale.ROOT, "%.1f C", it) } ?: "N/A", accentBar = true)
        drawMetroTile(1, 0, "BATTERY TEMP", batTemp?.let { String.format(java.util.Locale.ROOT, "%.1f C", it) } ?: "N/A")
        drawMetroTile(0, 1, "BATTERY", if (batPct >= 0) "$batPct% ${batStatus.uppercase()}".take(13) else "N/A")
        drawMetroTile(1, 1, "DISPLAY", "${width}x${height} ${refreshHz}Hz")
        y += tileH * 2 + gap + px(16f)

        // Section 2: Interactive Windows 10 Mobile Brightness Slider
        drawText(fb, "BRIGHTNESS", pad, y, sHead, cAccent)
        val pctLabel = "$brightnessPct%"
        drawText(fb, pctLabel, width - pad - textWidth(pctLabel, sHead), y, sHead, cWhite)
        y += 7 * sHead + px(10f)

        val sliderBox = RectI(pad, y, width - pad, y + px(48f))
        fillRect(fb, sliderBox.l, sliderBox.t, sliderBox.r, sliderBox.b, cTile)
        strokeRect(fb, sliderBox.l, sliderBox.t, sliderBox.r, sliderBox.b, borderPx, cBorder)

        val trackPad = px(16f)
        val trackL = sliderBox.l + trackPad
        val trackR = sliderBox.r - trackPad
        val trackY = sliderBox.cy
        val trackH = px(5f).coerceAtLeast(4)
        val frac = ((brightnessPct - 5).coerceIn(0, 95)) / 95f
        val thumbX = trackL + ((trackR - trackL) * frac).toInt()

        // Track background + Windows 10 Accent fill
        fillRect(fb, trackL, trackY - trackH / 2, trackR, trackY + trackH / 2, cTrack)
        fillRect(fb, trackL, trackY - trackH / 2, thumbX, trackY + trackH / 2, cAccent)
        // Classic Windows 10 Mobile vertical rectangular slider thumb
        val thumbW = px(12f)
        val thumbH = px(28f)
        fillRect(fb, thumbX - thumbW / 2, trackY - thumbH / 2, thumbX + thumbW / 2, trackY + thumbH / 2, cWhite)
        strokeRect(fb, thumbX - thumbW / 2, trackY - thumbH / 2, thumbX + thumbW / 2, trackY + thumbH / 2, borderPx, cAccent)

        // Generous touch hit area for the slider
        sliderRect = RectI(trackL - px(10f), sliderBox.t - px(8f), trackR + px(10f), sliderBox.b + px(8f))
        y = sliderBox.b + px(16f)

        // Section 3: Live Logs
        drawText(fb, "SYSTEM LOGS", pad, y, sHead, cAccent)
        val refreshRect = RectI(width - pad - px(90f), y - px(6f), width - pad, y + px(24f))
        drawFlatBtn(refreshRect, "REFRESH", cTile, cBorder) { render() }
        y += 7 * sHead + px(12f)

        val returnBtnH = px(48f)
        val returnBtnTop = height - navBarH - px(14f) - returnBtnH
        val logBottom = (returnBtnTop - px(14f)).coerceAtLeast(y + px(90f))

        fillRect(fb, pad, y, width - pad, logBottom, 0xFF0C0C0C.toInt())
        strokeRect(fb, pad, y, width - pad, logBottom, borderPx, cBorder)

        val lines = collectRecentLogs(20)
        var ly = y + px(10f)
        val lineStep = 7 * sLog + px(5f)
        val maxChars = ((width - pad * 2 - px(20f)) / (6 * sLog)).coerceAtLeast(24)
        for (ln in lines) {
            if (ly + 7 * sLog > logBottom - px(8f)) break
            val clipped = if (ln.length > maxChars) ln.substring(0, maxChars - 2) + ".." else ln
            drawText(fb, clipped, pad + px(10f), ly, sLog, cLogText)
            ly += lineStep
        }

        // Action button: Return to One UI (opens Windows 10 Mobile ContentDialog confirmation)
        drawFlatBtn(
            RectI(pad, returnBtnTop, width - pad, returnBtnTop + returnBtnH),
            "RETURN TO ONE UI",
            cAccent,
        ) {
            confirmingReturn = true
            render()
        }

        // Windows 10 Mobile Bottom Navigation Bar (Back <- | Start WinLogo | Close X)
        val navTop = height - navBarH
        fillRect(fb, 0, navTop, width, height, cChrome)
        fillRect(fb, 0, navTop, width, navTop + borderPx, cBorder)

        val third = width / 3
        val backNav = RectI(0, navTop, third, height)
        val startNav = RectI(third, navTop, third * 2, height)
        val closeNav = RectI(third * 2, navTop, width, height)

        drawTextCentered(fb, "<- BACK", backNav, sSub + 1, cWhite)
        drawWinLogo(fb, startNav.cx, startNav.cy, px(22f), cWhite)
        drawTextCentered(fb, "CLOSE", closeNav, sSub + 1, cMuted)

        if (!confirmingReturn) {
            newButtons += Btn(backNav, "Back") { hide() }
            newButtons += Btn(startNav, "Start") { hide() }
            newButtons += Btn(closeNav, "Close") { hide() }
        }

        // Windows 10 Mobile ContentDialog modal for Return to One UI confirmation
        if (confirmingReturn) {
            newButtons.clear()
            // Dim background slightly by drawing a solid Windows 10 Mobile modal dialog over center
            val dlgL = pad + px(8f)
            val dlgR = width - pad - px(8f)
            val dlgH = px(210f)
            val dlgT = (height - dlgH) / 2
            val dlgB = dlgT + dlgH

            fillRect(fb, dlgL, dlgT, dlgR, dlgB, cChrome)
            strokeRect(fb, dlgL, dlgT, dlgR, dlgB, px(2f).coerceAtLeast(3), cAccent)

            drawText(fb, "Return to One UI?", dlgL + px(20f), dlgT + px(22f), sHead + 1, cWhite)
            drawText(fb, "Windows 10 Mobile will shut down", dlgL + px(20f), dlgT + px(62f), sSub, cMuted)
            drawText(fb, "and Samsung One UI will restart.", dlgL + px(20f), dlgT + px(84f), sSub, cMuted)

            val btnGap = px(10f)
            val btnW = (dlgR - dlgL - px(40f) - btnGap) / 2
            val btnT = dlgB - px(64f)
            val btnB = dlgB - px(18f)

            drawFlatBtn(RectI(dlgL + px(20f), btnT, dlgL + px(20f) + btnW, btnB), "YES, RETURN", cDanger) {
                statusBanner = "Returning to One UI..."
                confirmingReturn = false
                render()
                onConfirmReturnToOneUi()
            }
            drawFlatBtn(RectI(dlgL + px(20f) + btnW + btnGap, btnT, dlgR - px(20f), btnB), "CANCEL", cTile, cBorder) {
                confirmingReturn = false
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

    private fun backlightDir(): File? {
        val dirs = listOf(
            File("/sys/class/backlight/panel0-backlight"),
            File("/sys/class/backlight/panel"),
            File("/sys/class/leds/lcd-backlight"),
        ) + (File("/sys/class/backlight").listFiles()?.toList().orEmpty())
        return dirs.firstOrNull { File(it, "brightness").isFile }
    }

    private fun readBrightnessPct(): Int = runCatching {
        val dir = backlightDir() ?: return 70
        val cur = File(dir, "brightness").readText().trim().toInt()
        val max = runCatching { File(dir, "max_brightness").readText().trim().toInt() }.getOrDefault(255).coerceAtLeast(1)
        ((cur * 100) / max).coerceIn(5, 100)
    }.getOrDefault(70)

    private fun setBrightness(pct: Int) {
        runCatching {
            val dir = backlightDir() ?: return
            val max = runCatching { File(dir, "max_brightness").readText().trim().toInt() }.getOrDefault(255).coerceAtLeast(1)
            File(dir, "brightness").writeText("${(max * pct / 100).coerceIn(1, max)}\n")
        }
    }

    companion object {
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
