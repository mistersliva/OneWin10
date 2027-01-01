package run.w10m.app

import android.app.Activity
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.view.ViewGroup.LayoutParams.MATCH_PARENT
import android.view.ViewGroup.LayoutParams.WRAP_CONTENT
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import java.io.File
import kotlin.math.roundToInt

/**
 * Full-screen OneOS switch progress & live log viewer.
 *
 * Shown when switching to Windows 10 Mobile (streaming `/data/local/tmp/onewin10/session.log` +
 * `host.log` + `kernel.log` live until One UI stops) and also accessible in view-only mode
 * ("Last session logs") after returning to One UI.
 */
class OneOsBootProgressActivity : Activity() {
    private val main = Handler(Looper.getMainLooper())
    private lateinit var titleView: TextView
    private lateinit var subtitleView: TextView
    private lateinit var logView: TextView
    private lateinit var logScroll: ScrollView
    private var viewOnly = false

    private val pollTask = object : Runnable {
        override fun run() {
            if (isFinishing || isDestroyed) return
            updateLogs()
            main.postDelayed(this, 350L)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        viewOnly = intent.getBooleanExtra(EXTRA_VIEW_ONLY, false)
        setContentView(buildContentView())
        runCatching {
            @Suppress("DEPRECATION")
            window.statusBarColor = Color.BLACK
            @Suppress("DEPRECATION")
            window.navigationBarColor = Color.BLACK
            window.decorView.post { runCatching { Bars.dress(window, light = false) } }
        }
        updateLogs()
        if (!viewOnly) main.postDelayed(pollTask, 250L)
    }

    override fun onDestroy() {
        main.removeCallbacks(pollTask)
        super.onDestroy()
    }

    private fun buildContentView(): View {
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Color.BLACK)
            setPadding(dp(18), dp(28), dp(18), dp(20))
        }

        titleView = TextView(this).apply {
            text = if (viewOnly) "Last session logs" else "Switching to Windows 10"
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 28f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            gravity = Gravity.CENTER
        }
        root.addView(titleView)

        subtitleView = TextView(this).apply {
            text = if (viewOnly) {
                "/data/local/tmp/onewin10/ (session, host & kernel)"
            } else {
                "Stopping One UI and booting PocketNT + SurfaceFlinger (120 Hz)…"
            }
            setTextColor(0xFFA0A0A4.toInt())
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 13.5f)
            gravity = Gravity.CENTER
            setPadding(0, dp(6), 0, dp(18))
        }
        root.addView(subtitleView)

        val logCard = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            background = GradientDrawable().apply {
                setColor(0xFF111318.toInt())
                cornerRadius = dp(20).toFloat()
            }
            setPadding(dp(14), dp(14), dp(14), dp(14))
        }
        logScroll = ScrollView(this).apply { isFillViewport = true }
        logView = TextView(this).apply {
            text = "Waiting for switcher logs…"
            setTextColor(0xFFD6DEEC.toInt())
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 11.5f)
            typeface = Typeface.MONOSPACE
            setLineSpacing(dp(2).toFloat(), 1f)
        }
        logScroll.addView(logView, MATCH_PARENT, WRAP_CONTENT)
        logCard.addView(logScroll, LinearLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
        root.addView(logCard, LinearLayout.LayoutParams(MATCH_PARENT, 0, 1f))

        if (viewOnly) {
            val btnRow = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                setPadding(0, dp(14), 0, 0)
            }
            btnRow.addView(Button(this).apply {
                isAllCaps = false
                text = "Refresh"
                setTextColor(Color.WHITE)
                background = GradientDrawable().apply {
                    setColor(0xFF2F6FE0.toInt())
                    cornerRadius = dp(24).toFloat()
                }
                setOnClickListener { updateLogs() }
            }, LinearLayout.LayoutParams(0, dp(48), 1f).apply { marginEnd = dp(8) })
            btnRow.addView(Button(this).apply {
                isAllCaps = false
                text = "Close"
                setTextColor(Color.WHITE)
                background = GradientDrawable().apply {
                    setColor(0xFF333336.toInt())
                    cornerRadius = dp(24).toFloat()
                }
                setOnClickListener { finish() }
            }, LinearLayout.LayoutParams(0, dp(48), 1f))
            root.addView(btnRow)
        }

        return root
    }

    private fun updateLogs() {
        val stage = File("/data/local/tmp/onewin10")
        val sb = StringBuilder()
        fun appendFile(label: String, name: String, maxLines: Int) {
            val f = File(stage, name)
            sb.append("=== ").append(label).append(" ===\n")
            if (f.isFile && f.canRead()) {
                val lines = runCatching { f.readLines() }.getOrDefault(emptyList())
                if (lines.isEmpty()) sb.append("(empty)\n")
                else sb.append(lines.takeLast(maxLines).joinToString("\n")).append('\n')
            } else {
                sb.append("(waiting…)\n")
            }
            sb.append('\n')
        }
        appendFile("session.log", "session.log", 25)
        appendFile("host.log", "host.log", 25)
        appendFile("kernel.log", "kernel.log", 30)
        logView.text = sb.toString().trimEnd()
        logScroll.post { logScroll.fullScroll(View.FOCUS_DOWN) }
    }

    private fun dp(v: Int): Int = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP,
        v.toFloat(),
        resources.displayMetrics,
    ).roundToInt()

    companion object {
        const val EXTRA_VIEW_ONLY = "view_only"
    }
}
