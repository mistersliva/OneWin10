package run.w10m.app

import android.app.Activity
import android.app.AlertDialog
import android.app.Dialog
import android.content.Intent
import android.content.res.Configuration
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import android.graphics.drawable.ColorDrawable
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.text.SpannableString
import android.text.Spanned
import android.text.style.ForegroundColorSpan
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.view.ViewGroup.LayoutParams.MATCH_PARENT
import android.view.ViewGroup.LayoutParams.WRAP_CONTENT
import android.view.Window
import android.view.WindowManager
import android.widget.Button
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import kotlin.math.roundToInt

/**
 * Authentic OneOS / OneiOS (Samsung One UI 9) interface dedicated exclusively to Windows 10 Mobile.
 *
 * Matches OneOS / akshaynexus/OneiOS layout:
 * - Adaptive Light (#F6F6F6 / #FFFFFF) & AMOLED Dark (#000000 / #171717) One UI 9 palette
 * - Two-tone toolbar wordmark ("One" + blue "Win10") with OneOS dual-card mark & Settings icon
 * - Tall 26dp rounded Hero Artwork card with live-tile Windows 10 Mobile visual + centered light hero title
 * - OneOS 16dp Check Tiles with circular green/orange status badges
 * - Custom One UI 9 pill toggle switches
 * - Pinned One UI 9 bottom footer bar holding the full-pill primary Switch button
 * - OneOS bottom-sheet Switch confirmation dialog with "Ways back to One UI" tiles
 */
class OneOsDashboardActivity : Activity() {
    private lateinit var session: Session
    private lateinit var heroStatusLine: TextView
    private lateinit var primaryButton: Button
    private lateinit var secondaryButton: Button
    private lateinit var refreshRateValue: TextView
    private lateinit var checkDisplayVal: TextView
    private lateinit var checkDisplayBadge: TextView
    private lateinit var checkRootVal: TextView
    private lateinit var checkRootBadge: TextView
    private lateinit var checkGpuVal: TextView
    private lateinit var checkGpuBadge: TextView

    private var detectedMaxHz: Int = 60
    private var rootStatus: OneOsRootBooster.RootStatus = OneOsRootBooster.RootStatus(false, "none")

    private val isDark: Boolean
        get() = (resources.configuration.uiMode and Configuration.UI_MODE_NIGHT_MASK) == Configuration.UI_MODE_NIGHT_YES

    // Exact OneOS / OneiOS design tokens
    private val pageBg get() = if (isDark) 0xFF000000.toInt() else 0xFFF6F6F6.toInt()
    private val cardBg get() = if (isDark) 0xFF171717.toInt() else 0xFFFFFFFF.toInt()
    private val sheetBg get() = if (isDark) 0xFF252525.toInt() else 0xFFFCFCFC.toInt()
    private val tileBg get() = if (isDark) 0xFF23272F.toInt() else 0xFFF2F5FB.toInt()
    private val wayChipBg get() = if (isDark) 0xFF2C313A.toInt() else 0xFFE3E6EE.toInt()
    private val primaryBlue get() = if (isDark) 0xFF2F6FE0.toInt() else 0xFF1C5FD6.toInt()
    private val primaryText get() = if (isDark) 0xFF6E9BFF.toInt() else 0xFF1C5FD6.toInt()
    private val textPrimary get() = if (isDark) 0xFFFAFAFA.toInt() else 0xFF1C1C1C.toInt()
    private val textSecondary get() = if (isDark) 0xFFA6A6A6.toInt() else 0xFF5E5E5E.toInt()
    private val secondaryBtnBg get() = if (isDark) 0xFF333333.toInt() else 0xFFEBEBEB.toInt()
    private val dividerColor get() = if (isDark) 0xFF262626.toInt() else 0xFFE6E6E6.toInt()
    private val okFill get() = if (isDark) 0xFF1F7A4D.toInt() else 0xFF0E7F4D.toInt()
    private val warnFill get() = if (isDark) 0xFFB85A14.toInt() else 0xFFD95B16.toInt()
    private val okText get() = if (isDark) 0xFF4CD98A.toInt() else 0xFF0E7F4D.toInt()

    private val stateWatcher: (Session.State) -> Unit = {
        runOnUiThread { if (!isFinishing && !isDestroyed) runCatching { refreshUi() } }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        try {
            session = Session.get(this)
            runCatching { detectDisplayRefreshRate() }
            setContentView(buildRootView())
            applySystemBars()

            Thread({
                val status = runCatching { OneOsRootBooster.probe() }.getOrElse { OneOsRootBooster.RootStatus(false, "none") }
                rootStatus = status
                runOnUiThread { if (!isFinishing && !isDestroyed) runCatching { refreshUi() } }
            }, "oneos-root-probe").apply { isDaemon = true }.start()
        } catch (t: Throwable) {
            val scroll = ScrollView(this).apply { setBackgroundColor(0xFF000000.toInt()) }
            val box = LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
                setPadding(dp(20), dp(40), dp(20), dp(24))
            }
            box.addView(TextView(this).apply {
                text = "OneWin10 startup error:\n\n${t.stackTraceToString()}"
                setTextColor(Color.WHITE)
                setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            })
            scroll.addView(box)
            setContentView(scroll)
        }
    }

    override fun onStart() {
        super.onStart()
        if (::session.isInitialized) {
            session.watch(stateWatcher)
            runCatching { refreshUi() }
        }
    }

    override fun onStop() {
        if (::session.isInitialized) session.unwatch(stateWatcher)
        super.onStop()
    }

    private fun applySystemBars() {
        runCatching {
            @Suppress("DEPRECATION")
            window.statusBarColor = pageBg
            @Suppress("DEPRECATION")
            window.navigationBarColor = pageBg
            window.decorView.post {
                runCatching { Bars.dress(window, light = !isDark) }
            }
        }
    }

    private fun detectDisplayRefreshRate() {
        val d = Bars.display(this)
        val current = d?.mode
        val modes = if (current == null) emptyList() else d.supportedModes.filter {
            it.physicalWidth == current.physicalWidth && it.physicalHeight == current.physicalHeight
        }.ifEmpty { listOf(current) }
        if (modes.isNotEmpty()) {
            detectedMaxHz = modes.maxOf { kotlin.math.round(it.refreshRate).toInt() }.coerceIn(30, 240)
            session.displayMaxRefreshRate = detectedMaxHz
        }
    }

    /** Root layout: OneOS Toolbar + scrollable cards + pinned One UI 9 bottom action footer. */
    private fun buildRootView(): View {
        val outer = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(pageBg)
        }

        // 1. Pinned OneOS Top Toolbar
        outer.addView(buildToolbar(), LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT))

        // 2. Scrollable OneOS Hero + Cards
        val scroll = ScrollView(this).apply {
            isFillViewport = true
            overScrollMode = View.OVER_SCROLL_ALWAYS
        }
        val content = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(16), dp(6), dp(16), dp(20))
        }
        content.addView(buildHeroSection())
        content.addView(spacer(14))
        content.addView(buildCheckCard())
        content.addView(spacer(14))
        content.addView(buildWaysBackCard())
        content.addView(spacer(14))
        content.addView(buildPerformanceCard())
        content.addView(spacer(14))
        content.addView(buildToolsCard())
        scroll.addView(content, MATCH_PARENT, WRAP_CONTENT)
        outer.addView(scroll, LinearLayout.LayoutParams(MATCH_PARENT, 0, 1f))

        // 3. Pinned OneOS Bottom Footer (exact activity_home.xml pattern)
        val footer = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(pageBg)
            setPadding(dp(16), dp(10), dp(16), dp(16))
        }
        footer.addView(View(this).apply {
            setBackgroundColor(dividerColor)
            layoutParams = LinearLayout.LayoutParams(MATCH_PARENT, 1).apply { bottomMargin = dp(10) }
        })

        primaryButton = Button(this).apply {
            isAllCaps = false
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 15.5f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            background = roundedDrawable(primaryBlue, 26f)
            minimumHeight = dp(52)
            setPadding(dp(20), dp(12), dp(20), dp(12))
            setOnClickListener { switchToWindows() }
        }
        footer.addView(primaryButton, LinearLayout.LayoutParams(MATCH_PARENT, dp(52)))

        secondaryButton = Button(this).apply {
            isAllCaps = false
            text = getString(R.string.turn_off)
            setTextColor(textPrimary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 14.5f)
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            background = roundedDrawable(secondaryBtnBg, 24f)
            visibility = View.GONE
            setOnClickListener { session.turnOff() }
        }
        footer.addView(secondaryButton, LinearLayout.LayoutParams(MATCH_PARENT, dp(46)).apply {
            topMargin = dp(8)
        })
        outer.addView(footer, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT))

        return outer
    }

    private fun buildToolbar(): View {
        val bar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(18), dp(14), dp(16), dp(10))
            setBackgroundColor(pageBg)
        }

        val badge = FrameLayout(this).apply {
            background = roundedDrawable(0xFF387AFF.toInt(), 10f)
        }
        val mark = ImageView(this).apply {
            setImageResource(R.drawable.ic_launcher_foreground)
            scaleType = ImageView.ScaleType.CENTER_CROP
        }
        badge.addView(mark, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
        bar.addView(badge, LinearLayout.LayoutParams(dp(34), dp(34)).apply { marginEnd = dp(12) })

        val appTitle = getString(R.string.app_name)
        val wordmark = SpannableString(appTitle).apply {
            if (length > 3) setSpan(ForegroundColorSpan(primaryBlue), 3, length, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE)
        }
        bar.addView(TextView(this).apply {
            text = wordmark
            setTextColor(textPrimary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 23f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
        }, LinearLayout.LayoutParams(0, WRAP_CONTENT, 1f))

        val settingsBtn = ImageView(this).apply {
            setImageResource(R.drawable.ic_settings)
            setColorFilter(textPrimary)
            background = roundedDrawable(secondaryBtnBg, 20f)
            val p = dp(9)
            setPadding(p, p, p, p)
            contentDescription = getString(R.string.settings_title)
            setOnClickListener { startActivity(Intent(this@OneOsDashboardActivity, SettingsActivity::class.java)) }
        }
        bar.addView(settingsBtn, LinearLayout.LayoutParams(dp(40), dp(40)))

        return bar
    }

    private fun buildHeroSection(): View {
        val box = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_HORIZONTAL
        }

        val artFrame = FrameLayout(this)
        artFrame.addView(OneOsWindowsArtworkView(this), FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))

        // Top-left OneOS pill badge on artwork
        artFrame.addView(TextView(this).apply {
            text = "WINDOWS 10 MOBILE"
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11f)
            letterSpacing = 0.06f
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            background = roundedDrawable(0x44000000, 14f)
            setPadding(dp(11), dp(5), dp(11), dp(5))
        }, FrameLayout.LayoutParams(WRAP_CONTENT, WRAP_CONTENT, Gravity.TOP or Gravity.START).apply {
            topMargin = dp(14)
            marginStart = dp(14)
        })

        // Bottom-right spec pill
        artFrame.addView(TextView(this).apply {
            text = "ARM64 · 120 HZ · VULKAN"
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            background = roundedDrawable(0x44000000, 14f)
            setPadding(dp(10), dp(4), dp(10), dp(4))
        }, FrameLayout.LayoutParams(WRAP_CONTENT, WRAP_CONTENT, Gravity.BOTTOM or Gravity.END).apply {
            bottomMargin = dp(14)
            marginEnd = dp(14)
        })

        box.addView(artFrame, LinearLayout.LayoutParams(MATCH_PARENT, dp(248)))

        box.addView(TextView(this).apply {
            text = "ONEOS · SINGLE SYSTEM"
            setTextColor(primaryText)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
            letterSpacing = 0.08f
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            setPadding(0, dp(16), 0, 0)
        })

        box.addView(TextView(this).apply {
            text = getString(R.string.oneos_system_title)
            setTextColor(textPrimary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 30f)
            typeface = Typeface.create("sans-serif-light", Typeface.NORMAL)
            gravity = Gravity.CENTER
            setPadding(0, dp(4), 0, 0)
        })

        heroStatusLine = TextView(this).apply {
            setTextColor(textSecondary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 14f)
            gravity = Gravity.CENTER
            setPadding(dp(12), dp(5), dp(12), dp(4))
        }
        box.addView(heroStatusLine)

        return box
    }

    private fun buildCheckCard(): View {
        val card = oneUiCard()
        card.addView(sectionHeader("Pre-boot checks"))

        val (dBadge, dVal) = addCheckTile(card, "Display & refresh rate", "Detecting…")
        checkDisplayBadge = dBadge
        checkDisplayVal = dVal
        card.addView(spacer(8))

        val (rBadge, rVal) = addCheckTile(card, "Root & OneOS takeover", "Checking…")
        checkRootBadge = rBadge
        checkRootVal = rVal
        card.addView(spacer(8))

        val (gBadge, gVal) = addCheckTile(card, "Graphics & package", "Checking…")
        checkGpuBadge = gBadge
        checkGpuVal = gVal

        return card
    }

    private fun addCheckTile(parent: LinearLayout, label: String, initialValue: String): Pair<TextView, TextView> {
        val tile = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            background = roundedDrawable(tileBg, 16f)
            setPadding(dp(12), dp(12), dp(14), dp(12))
        }
        val badge = TextView(this).apply {
            text = "✓"
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 13f)
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            background = roundedDrawable(okFill, 16f)
        }
        tile.addView(badge, LinearLayout.LayoutParams(dp(30), dp(30)).apply { marginEnd = dp(12) })

        val col = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        col.addView(TextView(this).apply {
            text = label
            setTextColor(textPrimary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 14.5f)
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
        })
        val valView = TextView(this).apply {
            text = initialValue
            setTextColor(textSecondary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
            setPadding(0, dp(2), 0, 0)
        }
        col.addView(valView)
        tile.addView(col, LinearLayout.LayoutParams(0, WRAP_CONTENT, 1f))
        parent.addView(tile, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT))
        return badge to valView
    }

    private fun buildWaysBackCard(): View {
        val card = oneUiCard()
        card.addView(sectionHeader("Returning to One UI"))

        card.addView(wayTile(
            chipBg = primaryBlue,
            chipText = "UI",
            chipTextColor = Color.WHITE,
            title = "Back to One UI app",
            subtitle = "Tap \"Back to One UI\" on the Windows 10 Mobile Start screen",
        ))
        card.addView(spacer(8))
        card.addView(wayTile(
            chipBg = wayChipBg,
            chipText = "VOL",
            chipTextColor = textPrimary,
            title = "Volume Up + Volume Down",
            subtitle = "Hold both volume buttons for 3 seconds anywhere in Windows",
        ))
        return card
    }

    private fun wayTile(chipBg: Int, chipText: String, chipTextColor: Int, title: String, subtitle: String): View {
        val row = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            background = roundedDrawable(tileBg, 16f)
            setPadding(dp(12), dp(12), dp(14), dp(12))
        }
        val chip = TextView(this).apply {
            text = chipText
            setTextColor(chipTextColor)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11f)
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            background = roundedDrawable(chipBg, 20f)
        }
        row.addView(chip, LinearLayout.LayoutParams(dp(38), dp(38)).apply { marginEnd = dp(12) })

        val col = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        col.addView(TextView(this).apply {
            text = title
            setTextColor(textPrimary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 14.5f)
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
        })
        col.addView(TextView(this).apply {
            text = subtitle
            setTextColor(textSecondary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
            setPadding(0, dp(2), 0, 0)
        })
        row.addView(col, LinearLayout.LayoutParams(0, WRAP_CONTENT, 1f))
        return row
    }

    private fun buildPerformanceCard(): View {
        val card = oneUiCard()
        card.addView(sectionHeader(getString(R.string.oneos_perf_section)))

        val w = session.windows

        val hzRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, dp(10), 0, dp(10))
            setOnClickListener { showRefreshRateDialog() }
        }
        val hzCol = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        hzCol.addView(TextView(this).apply {
            text = getString(R.string.refresh_rate)
            setTextColor(textPrimary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 15.5f)
        })
        hzCol.addView(TextView(this).apply {
            text = getString(R.string.refresh_rate_change)
            setTextColor(textSecondary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
        })
        hzRow.addView(hzCol, LinearLayout.LayoutParams(0, WRAP_CONTENT, 1f))
        refreshRateValue = TextView(this).apply {
            setTextColor(primaryText)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 14.5f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
        }
        hzRow.addView(refreshRateValue)
        card.addView(hzRow)
        card.addView(divider())

        card.addView(toggleRow(getString(R.string.gpu), getString(R.string.gpu_about), w.gpu) {
            w.gpu = it
            refreshUi()
        })
        card.addView(divider())
        card.addView(toggleRow(getString(R.string.gpu_all_apps), getString(R.string.gpu_all_apps_about), w.gpuAllApps) {
            w.gpuAllApps = it
        })
        card.addView(divider())
        card.addView(toggleRow(getString(R.string.oneos_root_boost), getString(R.string.oneos_root_boost_about), w.rootBoost) {
            w.rootBoost = it
        })
        card.addView(divider())
        card.addView(toggleRow(getString(R.string.show_fps), getString(R.string.show_fps_about), w.showFps) {
            w.showFps = it
        })

        return card
    }

    private fun buildToolsCard(): View {
        val card = oneUiCard()
        card.addView(sectionHeader("Pre-installed Store & Tools"))

        card.addView(actionRow(
            "OneWin10 Store (Pre-installed)",
            "Built-in at http://127.0.0.1:8088 inside Windows 10 Mobile · WUT, Live Store & direct .appx/.xap",
        ) {
            showCommunityStoreDialog()
        })
        card.addView(divider())
        card.addView(actionRow(getString(R.string.installer_title), "Install local .appx, .appxbundle, .msix, .xap") {
            startActivity(Intent(this, InstallActivity::class.java))
        })
        card.addView(divider())
        card.addView(actionRow(getString(R.string.files_title), getString(R.string.files)) {
            startActivity(Intent(this, FilesActivity::class.java))
        })
        card.addView(divider())
        card.addView(actionRow(getString(R.string.settings_title), "AOT compiler, logs, image management") {
            startActivity(Intent(this, SettingsActivity::class.java))
        })

        return card
    }

    private fun showCommunityStoreDialog() {
        val items = arrayOf(
            "Windows Universal Tool (WUT) — Releases",
            "Live Store (W10M Community Store)",
            "AppX4Fun — .appx / .xap Archive",
            "Install a local .appx / .appxbundle / .xap file",
        )
        val urls = arrayOf(
            "https://github.com/basharast/wut/releases",
            "https://github.com/W10M-Group",
            "https://www.appx4fun.com/",
            null,
        )
        AlertDialog.Builder(this)
            .setTitle("OneWin10 Store")
            .setItems(items) { _, which ->
                val url = urls[which]
                if (url != null) {
                    runCatching { startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(url))) }
                } else {
                    startActivity(Intent(this, InstallActivity::class.java))
                }
            }
            .setNegativeButton(android.R.string.cancel, null)
            .show()
    }

    private fun switchToWindows() {
        val w = session.windows
        val unpacked = java.io.File(w.drive, "Windows/System32/ntdll.dll").isFile
        if (!unpacked) {
            session.opened()
            startActivity(Intent(this, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_REORDER_TO_FRONT))
            return
        }
        val status = OneOsRootBooster.probe(force = true)
        rootStatus = status
        refreshUi()

        if (status.available) {
            val phys = Bars.screen(this)
            val sw = phys.width.coerceIn(640, 3840)
            val sh = phys.height.coerceIn(800, 3840)
            val hz = session.targetRefreshRate()
            showOneOsSwitchSheet(w, sw, sh, hz)
        } else {
            AlertDialog.Builder(this)
                .setTitle("Root required for OneOS Switch")
                .setMessage(
                    "OneWin10 ($packageName) does not have root access yet.\n\n" +
                        "Open KernelSU / Magisk Manager → Superuser → grant root to OneWin10, then tap Switch again."
                )
                .setPositiveButton("Check root again") { _, _ -> switchToWindows() }
                .setNegativeButton(android.R.string.cancel, null)
                .show()
        }
    }

    /** Authentic OneOS bottom-sheet confirmation dialog (mirrors dialog_switch.xml). */
    private fun showOneOsSwitchSheet(w: Windows, sw: Int, sh: Int, hz: Int) {
        val dialog = Dialog(this)
        dialog.requestWindowFeature(Window.FEATURE_NO_TITLE)
        val sheet = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            background = roundedDrawable(sheetBg, 28f)
            setPadding(dp(22), dp(22), dp(22), dp(20))
        }
        sheet.addView(TextView(this).apply {
            text = "Switch to Windows 10 Mobile?"
            setTextColor(textPrimary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 20f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
        })
        sheet.addView(TextView(this).apply {
            text = "One UI will pause while Windows 10 Mobile runs natively at ${sw}×${sh} @ ${hz} Hz with Vulkan GPU, Wi-Fi, battery telemetry, and built-in OneWin10 Store."
            setTextColor(textSecondary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f)
            setPadding(0, dp(8), 0, dp(16))
        })
        sheet.addView(wayTile(primaryBlue, "UI", Color.WHITE, "Back to One UI", "Tap the \"Back to One UI\" tile on Start"))
        sheet.addView(spacer(8))
        sheet.addView(wayTile(wayChipBg, "VOL", textPrimary, "Volume Up + Volume Down", "Hold both volume buttons for 3 seconds"))
        sheet.addView(spacer(18))

        sheet.addView(Button(this).apply {
            isAllCaps = false
            text = "Switch now"
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 15.5f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            background = roundedDrawable(primaryBlue, 26f)
            setOnClickListener {
                dialog.dismiss()
                session.stop()
                val res = OneOsTakeoverSwitcher.switchToWindows(this@OneOsDashboardActivity, w, sw, sh, hz)
                Toast.makeText(this@OneOsDashboardActivity, res.message, Toast.LENGTH_LONG).show()
            }
        }, LinearLayout.LayoutParams(MATCH_PARENT, dp(50)))

        sheet.addView(Button(this).apply {
            isAllCaps = false
            text = getString(android.R.string.cancel)
            setTextColor(textPrimary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 14.5f)
            background = roundedDrawable(secondaryBtnBg, 24f)
            setOnClickListener { dialog.dismiss() }
        }, LinearLayout.LayoutParams(MATCH_PARENT, dp(46)).apply { topMargin = dp(8) })

        dialog.setContentView(sheet)
        dialog.window?.apply {
            setBackgroundDrawable(ColorDrawable(Color.TRANSPARENT))
            setGravity(Gravity.BOTTOM)
            setLayout(MATCH_PARENT, WRAP_CONTENT)
            attributes = attributes.apply {
                y = dp(12)
                flags = flags or WindowManager.LayoutParams.FLAG_DIM_BEHIND
                dimAmount = 0.55f
            }
        }
        dialog.show()
    }

    private fun showRefreshRateDialog() {
        val options = listOf(0, 120, 90, 60).filter { it == 0 || it <= detectedMaxHz }
        val labels = options.map { hz ->
            if (hz == 0) getString(R.string.refresh_rate_auto_value, detectedMaxHz)
            else getString(R.string.refresh_rate_hz, hz)
        }.toTypedArray()
        val currentIdx = options.indexOf(session.windows.refreshRate).coerceAtLeast(0)
        AlertDialog.Builder(this)
            .setTitle(R.string.refresh_rate_dialog_title)
            .setSingleChoiceItems(labels, currentIdx) { dialog, which ->
                session.windows.refreshRate = options[which]
                refreshUi()
                dialog.dismiss()
            }
            .setNegativeButton(android.R.string.cancel, null)
            .show()
    }

    private fun refreshUi() {
        val w = session.windows
        val unpacked = java.io.File(w.drive, "Windows/System32/ntdll.dll").isFile
        val running = session.state == Session.State.Running || session.state == Session.State.Starting

        heroStatusLine.text = when {
            running -> "${getString(R.string.oneos_status_running)} · ${session.targetRefreshRate()} Hz"
            unpacked && rootStatus.available -> "Ready to switch · ${session.targetRefreshRate()} Hz · Build 10.0.15254"
            unpacked -> "Grant root in KernelSU / Magisk to switch"
            else -> "${getString(R.string.oneos_status_setup)} · ${BuildConfig.IMAGE_TAG}"
        }

        primaryButton.text = when {
            running -> getString(R.string.oneos_resume_button)
            unpacked -> getString(R.string.oneos_switch_button)
            else -> getString(R.string.oneos_setup_button)
        }
        secondaryButton.visibility = if (running) View.VISIBLE else View.GONE

        val targetHz = session.targetRefreshRate()
        checkDisplayVal.text = "${Build.MANUFACTURER} ${Build.MODEL} · ${detectedMaxHz} Hz max (Target ${targetHz} Hz)"
        checkDisplayVal.setTextColor(if (targetHz >= 90) okText else textSecondary)
        checkDisplayBadge.text = "✓"
        checkDisplayBadge.background = roundedDrawable(okFill, 16f)

        if (rootStatus.available) {
            checkRootVal.text = "${getString(R.string.oneos_status_root_yes, rootStatus.provider)} · Real OneOS takeover ready"
            checkRootVal.setTextColor(okText)
            checkRootBadge.text = "✓"
            checkRootBadge.background = roundedDrawable(okFill, 16f)
        } else {
            checkRootVal.text = "Root not granted yet — allow OneWin10 in KernelSU / Magisk"
            checkRootVal.setTextColor(warnFill)
            checkRootBadge.text = "!"
            checkRootBadge.background = roundedDrawable(warnFill, 16f)
        }

        val gpuLabel = if (w.gpu) "Vulkan GPU (pntgpu) active" else "CPU WARP renderer"
        checkGpuVal.text = "$gpuLabel · $packageName"
        checkGpuBadge.text = "✓"
        checkGpuBadge.background = roundedDrawable(okFill, 16f)

        refreshRateValue.text = if (w.refreshRate == 0) {
            getString(R.string.refresh_rate_auto_value, detectedMaxHz)
        } else {
            getString(R.string.refresh_rate_hz, w.refreshRate)
        }
    }

    private fun oneUiCard(): LinearLayout = LinearLayout(this).apply {
        orientation = LinearLayout.VERTICAL
        background = roundedDrawable(cardBg, 26f)
        setPadding(dp(18), dp(18), dp(18), dp(18))
    }

    private fun sectionHeader(text: String): TextView = TextView(this).apply {
        this.text = text
        setTextColor(primaryText)
        setTextSize(TypedValue.COMPLEX_UNIT_SP, 13f)
        typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
        setPadding(0, 0, 0, dp(10))
    }

    private fun toggleRow(title: String, subtitle: String, checked: Boolean, onChanged: (Boolean) -> Unit): View {
        val row = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, dp(10), 0, dp(10))
        }
        val col = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        col.addView(TextView(this).apply {
            text = title
            setTextColor(textPrimary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 15.5f)
        })
        col.addView(TextView(this).apply {
            text = subtitle
            setTextColor(textSecondary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
            setPadding(0, dp(2), dp(12), 0)
        })
        val sw = OneUiSwitch(this, primaryBlue, if (isDark) 0xFF4A4A4D.toInt() else 0xFFC8C8CC.toInt()).apply {
            isChecked = checked
            onToggle = onChanged
        }
        row.setOnClickListener { sw.toggle() }
        row.addView(col, LinearLayout.LayoutParams(0, WRAP_CONTENT, 1f))
        row.addView(sw, LinearLayout.LayoutParams(dp(48), dp(28)))
        return row
    }

    private fun actionRow(title: String, subtitle: String, onClick: () -> Unit): View {
        val row = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(0, dp(11), 0, dp(11))
            setOnClickListener { onClick() }
        }
        row.addView(TextView(this).apply {
            text = title
            setTextColor(textPrimary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 15.5f)
        })
        row.addView(TextView(this).apply {
            text = subtitle
            setTextColor(textSecondary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
            setPadding(0, dp(2), 0, 0)
        })
        return row
    }

    private fun divider(): View = View(this).apply {
        setBackgroundColor(dividerColor)
        layoutParams = LinearLayout.LayoutParams(MATCH_PARENT, 1)
    }

    private fun spacer(heightDp: Int): View = View(this).apply {
        layoutParams = LinearLayout.LayoutParams(MATCH_PARENT, dp(heightDp))
    }

    private fun roundedDrawable(color: Int, radiusDp: Float): GradientDrawable = GradientDrawable().apply {
        setColor(color)
        cornerRadius = dp(radiusDp.roundToInt()).toFloat()
    }

    private fun dp(v: Int): Int = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP,
        v.toFloat(),
        resources.displayMetrics,
    ).roundToInt()

    /** Custom Samsung One UI 9 pill toggle switch. */
    private class OneUiSwitch(
        activity: OneOsDashboardActivity,
        private val onColor: Int,
        private val offColor: Int,
    ) : View(activity) {
        private val trackPaint = Paint(Paint.ANTI_ALIAS_FLAG)
        private val thumbPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.WHITE }
        private val rect = RectF()
        var onToggle: (Boolean) -> Unit = {}
        var isChecked: Boolean = false
            set(value) {
                field = value
                invalidate()
            }

        init {
            setOnClickListener { toggle() }
        }

        fun toggle() {
            isChecked = !isChecked
            onToggle(isChecked)
        }

        override fun onDraw(canvas: Canvas) {
            val h = height.toFloat()
            val w = width.toFloat()
            val r = h / 2f
            trackPaint.color = if (isChecked) onColor else offColor
            rect.set(0f, 0f, w, h)
            canvas.drawRoundRect(rect, r, r, trackPaint)
            val pad = h * 0.12f
            val thumbR = (h - pad * 2f) / 2f
            val cx = if (isChecked) w - pad - thumbR else pad + thumbR
            canvas.drawCircle(cx, h / 2f, thumbR, thumbPaint)
        }
    }

    /** OneOS hero artwork card: signature OneOS blue -> purple gradient + Windows 10 Mobile live-tile phone. */
    private class OneOsWindowsArtworkView(activity: OneOsDashboardActivity) : View(activity) {
        private val density = resources.displayMetrics.density
        private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG)
        private val glowPaint = Paint(Paint.ANTI_ALIAS_FLAG)
        private val outlinePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            color = 0x28FFFFFF
            strokeWidth = 1f * density
        }
        private val tilePaint = Paint(Paint.ANTI_ALIAS_FLAG)
        private val phoneStroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            color = 0x66FFFFFF
            strokeWidth = 2f * density
        }
        private val cardRect = RectF()
        private val phoneRect = RectF()
        private val tileRect = RectF()

        override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
            super.onSizeChanged(w, h, oldw, oldh)
            val fw = w.coerceAtLeast(1).toFloat()
            val fh = h.coerceAtLeast(1).toFloat()
            bgPaint.shader = LinearGradient(
                0f, 0f, fw, fh,
                intArrayOf(0xFF1C5FD6.toInt(), 0xFF3352D8.toInt(), 0xFF5B3FCB.toInt()),
                floatArrayOf(0f, 0.52f, 1f),
                Shader.TileMode.CLAMP,
            )
            glowPaint.shader = LinearGradient(
                0f, fh, fw, 0f,
                intArrayOf(0x30FFFFFF, 0x00FFFFFF),
                null,
                Shader.TileMode.CLAMP,
            )
        }

        override fun onDraw(canvas: Canvas) {
            val r = 26f * density
            cardRect.set(0f, 0f, width.toFloat(), height.toFloat())
            canvas.drawRoundRect(cardRect, r, r, bgPaint)
            canvas.drawRoundRect(cardRect, r, r, glowPaint)
            canvas.drawRoundRect(cardRect, r, r, outlinePaint)

            val phoneW = 96f * density
            val phoneH = 166f * density
            val left = (width - phoneW) / 2f
            val top = (height - phoneH) / 2f
            phoneRect.set(left, top, left + phoneW, top + phoneH)

            tilePaint.color = 0x2A000000
            canvas.drawRoundRect(phoneRect, 18f * density, 18f * density, tilePaint)
            canvas.drawRoundRect(phoneRect, 18f * density, 18f * density, phoneStroke)

            val pad = 11f * density
            val gap = 5f * density
            val innerW = phoneW - pad * 2f
            val colW = (innerW - gap) / 2f
            val x0 = left + pad
            val x1 = x0 + colW + gap
            var y = top + 18f * density

            tilePaint.color = 0xEEFFFFFF.toInt()
            tileRect.set(x0, y, x0 + innerW, y + 36f * density)
            canvas.drawRoundRect(tileRect, 4f * density, 4f * density, tilePaint)
            y += 36f * density + gap

            tilePaint.color = 0xB8FFFFFF.toInt()
            tileRect.set(x0, y, x0 + colW, y + colW)
            canvas.drawRoundRect(tileRect, 4f * density, 4f * density, tilePaint)
            tilePaint.color = 0x85FFFFFF.toInt()
            tileRect.set(x1, y, x1 + colW, y + colW)
            canvas.drawRoundRect(tileRect, 4f * density, 4f * density, tilePaint)
            y += colW + gap

            tilePaint.color = 0x70FFFFFF.toInt()
            tileRect.set(x0, y, x0 + colW, y + 26f * density)
            canvas.drawRoundRect(tileRect, 4f * density, 4f * density, tilePaint)
            tilePaint.color = 0xCCFFFFFF.toInt()
            tileRect.set(x1, y, x1 + colW, y + 26f * density)
            canvas.drawRoundRect(tileRect, 4f * density, 4f * density, tilePaint)
        }
    }
}
