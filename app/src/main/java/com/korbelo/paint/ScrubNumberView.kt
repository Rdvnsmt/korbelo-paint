package com.korbelo.paint

import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.util.AttributeSet
import android.util.TypedValue
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import android.widget.FrameLayout
import android.widget.ImageButton
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.TextView
import androidx.core.content.ContextCompat
import kotlin.math.round

class ScrubNumberView @JvmOverloads constructor(
    context: Context,
    attrs: AttributeSet? = null
) : LinearLayout(context, attrs) {

    var onValueChanged: ((value: Float, isFinal: Boolean) -> Unit)? = null

    private val density = resources.displayMetrics.density
    private val controlHeightPx = (42f * density).toInt()
    private val btnSizePx = (40f * density).toInt()
    private val btnIconPadPx = (11f * density).toInt()
    private val dividerWidthPx = (1f * density).toInt().coerceAtLeast(1)

    private var labelText: String = ""
    private var minValue: Float = 0f
    private var maxValue: Float = 1f
    private var stepValue: Float = 0.01f
    private var currentValue: Float = 0f
    private var defaultValue: Float = 0f
    private var scrubSpanValue: Float = 0f
    private var isInteger: Boolean = false
    private var formatPattern: String = "%.2f"
    private var suffixText: String = ""

    private var scrubbing: Boolean = false
    private var movedDuringScrub: Boolean = false
    private var scrubStartX: Float = 0f
    private var scrubStartValue: Float = 0f
    private var lastTapUpMs: Long = 0L
    private var lastTapUpX: Float = 0f

    private val outerBg: GradientDrawable
    private val trackFillView: ScrubTrackView
    private val tvLabel: TextView
    private val tvValue: TextView

    private var borderNormal = ContextCompat.getColor(context, R.color.border_subtle)
    private var borderActive = ContextCompat.getColor(context, R.color.accent_primary)
    private var bgNormal = ContextCompat.getColor(context, R.color.bg_button)
    private var dividerColor = ContextCompat.getColor(context, R.color.divider_color)
    private val div1: View
    private val div2: View
    private val btnMinus: ImageButton
    private val btnPlus: ImageButton

    init {
        orientation = HORIZONTAL
        gravity = Gravity.CENTER_VERTICAL
        minimumHeight = controlHeightPx

        outerBg = GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            cornerRadius = 6f * density
            setColor(bgNormal)
            setStroke((1f * density).toInt().coerceAtLeast(1), borderNormal)
        }
        background = outerBg

        btnMinus = ImageButton(context).apply {
            setImageResource(R.drawable.ic_lucide_minus)
            setBackgroundResource(R.drawable.btn_flat)
            scaleType = ImageView.ScaleType.CENTER_INSIDE
            setPadding(btnIconPadPx, btnIconPadPx, btnIconPadPx, btnIconPadPx)
            contentDescription = "-"
            layoutParams = LayoutParams(btnSizePx, controlHeightPx)
            setOnClickListener {
                val next = snapAndClamp(currentValue - stepValue)
                if (next != currentValue) {
                    currentValue = next
                    updateVisuals()
                    onValueChanged?.invoke(currentValue, true)
                }
            }
        }
        addView(btnMinus)

        div1 = View(context).apply {
            setBackgroundColor(dividerColor)
            layoutParams = LayoutParams(dividerWidthPx, ViewGroup.LayoutParams.MATCH_PARENT)
        }
        addView(div1)

        trackFillView = ScrubTrackView(context).apply {
            layoutParams = LayoutParams(0, controlHeightPx, 1f)
            isClickable = true
            isFocusable = false
        }

        val trackContent = LinearLayout(context).apply {
            orientation = HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding((8f * density).toInt(), 0, (8f * density).toInt(), 0)
            layoutParams = FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT
            )
        }

        tvLabel = TextView(context).apply {
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12f)
            setTextColor(ContextCompat.getColor(context, R.color.text_secondary))
            typeface = Typeface.create("sans-serif", Typeface.NORMAL)
            maxLines = 1
            layoutParams = LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
        }

        tvValue = TextView(context).apply {
            setTextSize(TypedValue.COMPLEX_UNIT_SP, 12.5f)
            setTextColor(ContextCompat.getColor(context, R.color.text_primary))
            typeface = Typeface.MONOSPACE
            fontFeatureSettings = "tnum"
            maxLines = 1
        }

        trackContent.addView(tvLabel)
        trackContent.addView(tvValue)
        trackFillView.addView(trackContent)

        trackFillView.setOnTouchListener { v, event ->
            when (event.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    parent?.requestDisallowInterceptTouchEvent(true)
                    scrubbing = true
                    movedDuringScrub = false
                    scrubStartX = event.x
                    scrubStartValue = currentValue
                    updateBorder(true)
                    true
                }
                MotionEvent.ACTION_MOVE -> {
                    if (!scrubbing) return@setOnTouchListener false
                    val dx = event.x - scrubStartX
                    if (kotlin.math.abs(dx) > 8f * density) {
                        movedDuringScrub = true
                    }
                    if (!movedDuringScrub) return@setOnTouchListener true
                    val widthPx = v.width.toFloat().coerceAtLeast(100f * density)
                    val span = if (scrubSpanValue > 0f) scrubSpanValue else (maxValue - minValue).coerceAtLeast(1e-5f)
                    val raw = scrubStartValue + (dx / widthPx) * span
                    val next = snapAndClamp(raw)
                    if (next != currentValue) {
                        currentValue = next
                        updateVisuals()
                        onValueChanged?.invoke(currentValue, false)
                    }
                    true
                }
                MotionEvent.ACTION_UP -> {
                    if (scrubbing) {
                        scrubbing = false
                        updateBorder(false)
                        if (!movedDuringScrub) {
                            val now = android.os.SystemClock.uptimeMillis()
                            if ((now - lastTapUpMs) <= 320L &&
                                kotlin.math.abs(event.x - lastTapUpX) <= 36f * density
                            ) {
                                lastTapUpMs = 0L
                                currentValue = snapAndClamp(defaultValue)
                                updateVisuals()
                                animate().scaleX(0.97f).scaleY(0.97f).setDuration(60L)
                                    .withEndAction { animate().scaleX(1f).scaleY(1f).setDuration(90L).start() }
                                    .start()
                                onValueChanged?.invoke(currentValue, true)
                            } else {
                                lastTapUpMs = now
                                lastTapUpX = event.x
                            }
                        } else {
                            onValueChanged?.invoke(currentValue, true)
                        }
                    }
                    true
                }
                MotionEvent.ACTION_CANCEL -> {
                    if (scrubbing) {
                        scrubbing = false
                        updateBorder(false)
                    }
                    true
                }
                else -> false
            }
        }

        addView(trackFillView)

        div2 = View(context).apply {
            setBackgroundColor(dividerColor)
            layoutParams = LayoutParams(dividerWidthPx, ViewGroup.LayoutParams.MATCH_PARENT)
        }
        addView(div2)

        btnPlus = ImageButton(context).apply {
            setImageResource(R.drawable.ic_lucide_plus)
            setBackgroundResource(R.drawable.btn_flat)
            scaleType = ImageView.ScaleType.CENTER_INSIDE
            setPadding(btnIconPadPx, btnIconPadPx, btnIconPadPx, btnIconPadPx)
            contentDescription = "+"
            layoutParams = LayoutParams(btnSizePx, controlHeightPx)
            setOnClickListener {
                val next = snapAndClamp(currentValue + stepValue)
                if (next != currentValue) {
                    currentValue = next
                    updateVisuals()
                    onValueChanged?.invoke(currentValue, true)
                }
            }
        }
        addView(btnPlus)

        updateVisuals()
    }

    fun configure(
        label: String,
        min: Float,
        max: Float,
        step: Float,
        current: Float,
        isInteger: Boolean = false,
        format: String = "%.2f",
        suffix: String = "",
        default: Float = current,
        scrubSpan: Float = 0f
    ) {
        this.labelText = label
        this.minValue = min
        this.maxValue = max.coerceAtLeast(min + 1e-5f)
        this.stepValue = step.coerceAtLeast(1e-5f)
        this.isInteger = isInteger
        this.formatPattern = format
        this.suffixText = suffix
        this.defaultValue = snapAndClamp(default)
        this.scrubSpanValue = scrubSpan.coerceAtLeast(0f)
        this.currentValue = snapAndClamp(current)
        updateVisuals()
    }

    fun setValue(value: Float) {
        currentValue = snapAndClamp(value)
        updateVisuals()
    }

    fun getValue(): Float = currentValue

    private fun snapAndClamp(raw: Float): Float {
        val clamped = raw.coerceIn(minValue, maxValue)
        return if (isInteger) {
            round(clamped).coerceIn(minValue, maxValue)
        } else {
            val steps = round((clamped - minValue) / stepValue)
            (minValue + steps * stepValue).coerceIn(minValue, maxValue)
        }
    }

    fun applyTheme(tokens: ThemeTokens) {
        borderNormal = tokens.border
        borderActive = tokens.accent
        bgNormal = tokens.surface
        dividerColor = tokens.border
        outerBg.setColor(bgNormal)
        outerBg.cornerRadius = 6f * density
        outerBg.setStroke((1f * density).toInt().coerceAtLeast(1), if (scrubbing) borderActive else borderNormal)
        div1.setBackgroundColor(dividerColor)
        div2.setBackgroundColor(dividerColor)
        tvLabel.setTextColor(tokens.textMuted)
        tvValue.setTextColor(tokens.text)
        btnMinus.background = PaintTheme.createGhostButtonDrawable(tokens, density)
        btnPlus.background = PaintTheme.createGhostButtonDrawable(tokens, density)
        btnMinus.imageTintList = PaintTheme.createIconTintColors(tokens)
        btnPlus.imageTintList = PaintTheme.createIconTintColors(tokens)
        trackFillView.setFillColor(tokens.accentSoft)
    }

    private fun updateBorder(active: Boolean) {
        val strokePx = if (active) (1.5f * density).toInt().coerceAtLeast(2) else (1f * density).toInt().coerceAtLeast(1)
        outerBg.setStroke(strokePx, if (active) borderActive else borderNormal)
    }

    private fun updateVisuals() {
        tvLabel.text = labelText
        tvValue.text = if (isInteger) {
            "${currentValue.toInt()}$suffixText"
        } else {
            "${String.format(formatPattern, currentValue)}$suffixText"
        }
        val ratio = ((currentValue - minValue) / (maxValue - minValue)).coerceIn(0f, 1f)
        trackFillView.fillRatio = ratio
        trackFillView.invalidate()
    }

    private inner class ScrubTrackView(context: Context) : FrameLayout(context) {
        var fillRatio: Float = 0f

        private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = ContextCompat.getColor(context, R.color.accent_scrub_fill)
            style = Paint.Style.FILL
        }

        fun setFillColor(color: Int) {
            fillPaint.color = color
            invalidate()
        }

        init {
            setWillNotDraw(false)
        }

        override fun onDraw(canvas: Canvas) {
            val fillW = width * fillRatio.coerceIn(0f, 1f)
            if (fillW > 0f) {
                canvas.drawRect(0f, 0f, fillW, height.toFloat(), fillPaint)
            }
            super.onDraw(canvas)
        }
    }
}
