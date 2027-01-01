package run.w10m.app

import android.app.Activity
import android.app.AlertDialog
import android.content.Intent
import android.content.res.Configuration
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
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
import android.view.WindowInsetsController
import android.widget.Button
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.Switch
import android.widget.TextView
import kotlin.math.roundToInt

/**
 * Original OneOS (Samsung One UI 9) visual design adapted exclusively for Windows 10 Mobile.
 *
 * Uses OneOS's authentic light/dark adaptive palette (#F6F6F6 / #000000 page, #FFFFFF / #171717
 * 26dp cards, #1C5FD6 / #2F6FE0 OneOS primary blue, #5B3FCB guest purple, #F2F5FB / #23272F 16dp
 * check tiles, full-pill buttons, two-tone toolbar wordmark, and "Ways back to One UI" tiles).
 */
class OneOsDashboardActivity : Activity() {
    private lateinit var session: Session
    private lateinit var heroStatusLine: TextView
    private lateinit var primaryButton: Button
    private lateinit var secondaryButton: Button
    private lateinit var refreshRateValue: TextView
    private lateinit var checkDisplayVal: TextView
    private lateinit var checkRootVal: TextView
    private lateinit var checkGpuVal: TextView

    private var detectedMaxHz: Int = 60
    private var rootStatus: OneOsRootBooster.RootStatus = OneOsRootBooster.RootStatus(false, "none")

    private val isDark: Boolean
        get() = (resources.configuration.uiMode and Configuration.UI_MODE_NIGHT_MASK) == Configuration.UI_MODE_NIGHT_YES

    // Exact OneOS design tokens (values/colors.xml & values-night/colors.xml)
    private val pageBg get() = if (isDark) 0xFF000000.toInt() else 0xFFF6F6F6.toInt()
    private val cardBg get() = if (isDark) 0xFF171717.toInt() else 0xFFFFFFFF.toInt()
    private val tileBg get() = if (isDark) 0xFF23272F.toInt() else 0xFFF2F5FB.toInt()
    private val wayChipBg get() = if (isDark) 0xFF2C313A.toInt() else 0xFFE3E6EE.toInt()
    private val primaryBlue get() = if (isDark) 0xFF2F6FE0.toInt() else 0xFF1C5FD6.toInt()
    private val primaryText get() = if (isDark) 0xFF6E9BFF.toInt() else 0xFF1C5FD6.toInt()
    private val textPrimary get() = if (isDark) 0xFFFAFAFA.toInt() else 0xFF1C1C1C.toInt()
    private val textSecondary get() = if (isDark) 0xFFA6A6A6.toInt() else 0xFF5E5E5E.toInt()
    private val secondaryBtnBg get() = if (isDark) 0xFF333333.toInt() else 0xFFEBEBEB.toInt()
    private val dividerColor get() = if (isDark) 0xFF262626.toInt() else 0xFFE6E6E6.toInt()
    private val okText get() = if (isDark) 0xFF4CD98A.toInt() else 0xFF0E7F4D.toInt()

    private val stateWatcher: (Session.State) -> Unit = {
        runOnUiThread { refreshUi() }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        try {
            session = Session.get(this)
            runCatching { detectDisplayRefreshRate() }
            setContentView(buildContentView())
            applySystemBars()

            Thread({
                val status = runCatching { OneOsRootBooster.probe() }.getOrElse { OneOsRootBooster.RootStatus(false, "none") }
                rootStatus = status
                runOnUiThread { if (!isFinishing && !isDestroyed) runCatching { refreshUi() } }
            }, "oneos-root-probe").apply { isDaemon = true }.start()
        } catch (t: Throwable) {
            // Fallback screen: never silently crash on launch; show error and allow opening Windows directly.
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
            box.addView(Button(this).apply {
                text = "Open Windows 10 Mobile"
                setOnClickListener {
                    startActivity(Intent(this@OneOsDashboardActivity, MainActivity::class.java))
                    finish()
                }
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

    private fun buildContentView(): View {
        val scroll = ScrollView(this).apply {
            setBackgroundColor(pageBg)
            isFillViewport = true
        }
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(16), dp(14), dp(16), dp(36))
        }

        // 1. Original OneOS Top Bar (brand logo + "One" + blue "Win10" + Settings icon)
        root.addView(buildToolbar())
        root.addView(spacer(10))

        // 2. Original OneOS Hero Section (rounded artwork card + overline + big light title + status line)
        root.addView(buildHeroSection())
        root.addView(spacer(14))

        // 3. OneOS Pre-Boot / Readiness Check Tiles Card (26dp card with 16dp check tiles)
        root.addView(buildCheckCard())
        root.addView(spacer(14))

        // 4. OneOS "Ways back to One UI" Card
        root.addView(buildWaysBackCard())
        root.addView(spacer(14))

        // 5. OneOS Performance & 120 Hz Settings Card
        root.addView(buildPerformanceCard())
        root.addView(spacer(14))

        // 6. OneOS Tools Card (Files, App Installer, Full Settings)
        root.addView(buildToolsCard())

        scroll.addView(root, MATCH_PARENT, WRAP_CONTENT)
        return scroll
    }

    private fun buildToolbar(): View {
        val bar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(4), dp(8), dp(4), dp(8))
        }

        // Original OneOS blue icon badge with dual-card mark
        val badge = FrameLayout(this).apply {
            background = roundedDrawable(0xFF387AFF.toInt(), 10f)
        }
        val mark = ImageView(this).apply {
            setImageResource(R.drawable.ic_launcher_foreground)
            scaleType = ImageView.ScaleType.CENTER_CROP
        }
        badge.addView(mark, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
        bar.addView(badge, LinearLayout.LayoutParams(dp(34), dp(34)).apply { marginEnd = dp(12) })

        // Two-tone OneOS wordmark: "One" + blue "Win10" (mirrors LauncherActivity.kt)
        val appTitle = getString(R.string.app_name)
        val wordmark = SpannableString(appTitle).apply {
            if (length > 3) setSpan(ForegroundColorSpan(primaryBlue), 3, length, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE)
        }
        val title = TextView(this).apply {
            text = wordmark
            setTextColor(textPrimary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 23f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
        }
        bar.addView(title, LinearLayout.LayoutParams(0, WRAP_CONTENT, 1f))

        // Settings gear icon button on the right (like OneOS LauncherActivity menu)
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

        // OneOS Hero Artwork Card (26dp corners, OneOS blue -> purple gradient + Windows 10 Mobile live-tile art)
        val art = OneOsWindowsArtworkView(this)
        box.addView(art, LinearLayout.LayoutParams(MATCH_PARENT, dp(220)))

        // Overline ("ONEOS · SINGLE SYSTEM")
        box.addView(TextView(this).apply {
            text = "ONEOS · WINDOWS 10 MOBILE"
            setTextColor(primaryText)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
            letterSpacing = 0.08f
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            setPadding(0, dp(16), 0, 0)
        })

        // Big One UI 9 light hero title (home_hero_title style)
        box.addView(TextView(this).apply {
            text = getString(R.string.oneos_system_title)
            setTextColor(textPrimary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 30f)
            typeface = Typeface.create("sans-serif-light", Typeface.NORMAL)
            gravity = Gravity.CENTER
            setPadding(0, dp(4), 0, 0)
        })

        // Subtitle / live status line
        heroStatusLine = TextView(this).apply {
            setTextColor(textSecondary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 14f)
            gravity = Gravity.CENTER
            setPadding(dp(12), dp(6), dp(12), dp(18))
        }
        box.addView(heroStatusLine)

        // Primary OneOS full-pill button (Switch / Setup / Resume)
        primaryButton = Button(this).apply {
            isAllCaps = false
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 15.5f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            background = roundedDrawable(primaryBlue, 28f)
            setPadding(dp(24), dp(14), dp(24), dp(14))
            setOnClickListener { switchToWindows() }
        }
        box.addView(primaryButton, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT))

        // Secondary OneOS pill button (only visible if a setup/background session needs stopping)
        secondaryButton = Button(this).apply {
            isAllCaps = false
            text = getString(R.string.turn_off)
            setTextColor(textPrimary)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 14.5f)
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            background = roundedDrawable(secondaryBtnBg, 28f)
            setPadding(dp(20), dp(12), dp(20), dp(12))
            visibility = View.GONE
            setOnClickListener { session.turnOff() }
        }
        box.addView(secondaryButton, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT).apply {
            topMargin = dp(10)
        })

        return box
    }

    private fun buildCheckCard(): View {
        val card = oneUiCard()
        card.addView(sectionHeader("System check"))

        checkDisplayVal = addCheckTile(card, "Display refresh rate", "Detecting…")
        card.addView(spacer(8))
        checkRootVal = addCheckTile(card, "Root & process limit", "Checking…")
        card.addView(spacer(8))
        checkGpuVal = addCheckTile(card, "Graphics & package", "Checking…")

        return card
    }

    private fun addCheckTile(parent: LinearLayout, label: String, initialValue: String): TextView {
        val tile = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            background = roundedDrawable(tileBg, 16f)
            setPadding(dp(14), dp(12), dp(14), dp(12))
        }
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
        return valView
    }

    private fun buildWaysBackCard(): View {
        val card = oneUiCard()
        card.addView(sectionHeader("Returning to One UI"))

        card.addView(wayTile(
            chipBg = primaryBlue,
            chipText = "UI",
            chipTextColor = Color.WHITE,
            title = "Back to One UI app",
            subtitle = "Tap the \"Back to One UI\" tile on Windows 10 Mobile Start screen",
        ))
        card.addView(spacer(8))
        card.addView(wayTile(
            chipBg = wayChipBg,
            chipText = "VOL",
            chipTextColor = textPrimary,
            title = "Volume Up + Volume Down",
            subtitle = "Hold both volume buttons for 3 seconds anywhere inside Windows",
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
        row.addView(chip, LinearLayout.LayoutParams(dp(40), dp(40)).apply { marginEnd = dp(12) })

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
        card.addView(toggleRow(getString(R.string.oneos_trim_bg), getString(R.string.oneos_trim_bg_about), w.trimBackgroundOnSwitch) {
            w.trimBackgroundOnSwitch = it
        })
        card.addView(divider())
        card.addView(toggleRow(getString(R.string.show_fps), getString(R.string.show_fps_about), w.showFps) {
            w.showFps = it
        })

        return card
    }

    private fun buildToolsCard(): View {
        val card = oneUiCard()
        card.addView(sectionHeader("Windows Store & Tools"))

        card.addView(actionRow("Windows 10 Mobile App Store", "Download Live Store, WUT & community .appx/.xap apps") {
            showCommunityStoreDialog()
        })
        card.addView(divider())
        card.addView(actionRow(getString(R.string.installer_title), "Install downloaded .appx, .appxbundle, .msix, .xap") {
            startActivity(Intent(this, InstallActivity::class.java))
        })
        card.addView(divider())
        card.addView(actionRow(getString(R.string.files_title), getString(R.string.files)) {
            startActivity(Intent(this, FilesActivity::class.java))
        })
        card.addView(divider())
        card.addView(actionRow(getString(R.string.settings_title), "AOT compiler, sensors, logs, image management") {
            startActivity(Intent(this, SettingsActivity::class.java))
        })

        return card
    }

    private fun showCommunityStoreDialog() {
        val items = arrayOf(
            "Windows Universal Tool (WUT) — Store & Apps Repository",
            "Live Store (W10M Community Store on GitHub)",
            "AppX4Fun — Windows 10 Mobile .appx / .xap Archive",
            "Install a local .appx / .appxbundle / .xap file",
        )
        val urls = arrayOf(
            "https://github.com/basharast/wut/releases",
            "https://github.com/W10M-Group",
            "https://www.appx4fun.com/",
            null,
        )
        AlertDialog.Builder(this)
            .setTitle("Windows 10 Mobile App Store")
            .setItems(items) { _, which ->
                val url = urls[which]
                if (url != null) {
                    runCatching { startActivity(Intent(Intent.ACTION_VIEW, android.net.Uri.parse(url))) }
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
            // First-time download & unpack of windows.w10p (occurs once before switching)
            session.opened()
            startActivity(Intent(this, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_REORDER_TO_FRONT))
            return
        }
        // Always re-probe root on click in case the user just granted Superuser in KernelSU/Magisk
        val status = OneOsRootBooster.probe(force = true)
        rootStatus = status
        refreshUi()

        if (status.available) {
            // Real OneOS takeover mode: always use FULL physical screen resolution (no Android status bar)
            // so 1:1 physical pixels align with raw evdev 0..4095 touch coordinates without any Y-axis offset.
            val phys = Bars.screen(this)
            val sw = phys.width.coerceIn(640, 3840)
            val sh = phys.height.coerceIn(800, 3840)
            val hz = session.targetRefreshRate()
            AlertDialog.Builder(this)
                .setTitle("Switch to Windows 10 Mobile?")
                .setMessage(
                    "OneWin10 will stop One UI and switch directly into Windows 10 Mobile (${sw}x${sh} @ ${hz} Hz).\n\n" +
                        "To return to One UI, tap \"Back to One UI\" on Start or hold Volume Up + Volume Down for 3 seconds.\n\n" +
                        "If anything goes wrong, One UI recovers automatically."
                )
                .setPositiveButton("Switch now") { _, _ ->
                    session.stop()
                    val res = OneOsTakeoverSwitcher.switchToWindows(this, w, sw, sh, hz)
                    android.widget.Toast.makeText(this, res.message, android.widget.Toast.LENGTH_LONG).show()
                }
                .setNegativeButton(android.R.string.cancel, null)
                .show()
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
        val hasImage = unpacked || w.packed || !w.lacksPack()
        val running = session.state == Session.State.Running || session.state == Session.State.Starting

        heroStatusLine.text = when {
            running -> "${getString(R.string.oneos_status_running)} · ${session.targetRefreshRate()} Hz"
            unpacked && rootStatus.available -> "Ready for OneOS System Switch · ${session.targetRefreshRate()} Hz"
            hasImage -> "${getString(R.string.oneos_status_ready)} · ARM64 Build 10.0.15254"
            else -> "${getString(R.string.oneos_status_setup)} · ${BuildConfig.IMAGE_TAG}"
        }

        primaryButton.text = when {
            running -> getString(R.string.oneos_resume_button)
            unpacked -> getString(R.string.oneos_switch_button)
            else -> getString(R.string.oneos_setup_button)
        }
        secondaryButton.visibility = if (running) View.VISIBLE else View.GONE

        val targetHz = session.targetRefreshRate()
        checkDisplayVal.text = "${Build.MANUFACTURER} ${Build.MODEL} · Max ${detectedMaxHz} Hz (Target ${targetHz} Hz)"
        checkDisplayVal.setTextColor(if (targetHz >= 90) okText else textSecondary)

        checkRootVal.text = if (rootStatus.available) {
            getString(R.string.oneos_status_root_yes, rootStatus.provider) + " · 32-process limit auto-lifted"
        } else {
            getString(R.string.oneos_status_root_no)
        }
        checkRootVal.setTextColor(if (rootStatus.available) okText else textSecondary)

        val gpuLabel = if (w.gpu) "Vulkan GPU (pntgpu) enabled" else "CPU WARP renderer"
        checkGpuVal.text = "$gpuLabel · Package $packageName"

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
        val sw = Switch(this).apply {
            isChecked = checked
            setOnCheckedChangeListener { _, isChecked -> onChanged(isChecked) }
        }
        row.setOnClickListener { sw.toggle() }
        row.addView(col, LinearLayout.LayoutParams(0, WRAP_CONTENT, 1f))
        row.addView(sw)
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

    /**
     * Custom OneOS-style hero artwork card: OneOS signature blue (#1C5FD6) to guest purple (#5B3FCB)
     * gradient canvas with a crisp Windows 10 Mobile live-tile phone silhouette.
     */
    private class OneOsWindowsArtworkView(activity: OneOsDashboardActivity) : View(activity) {
        private val density = resources.displayMetrics.density
        private val bgPaint = Paint(Paint.ANTI_ALIAS_FLAG)
        private val glowPaint = Paint(Paint.ANTI_ALIAS_FLAG)
        private val tilePaint = Paint(Paint.ANTI_ALIAS_FLAG)
        private val phoneStroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            color = 0x55FFFFFF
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
                intArrayOf(0x33FFFFFF, 0x00FFFFFF),
                null,
                Shader.TileMode.CLAMP,
            )
        }

        override fun onDraw(canvas: Canvas) {
            val r = 26f * density
            cardRect.set(0f, 0f, width.toFloat(), height.toFloat())
            canvas.drawRoundRect(cardRect, r, r, bgPaint)
            canvas.drawRoundRect(cardRect, r, r, glowPaint)

            // Centered minimalist Windows 10 Mobile phone frame with Live Tiles
            val phoneW = 92f * density
            val phoneH = 160f * density
            val left = (width - phoneW) / 2f
            val top = (height - phoneH) / 2f
            phoneRect.set(left, top, left + phoneW, top + phoneH)

            tilePaint.color = 0x26000000
            canvas.drawRoundRect(phoneRect, 18f * density, 18f * density, tilePaint)
            canvas.drawRoundRect(phoneRect, 18f * density, 18f * density, phoneStroke)

            // Live tile grid inside the phone frame
            val pad = 11f * density
            val gap = 5f * density
            val innerW = phoneW - pad * 2f
            val colW = (innerW - gap) / 2f
            val x0 = left + pad
            val x1 = x0 + colW + gap
            var y = top + 18f * density

            // Wide top tile
            tilePaint.color = 0xEEFFFFFF.toInt()
            tileRect.set(x0, y, x0 + innerW, y + 34f * density)
            canvas.drawRoundRect(tileRect, 4f * density, 4f * density, tilePaint)
            y += 34f * density + gap

            // Two medium square tiles
            tilePaint.color = 0xB8FFFFFF.toInt()
            tileRect.set(x0, y, x0 + colW, y + colW)
            canvas.drawRoundRect(tileRect, 4f * density, 4f * density, tilePaint)
            tilePaint.color = 0x85FFFFFF.toInt()
            tileRect.set(x1, y, x1 + colW, y + colW)
            canvas.drawRoundRect(tileRect, 4f * density, 4f * density, tilePaint)
            y += colW + gap

            // Bottom row: 1 medium + 2 small tiles
            tilePaint.color = 0x70FFFFFF.toInt()
            tileRect.set(x0, y, x0 + colW, y + 26f * density)
            canvas.drawRoundRect(tileRect, 4f * density, 4f * density, tilePaint)
            tilePaint.color = 0xCCFFFFFF.toInt()
            tileRect.set(x1, y, x1 + colW, y + 26f * density)
            canvas.drawRoundRect(tileRect, 4f * density, 4f * density, tilePaint)
        }
    }
}
