package run.w10m.app

import android.app.Activity
import android.app.AlertDialog
import android.app.Dialog
import android.content.Intent
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.ColorDrawable
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.view.ViewGroup.LayoutParams.MATCH_PARENT
import android.view.ViewGroup.LayoutParams.WRAP_CONTENT
import android.view.Window
import android.view.WindowManager
import android.widget.Button
import android.widget.LinearLayout
import android.widget.PopupMenu
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import java.io.File
import kotlin.math.roundToInt

/**
 * Screen 2 (System Detail) matching the exact OneiOS screenshot:
 * - Centered large header: "Windows 10" + "SM-S931B · PocketNT (Native) · 15254"
 * - Back "<" & overflow "⋮" toolbar row
 * - Card 1 (#161618, 26dp): Green check "Ready to switch" + "Help and recovery" (VolUp+VolDown 3s)
 * - Section header: "On this phone"
 * - Card 2 (#161618, 26dp): "This phone", "Runtime", "Display & GPU", "OneWIN Store & Apps"
 * - Pinned bottom pill button (#38383A, 28dp): "Switch to Windows 10"
 */
class OneOsSystemDetailActivity : Activity() {
    private lateinit var session: Session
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
        super.onCreate(savedInstanceState)
        session = Session.get(this)
        runCatching { detectDisplayRefreshRate() }
        setContentView(buildContentView())
        applyBars()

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

    private fun applyBars() {
        runCatching {
            @Suppress("DEPRECATION")
            window.statusBarColor = Color.BLACK
            @Suppress("DEPRECATION")
            window.navigationBarColor = Color.BLACK
            window.decorView.post { runCatching { Bars.dress(window, light = false) } }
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
        val outer = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Color.BLACK)
        }

        // Scrollable body
        val scroll = ScrollView(this).apply { isFillViewport = true }
        val body = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(14), dp(24), dp(14), dp(20))
        }

        // Centered One UI 9 Big Title Header
        body.addView(TextView(this).apply {
            text = "Windows 10"
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 34f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            gravity = Gravity.CENTER
        })
        body.addView(TextView(this).apply {
            text = "${Build.MODEL} · PocketNT (Native) · 15254"
            setTextColor(0xFFA0A0A4.toInt())
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            gravity = Gravity.CENTER
            setPadding(0, dp(8), 0, dp(18))
        })

        // Back "<" and "⋮" row (exact screenshot layout)
        val navRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(6), dp(2), dp(6), dp(14))
        }
        navRow.addView(TextView(this).apply {
            text = "‹"
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 34f)
            setPadding(dp(6), 0, dp(16), 0)
            setOnClickListener { finish() }
        })
        navRow.addView(View(this), LinearLayout.LayoutParams(0, 1, 1f))
        navRow.addView(TextView(this).apply {
            text = "⋮"
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 24f)
            typeface = Typeface.DEFAULT_BOLD
            setPadding(dp(14), dp(4), dp(8), dp(4))
            setOnClickListener { showOverflowMenu(it) }
        })
        body.addView(navRow)

        // Card 1: Status + Help & Recovery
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
        helpRow.addView(TextView(this).apply {
            text = "🔊"
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 16f)
            gravity = Gravity.CENTER
            background = roundedDrawable(0xFF232B42.toInt(), 20f)
        }, LinearLayout.LayoutParams(dp(38), dp(38)).apply { marginEnd = dp(16) })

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
        helpRow.addView(TextView(this).apply {
            text = "›"
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 26f)
        })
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

        // Card 2: This phone / Runtime / Display & GPU / OneWIN Store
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

        scroll.addView(body, MATCH_PARENT, WRAP_CONTENT)
        outer.addView(scroll, LinearLayout.LayoutParams(MATCH_PARENT, 0, 1f))

        // Pinned bottom Switch pill button (exact screenshot #38383A pill!)
        val footer = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Color.BLACK)
            setPadding(dp(20), dp(10), dp(20), dp(22))
        }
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
        outer.addView(footer, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT))

        return outer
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
        showSwitchConfirmSheet(w, sw, sh, hz)
    }

    private fun showSwitchConfirmSheet(w: Windows, sw: Int, sh: Int, hz: Int) {
        val dialog = Dialog(this)
        dialog.requestWindowFeature(Window.FEATURE_NO_TITLE)
        val sheet = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            background = roundedDrawable(0xFF1E1E22.toInt(), 28f)
            setPadding(dp(22), dp(22), dp(22), dp(20))
        }
        sheet.addView(TextView(this).apply {
            text = "Switch to Windows 10?"
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 20f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
        })
        sheet.addView(TextView(this).apply {
            text = "One UI will close while Windows 10 Mobile runs natively (${sw}×${sh} @ ${hz} Hz).\n\nOpen the OneWIN app inside Windows (for logs, temperature & return) or hold Volume Up + Volume Down for 3 seconds to return to One UI."
            setTextColor(MUTED)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 14f)
            setPadding(0, dp(10), 0, dp(18))
        })
        sheet.addView(Button(this).apply {
            isAllCaps = false
            text = "Switch now"
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 16f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            background = roundedDrawable(0xFF2F6FE0.toInt(), 26f)
            setOnClickListener {
                dialog.dismiss()
                session.stop()
                val res = OneOsTakeoverSwitcher.switchToWindows(this@OneOsSystemDetailActivity, w, sw, sh, hz)
                if (res.started) {
                    startActivity(Intent(this@OneOsSystemDetailActivity, OneOsBootProgressActivity::class.java))
                } else {
                    Toast.makeText(this@OneOsSystemDetailActivity, res.message, Toast.LENGTH_LONG).show()
                }
            }
        }, LinearLayout.LayoutParams(MATCH_PARENT, dp(52)))
        sheet.addView(Button(this).apply {
            isAllCaps = false
            text = getString(android.R.string.cancel)
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f)
            background = roundedDrawable(0xFF333336.toInt(), 24f)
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
                dimAmount = 0.6f
            }
        }
        dialog.show()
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
                        val next = rates[(rates.indexOf(w.refreshRate) + 1) % rates.size]
                        w.refreshRate = next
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
                "• Inside Windows 10 Mobile, open the OneWIN app on Start to view live CPU/battery temperature, kernel logs, OneWIN Store, and Return to One UI (with confirmation).\n\n" +
                    "• Hardware shortcut: hold Volume Up + Volume Down for 3 seconds anywhere to return to One UI.\n\n" +
                    "• Failsafe: if anything freezes, holding Power + Volume Down restarts cleanly into One UI."
            )
            .setPositiveButton("OK", null)
            .show()
    }

    private fun showOverflowMenu(anchor: View) {
        val menu = PopupMenu(this, anchor)
        menu.menu.add(0, 1, 0, "Install .appx / .xap")
        menu.menu.add(0, 2, 1, "Files & Transfer")
        menu.menu.add(0, 3, 2, "Full Settings")
        menu.setOnMenuItemClickListener { item ->
            when (item.itemId) {
                1 -> startActivity(Intent(this, InstallActivity::class.java))
                2 -> startActivity(Intent(this, FilesActivity::class.java))
                3 -> startActivity(Intent(this, SettingsActivity::class.java))
            }
            true
        }
        menu.show()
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
