package run.w10m.app

import android.app.Activity
import android.content.Intent
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.os.Bundle
import android.text.SpannableString
import android.text.Spanned
import android.text.style.ForegroundColorSpan
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.view.ViewGroup.LayoutParams.MATCH_PARENT
import android.view.ViewGroup.LayoutParams.WRAP_CONTENT
import android.widget.Button
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.PopupMenu
import android.widget.TextView
import kotlin.math.roundToInt

/**
 * Screen 1 (Main Launcher) matching the exact OneiOS / OneOS visual design:
 * - Pure black AMOLED background (#000000)
 * - Top bar: OneOS blue icon + "OneWIN" two-tone wordmark + Settings gear icon
 * - Single centered "OneWIN" tab header (only Windows 10 Mobile)
 * - Tall vertical gradient card (#0B0E24 -> #23308C -> #58369A) with "Experimental" pill,
 *   3-dot menu, centered "Windows 10" / "OneWIN" hero text, and bottom "Open" pill button.
 */
class OneOsDashboardActivity : Activity() {

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(buildContentView())
        applyBars()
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

    private fun buildContentView(): View {
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Color.BLACK)
            setPadding(dp(20), dp(14), dp(20), dp(26))
        }

        // 1. Top Bar: OneOS icon + "OneWIN" + Settings gear
        val bar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, dp(4), 0, dp(16))
        }

        val iconBox = FrameLayout(this).apply {
            background = roundedDrawable(0xFF387AFF.toInt(), 12f)
        }
        iconBox.addView(ImageView(this).apply {
            setImageResource(R.drawable.ic_launcher_foreground)
            scaleType = ImageView.ScaleType.CENTER_CROP
        }, FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))
        bar.addView(iconBox, LinearLayout.LayoutParams(dp(40), dp(40)).apply { marginEnd = dp(12) })

        val wordmark = SpannableString("OneWIN").apply {
            setSpan(ForegroundColorSpan(0xFF2F6FE0.toInt()), 3, 6, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE)
        }
        bar.addView(TextView(this).apply {
            text = wordmark
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 23f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
        }, LinearLayout.LayoutParams(0, WRAP_CONTENT, 1f))

        val gear = ImageView(this).apply {
            setImageResource(R.drawable.ic_settings)
            setColorFilter(Color.WHITE)
            val p = dp(6)
            setPadding(p, p, p, p)
            setOnClickListener { startActivity(Intent(this@OneOsDashboardActivity, SettingsActivity::class.java)) }
        }
        bar.addView(gear, LinearLayout.LayoutParams(dp(36), dp(36)))
        root.addView(bar, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT))

        // 2. Centered tab label ("OneWIN")
        root.addView(TextView(this).apply {
            text = "OneWIN"
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 16.5f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            gravity = Gravity.CENTER
            setPadding(0, dp(4), 0, dp(22))
        }, LinearLayout.LayoutParams(MATCH_PARENT, WRAP_CONTENT))

        // 3. Full-height OneOS Hero System Card
        val cardFrame = FrameLayout(this).apply {
            setOnClickListener { openSystemDetail() }
        }
        cardFrame.addView(OneOsCardGradientView(this), FrameLayout.LayoutParams(MATCH_PARENT, MATCH_PARENT))

        // Top-left "Experimental" pill chip
        val badgePill = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            background = roundedDrawable(0x40000000, 22f)
            setPadding(dp(14), dp(9), dp(16), dp(9))
        }
        badgePill.addView(ImageView(this).apply {
            setImageResource(R.drawable.ic_tiles)
            setColorFilter(Color.WHITE)
        }, LinearLayout.LayoutParams(dp(16), dp(16)).apply { marginEnd = dp(8) })
        badgePill.addView(TextView(this).apply {
            text = "Experimental"
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
        })
        cardFrame.addView(badgePill, FrameLayout.LayoutParams(WRAP_CONTENT, WRAP_CONTENT, Gravity.TOP or Gravity.START).apply {
            topMargin = dp(18)
            marginStart = dp(18)
        })

        // Top-right 3-dot circular menu button
        val moreBtn = TextView(this).apply {
            text = "⋮"
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 22f)
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            background = roundedDrawable(0x38000000, 22f)
            setOnClickListener { showQuickMenu(it) }
        }
        cardFrame.addView(moreBtn, FrameLayout.LayoutParams(dp(44), dp(44), Gravity.TOP or Gravity.END).apply {
            topMargin = dp(18)
            marginEnd = dp(18)
        })

        // Center hero typography ("Windows 10" + "OneWIN")
        val centerCol = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER
        }
        centerCol.addView(TextView(this).apply {
            text = "Windows 10"
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 42f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            gravity = Gravity.CENTER
        })
        centerCol.addView(TextView(this).apply {
            text = "OneWIN"
            setTextColor(0xD8DCE4FF.toInt())
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 18.5f)
            gravity = Gravity.CENTER
            setPadding(0, dp(6), 0, 0)
        })
        cardFrame.addView(centerCol, FrameLayout.LayoutParams(WRAP_CONTENT, WRAP_CONTENT, Gravity.CENTER))

        // Bottom "Open" dark pill button inside card
        val openBtn = Button(this).apply {
            isAllCaps = false
            text = "Open"
            setTextColor(Color.WHITE)
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 17f)
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            background = roundedDrawable(0xCC35353A.toInt(), 28f)
            setOnClickListener { openSystemDetail() }
        }
        cardFrame.addView(openBtn, FrameLayout.LayoutParams(dp(200), dp(54), Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL).apply {
            bottomMargin = dp(24)
        })

        root.addView(cardFrame, LinearLayout.LayoutParams(MATCH_PARENT, 0, 1f).apply {
            leftMargin = dp(12)
            rightMargin = dp(12)
        })

        return root
    }

    private fun openSystemDetail() {
        startActivity(Intent(this, OneOsSystemDetailActivity::class.java))
    }

    private fun showQuickMenu(anchor: View) {
        val menu = PopupMenu(this, anchor)
        menu.menu.add(0, 1, 0, "Install .appx / .xap")
        menu.menu.add(0, 2, 1, "Files & Transfer")
        menu.menu.add(0, 3, 2, "Settings")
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

    private fun roundedDrawable(color: Int, radiusDp: Float): GradientDrawable = GradientDrawable().apply {
        setColor(color)
        cornerRadius = dp(radiusDp.roundToInt()).toFloat()
    }

    private fun dp(v: Int): Int = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP,
        v.toFloat(),
        resources.displayMetrics,
    ).roundToInt()

    /** Deep navy -> royal blue -> purple vertical gradient card matching OneiOS screenshot. */
    private class OneOsCardGradientView(activity: OneOsDashboardActivity) : View(activity) {
        private val density = resources.displayMetrics.density
        private val paint = Paint(Paint.ANTI_ALIAS_FLAG)
        private val stroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            color = 0x38FFFFFF
            strokeWidth = 1f * density
        }
        private val rect = RectF()

        override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
            super.onSizeChanged(w, h, oldw, oldh)
            val fh = h.coerceAtLeast(1).toFloat()
            paint.shader = LinearGradient(
                0f, 0f, 0f, fh,
                intArrayOf(0xFF0A0D24.toInt(), 0xFF1D2C8A.toInt(), 0xFF56349A.toInt()),
                floatArrayOf(0f, 0.58f, 1f),
                Shader.TileMode.CLAMP,
            )
        }

        override fun onDraw(canvas: Canvas) {
            val r = 28f * density
            rect.set(0.5f * density, 0.5f * density, width - 0.5f * density, height - 0.5f * density)
            canvas.drawRoundRect(rect, r, r, paint)
            canvas.drawRoundRect(rect, r, r, stroke)
        }
    }
}
