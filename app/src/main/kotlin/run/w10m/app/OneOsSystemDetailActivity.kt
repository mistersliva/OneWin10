package run.w10m.app

import android.content.Intent
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.util.TypedValue
import android.view.Gravity
import android.view.Menu
import android.view.MenuItem
import android.view.View
import android.view.ViewGroup.LayoutParams.MATCH_PARENT
import android.view.ViewGroup.LayoutParams.WRAP_CONTENT
import android.widget.Button
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import androidx.appcompat.app.AppCompatDelegate
import dev.oneuiproject.oneui.layout.ToolbarLayout
import dev.oneuiproject.oneui.R as OuiIcons
import java.io.File
import kotlin.math.roundToInt

/**
 * Screen 2 (System Detail) built with the REAL Samsung One UI 9 (SESL9) `ToolbarLayout`,
 * native One UI 9 icons (`io.github.oneuiproject:icons`), and One UI 9 `AlertDialog`s —
 * matching `akshaynexus/OneiOS` pixel for pixel.
 */
class OneOsSystemDetailActivity : AppCompatActivity() {
    private lateinit var session: Session
    private lateinit var toolbarLayout: ToolbarLayout
    private lateinit var statusIcon: TextView
    private lateinit var statusTitle: TextView
    private lateinit var statusSub: TextView
    private lateinit var thisPhoneSub: TextView
    private lateinit var runtimeSub: TextView
    private lateinit var displayGpuSub: TextView
    private lateinit var switchBtn: Button

    private var detectedMaxHz: Int = 60
    private var rootStatus = OneOsRootBooster.RootStatus(false, "none")

    private val stateWatcher: (Session.State) -> Unit = {
        runOnUiThread { if (!isFinishing && !isDestroyed) runCatching { refreshUi() } }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        AppCompatDelegate.setDefaultNightMode(AppCompatDelegate.MODE_NIGHT_YES)
        super.onCreate(savedInstanceState)
        session = Session.get(this)
        runCatching { detectDisplayRefreshRate() }
        setContentView(R.layout.activity_oneos_detail)

        toolbarLayout = findViewById(R.id.toolbar_layout)
        toolbarLayout.setTitle("Windows 10", "Windows 10")
        toolbarLayout.setSubtitle("${Build.MODEL} · PocketNT (Native) · 15254")
        toolbarLayout.setNavigationButtonIcon(getDrawable(OuiIcons.drawable.ic_oui_back))
        toolbarLayout.setNavigationButtonOnClickListener { finish() }
        setSupportActionBar(toolbarLayout.toolbar)

        populateContent(findViewById(R.id.detail_content), findViewById(R.id.detail_footer))

        Thread({
            rootStatus = runCatching { OneOsRootBooster.probe() }.getOrElse { OneOsRootBooster.RootStatus(false, "none") }
            runOnUiThread { if (!isFinishing && !isDestroyed) runCatching { refreshUi() } }
        }, "oneos-detail-probe").apply { isDaemon = true }.start()
    }

    override fun onStart() {
        super.onStart()
        session.watch(stateWatcher)
        runCatching { refreshUi() }
    }

    override fun onStop() {
        session.unwatch(stateWatcher)
        super.onStop()
    }

    override fun onCreateOptionsMenu(menu: Menu): Boolean {
        menu.add(0, 1, 0, "Install .appx / .xap")
        menu.add(0, 2, 1, "Files & Transfer")
        menu.add(0, 3, 2, "Last session logs")
        menu.add(0, 4, 3, "Full Settings")
        return true
    }

    override fun onOptionsItemSelected(item: MenuItem): Boolean = when (item.itemId) {
        android.R.id.home -> { finish(); true }
        1 -> { startActivity(Intent(this, InstallActivity::class.java)); true }
        2 -> { startActivity(Intent(this, FilesActivity::class.java)); true }
        3 -> { startActivity(Intent(this, OneOsBootProgressActivity::class.java).putExtra(OneOsBootProgressActivity.EXTRA_VIEW_ONLY, true)); true }
        4 -> { startActivity(Intent(this, SettingsActivity::class.java)); true }
        else -> super.onOptionsItemSelected(item)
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

    private fun populateContent(body: LinearLayout, footer: LinearLayout) {
        // Card 1: Ready to switch + Help and recovery
        val card1 = darkCard()

        val statusRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, dp(4), 0, dp(16))
        }
        statusIcon = TextView(this).apply {
            text = "✓"
            setTextColor(Color.BLACK)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 16f)
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            background = roundedDrawable(GREEN, 18f)
        }
        statusRow.addView(statusIcon, LinearLayout.LayoutParams(dp(34), dp(34)).apply { marginEnd = dp(18) })

        val statusCol = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        statusTitle = TextView(this).apply {
            text = "Ready to switch"
            setTextColor(GREEN)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 21f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
        }
        statusSub = TextView(this).apply {
            text = "The last check passed. One UI will close while Windows 10 runs."
            setTextColor(MUTED)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 14.5f)
            setPadding(0, dp(4), 0, 0)
        }
        statusCol.addView(statusTitle)
        statusCol.addView(statusSub)
        statusRow.addView(statusCol, LinearLayout.LayoutParams(0, WRAP_CONTENT, 1f))
        card1.addView(statusRow)
        card1.addView(divider())

        val helpRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, dp(16), 0, dp(4))
            setOnClickListener { showHelpDialog() }
        }
        val volIcon = ImageView(this).apply {
            setImageResource(OuiIcons.drawable.ic_oui_audio_outline)
            setColorFilter(0xFF6E9BFF.toInt())
            background = roundedDrawable(0xFF232B42.toInt(), 20f)
            val p = dp(9)
            setPadding(p, p, p, p)
        }
        helpRow.addView(volIcon, LinearLayout.LayoutParams(dp(40), dp(40)).apply { marginEnd = dp(16) })

        val helpCol = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        helpCol.addView(TextView(this).apply {
            text = "Help and recovery"
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 18.5f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
        })
        helpCol.addView(TextView(this).apply {
            text = "Hold both volume buttons for 3 seconds or open OneWIN inside Windows to return to One UI."
            setTextColor(MUTED)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 14f)
            setPadding(0, dp(4), dp(8), 0)
        })
        helpRow.addView(helpCol, LinearLayout.LayoutParams(0, WRAP_CONTENT, 1f))
        helpRow.addView(ImageView(this).apply {
            setImageResource(OuiIcons.drawable.ic_oui_arrow_right)
            setColorFilter(Color.WHITE)
        }, LinearLayout.LayoutParams(dp(20), dp(20)))
        card1.addView(helpRow)
        body.addView(card1)

        // Section Label: "On this phone"
        body.addView(TextView(this).apply {
            text = "On this phone"
            setTextColor(MUTED)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 14.5f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            setPadding(dp(16), dp(22), dp(16), dp(10))
        })

        // Card 2: On this phone
        val card2 = darkCard()
        thisPhoneSub = addInfoRow(card2, "This phone", "Checking…") {}
        card2.addView(divider())
        runtimeSub = addInfoRow(card2, "Runtime", "Checking…") {}
        card2.addView(divider())
        displayGpuSub = addInfoRow(card2, "Display & GPU", "Checking…") { showDisplayGpuDialog() }
        card2.addView(divider())
        addInfoRow(card2, "OneWIN Store & Apps", "Pre-installed inside Windows (127.0.0.1:8088) · Tap to install .appx / .xap") {
            showStoreDialog()
        }
        card2.addView(divider())
        addInfoRow(card2, "Last session logs", "View session.log, host.log & kernel.log from /data/local/tmp/onewin10") {
            startActivity(Intent(this, OneOsBootProgressActivity::class.java).putExtra(OneOsBootProgressActivity.EXTRA_VIEW_ONLY, true))
        }
        body.addView(card2)

        // Pinned One UI 9 bottom pill button
        switchBtn = Button(this).apply {
            isAllCaps = false
            text = "Switch to Windows 10"
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 17f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            background = roundedDrawable(0xFF38383A.toInt(), 28f)
            setOnClickListener { onSwitchClicked() }
        }
        footer.addView(switchBtn, LinearLayout.LayoutParams(MATCH_PARENT, dp(56)))
    }

    private fun addInfoRow(parent: LinearLayout, title: String, subtitle: String, onClick: () -> Unit): TextView {
        val row = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(0, dp(14), 0, dp(14))
            setOnClickListener { onClick() }
        }
        row.addView(TextView(this).apply {
            text = title
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 18.5f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
        })
        val sub = TextView(this).apply {
            text = subtitle
            setTextColor(MUTED)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 14.5f)
            setPadding(0, dp(4), 0, 0)
        }
        row.addView(sub)
        parent.addView(row, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT))
        return sub
    }

    private fun refreshUi() {
        val w = session.windows
        val unpacked = File(w.drive, "Windows/System32/ntdll.dll").isFile
        val targetHz = session.targetRefreshRate()

        if (unpacked && rootStatus.available) {
            statusIcon.text = "✓"
            statusIcon.background = roundedDrawable(GREEN, 18f)
            statusTitle.text = "Ready to switch"
            statusTitle.setTextColor(GREEN)
            statusSub.text = "The last check passed. One UI will close while Windows 10 runs."
            switchBtn.text = "Switch to Windows 10"
        } else if (!unpacked) {
            statusIcon.text = "↓"
            statusIcon.background = roundedDrawable(0xFF2F6FE0.toInt(), 18f)
            statusTitle.text = "Setup required"
            statusTitle.setTextColor(0xFF6E9BFF.toInt())
            statusSub.text = "Download and unpack Windows 10 Mobile (${BuildConfig.IMAGE_TAG}) first."
            switchBtn.text = "Download Windows 10"
        } else {
            statusIcon.text = "!"
            statusIcon.background = roundedDrawable(0xFFD97706.toInt(), 18f)
            statusTitle.text = "Root required"
            statusTitle.setTextColor(0xFFF59E0B.toInt())
            statusSub.text = "Grant root to OneWin10 ($packageName) in KernelSU / Magisk."
            switchBtn.text = "Check root & switch"
        }

        val rootText = if (rootStatus.available) "root allowed (${rootStatus.provider})" else "root not granted"
        thisPhoneSub.text = "${Build.MANUFACTURER} ${Build.MODEL}, Windows 10 Mobile · $rootText"
        runtimeSub.text = "Version ${BuildConfig.VERSION_NAME} · PocketNT + Vulkan · ${if (unpacked) "image staged" else "not unpacked"}"
        val gpuStr = when {
            !w.gpu -> "CPU WARP"
            w.gpuAllApps -> "Vulkan (All Apps)"
            else -> "Vulkan (Start)"
        }
        displayGpuSub.text = "${targetHz} Hz (max ${detectedMaxHz} Hz) · $gpuStr · Tap to configure"
    }

    private fun onSwitchClicked() {
        val w = session.windows
        val unpacked = File(w.drive, "Windows/System32/ntdll.dll").isFile
        if (!unpacked) {
            session.opened()
            startActivity(Intent(this, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_REORDER_TO_FRONT))
            return
        }
        rootStatus = OneOsRootBooster.probe(force = true)
        refreshUi()
        if (!rootStatus.available) {
            AlertDialog.Builder(this)
                .setTitle("Root required")
                .setMessage("Grant Superuser to OneWin10 ($packageName) in KernelSU / Magisk, then try again.")
                .setPositiveButton("Check again") { _, _ -> onSwitchClicked() }
                .setNegativeButton(android.R.string.cancel, null)
                .show()
            return
        }
        val phys = Bars.screen(this)
        val sw = phys.width.coerceIn(640, 3840)
        val sh = phys.height.coerceIn(800, 3840)
        val hz = session.targetRefreshRate()
        AlertDialog.Builder(this)
            .setTitle("Switch to Windows 10?")
            .setMessage(
                "One UI will close while Windows 10 Mobile runs natively (${sw}×${sh} @ ${hz} Hz).\n\n" +
                    "Open the OneWIN app on Start (logs, temperature, brightness & confirmed return) or hold Volume Up + Volume Down for 3 seconds to return to One UI."
            )
            .setPositiveButton("Switch now") { _, _ ->
                session.stop()
                val res = OneOsTakeoverSwitcher.switchToWindows(this, w, sw, sh, hz)
                if (res.started) {
                    startActivity(Intent(this, OneOsBootProgressActivity::class.java))
                } else {
                    Toast.makeText(this, res.message, Toast.LENGTH_LONG).show()
                }
            }
            .setNegativeButton(android.R.string.cancel, null)
            .show()
    }

    private fun showDisplayGpuDialog() {
        val w = session.windows
        val items = arrayOf(
            "Refresh Rate: ${if (w.refreshRate == 0) "Auto ($detectedMaxHz Hz)" else "${w.refreshRate} Hz"}",
            "Vulkan GPU for Start: ${if (w.gpu) "ON" else "OFF"}",
            "Vulkan GPU for All Apps & DWM: ${if (w.gpuAllApps) "ON" else "OFF"}",
        )
        AlertDialog.Builder(this)
            .setTitle("Display & GPU")
            .setItems(items) { _, which ->
                when (which) {
                    0 -> {
                        val rates = listOf(0, 120, 90, 60).filter { it == 0 || it <= detectedMaxHz }
                        w.refreshRate = rates[(rates.indexOf(w.refreshRate) + 1) % rates.size]
                    }
                    1 -> w.gpu = !w.gpu
                    2 -> w.gpuAllApps = !w.gpuAllApps
                }
                refreshUi()
            }
            .setPositiveButton("Done", null)
            .show()
    }

    private fun showStoreDialog() {
        val items = arrayOf(
            "Install local .appx / .appxbundle / .xap",
            "Windows Universal Tool (WUT) Releases",
            "AppX4Fun (.appx / .xap Archive)",
            "W10M Group on GitHub",
        )
        val urls = arrayOf(
            null,
            "https://github.com/basharast/wut/releases",
            "https://www.appx4fun.com/",
            "https://github.com/W10M-Group",
        )
        AlertDialog.Builder(this)
            .setTitle("OneWIN Store & Apps")
            .setItems(items) { _, which ->
                val u = urls[which]
                if (u == null) startActivity(Intent(this, InstallActivity::class.java))
                else runCatching { startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(u))) }
            }
            .setNegativeButton(android.R.string.cancel, null)
            .show()
    }

    private fun showHelpDialog() {
        AlertDialog.Builder(this)
            .setTitle("Help and recovery")
            .setMessage(
                "• Inside Windows 10 Mobile, tap the OneWIN tile on Start for live CPU/battery temperature, brightness, kernel logs, and confirmed Return to One UI.\n\n" +
                    "• Hardware shortcut: hold Volume Up + Volume Down for 3 seconds anywhere to return to One UI.\n\n" +
                    "• Failsafe: holding Power + Volume Down restarts cleanly into One UI."
            )
            .setPositiveButton("OK", null)
            .show()
    }

    private fun darkCard(): LinearLayout = LinearLayout(this).apply {
        orientation = LinearLayout.VERTICAL
        background = roundedDrawable(0xFF161618.toInt(), 26f)
        setPadding(dp(20), dp(18), dp(20), dp(18))
    }

    private fun divider(): View = View(this).apply {
        setBackgroundColor(0xFF26262A.toInt())
        layoutParams = LinearLayout.LayoutParams(MATCH_PARENT, 1)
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

    private companion object {
        const val GREEN = 0xFF1DB954.toInt()
        const val MUTED = 0xFFA0A0A4.toInt()
    }
}
