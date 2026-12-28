package com.korbelo.paint

import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RectF
import android.util.AttributeSet
import android.view.MotionEvent
import android.view.View

/**
 * Flat matte vertical slider for left-edge Brush Size & Opacity controls.
 * Minimum 44dp touch width for comfortable tablet / S Pen use.
 */
class VerticalSliderView @JvmOverloads constructor(
    context: Context,
    attrs: AttributeSet? = null
) : View(context, attrs) {

    var minValue: Float = 0f
    var maxValue: Float = 1f
    var powerCurve: Float = 1f
    var value: Float = 0.5f
        set(v) {
            field = v.coerceIn(minValue, maxValue)
            invalidate()
        }
    var label: String = ""
    var valueFormatter: (Float) -> String = { "${(it * 100).toInt()}%" }
    var onValueChanged: ((Float) -> Unit)? = null

    private var trackColor = 0xFF242832.toInt()
    private var borderColor = 0xFF2C313C.toInt()
    private var fillColor = 0xFF14B8A6.toInt()
    private var textColor = 0xFFE6E8EE.toInt()
    private var textMutedColor = 0xFF8C92A4.toInt()
    private var thumbColor = 0xFFE6E8EE.toInt()

    private val density = resources.displayMetrics.density
    private val rect = RectF()
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val textPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        textAlign = Paint.Align.CENTER
        textSize = 10.5f * density
    }

    fun applyTheme(tokens: ThemeTokens) {
        trackColor = tokens.surface
        borderColor = tokens.border
        fillColor = tokens.accent
        textColor = tokens.text
        textMutedColor = tokens.textMuted
        thumbColor = tokens.text
        invalidate()
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val w = width.toFloat()
        val h = height.toFloat()
        val padTop = 18f * density
        val padBot = 20f * density
        val barW = 10f * density
        val left = (w - barW) * 0.5f
        val right = left + barW
        val top = padTop
        val bot = (h - padBot).coerceAtLeast(top + 20f)
        val barH = bot - top

        // Label at top
        textPaint.color = textMutedColor
        canvas.drawText(label, w * 0.5f, 12f * density, textPaint)

        // Track
        rect.set(left, top, right, bot)
        paint.style = Paint.Style.FILL
        paint.color = trackColor
        canvas.drawRoundRect(rect, barW * 0.5f, barW * 0.5f, paint)

        paint.style = Paint.Style.STROKE
        paint.strokeWidth = 1f * density
        paint.color = borderColor
        canvas.drawRoundRect(rect, barW * 0.5f, barW * 0.5f, paint)

        // Fill (inverse powerCurve so non-linear sliders draw smoothly)
        val normLinear = ((value - minValue) / (maxValue - minValue).coerceAtLeast(1e-5f)).coerceIn(0f, 1f)
        val frac = if (powerCurve != 1f) {
            Math.pow(normLinear.toDouble(), (1.0 / powerCurve)).toFloat().coerceIn(0f, 1f)
        } else normLinear
        val fillTop = bot - barH * frac
        rect.set(left, fillTop, right, bot)
        paint.style = Paint.Style.FILL
        paint.color = fillColor
        canvas.drawRoundRect(rect, barW * 0.5f, barW * 0.5f, paint)

        // Thumb bar (flat matte horizontal pill)
        val thumbW = 24f * density
        val thumbH = 6f * density
        val tl = (w - thumbW) * 0.5f
        val tt = fillTop - thumbH * 0.5f
        rect.set(tl, tt, tl + thumbW, tt + thumbH)
        paint.color = thumbColor
        canvas.drawRoundRect(rect, 3f * density, 3f * density, paint)

        // Readout at bottom
        textPaint.color = textColor
        canvas.drawText(valueFormatter(value), w * 0.5f, h - 5f * density, textPaint)
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_MOVE -> {
                val padTop = 18f * density
                val padBot = 20f * density
                val bot = (height.toFloat() - padBot).coerceAtLeast(padTop + 20f)
                val frac = ((bot - event.y) / (bot - padTop)).coerceIn(0f, 1f)
                val curved = if (powerCurve != 1f) {
                    Math.pow(frac.toDouble(), powerCurve.toDouble()).toFloat().coerceIn(0f, 1f)
                } else frac
                value = minValue + curved * (maxValue - minValue)
                onValueChanged?.invoke(value)
                parent?.requestDisallowInterceptTouchEvent(true)
                return true
            }
        }
        return super.onTouchEvent(event)
    }
}
