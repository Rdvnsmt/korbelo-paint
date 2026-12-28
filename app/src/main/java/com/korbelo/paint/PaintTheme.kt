package com.korbelo.paint

import android.annotation.SuppressLint
import android.content.res.ColorStateList
import android.graphics.Color
import android.graphics.drawable.Drawable
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.LayerDrawable
import android.graphics.drawable.StateListDrawable
import android.view.MotionEvent
import android.view.View
import android.widget.TextView
import androidx.appcompat.app.AlertDialog

enum class DockEdge {
    TOP, BOTTOM, LEFT, RIGHT
}

data class ThemeTokens(
    val id: String,
    val bg: Int,
    val panel: Int,
    val surface: Int,
    val surfaceHover: Int,
    val border: Int,
    val text: Int,
    val textMuted: Int,
    val accent: Int,
    val accentSoft: Int,
    val accentText: Int,
    val danger: Int,
    val isLight: Boolean
)

/**
 * Mirrors Korbelo's StudioTheme 1:1 — flat matte surfaces, 1px hairline dividers,
 * restrained accent only on active controls.
 */
object PaintTheme {

    private fun withAlpha(color: Int, alpha: Int): Int =
        (color and 0x00FFFFFF) or (alpha.coerceIn(0, 255) shl 24)

    fun accentSwatchColor(accentId: String): Int = when (accentId) {
        PaintPreferences.ACCENT_TEAL -> 0xFF14B8A6.toInt()
        PaintPreferences.ACCENT_INDIGO -> 0xFF6366F1.toInt()
        PaintPreferences.ACCENT_AMBER -> 0xFFD97706.toInt()
        PaintPreferences.ACCENT_BLUE -> 0xFF4A7EC7.toInt()
        PaintPreferences.ACCENT_ROSE -> 0xFFE11D48.toInt()
        else -> 0xFF14B8A6.toInt()
    }

    fun resolve(themeId: String, accentId: String): ThemeTokens {
        val base = when (themeId) {
            PaintPreferences.THEME_BLENDER_CLASSIC -> ThemeTokens(
                id = themeId,
                bg = 0xFF282828.toInt(),
                panel = 0xFF303030.toInt(),
                surface = 0xFF383838.toInt(),
                surfaceHover = 0xFF424242.toInt(),
                border = 0xFF404040.toInt(),
                text = 0xFFE5E5E5.toInt(),
                textMuted = 0xFF9E9E9E.toInt(),
                accent = 0xFF4A7EC7.toInt(),
                accentSoft = 0x384A7EC7,
                accentText = 0xFF90B8F0.toInt(),
                danger = 0xFFD95B5B.toInt(),
                isLight = false
            )
            PaintPreferences.THEME_STUDIO_LIGHT -> ThemeTokens(
                id = themeId,
                bg = 0xFFE6E8EC.toInt(),
                panel = 0xFFF4F5F7.toInt(),
                surface = 0xFFEBEDF0.toInt(),
                surfaceHover = 0xFFE1E4E9.toInt(),
                border = 0xFFD4D8E0.toInt(),
                text = 0xFF1B1E24.toInt(),
                textMuted = 0xFF5E6573.toInt(),
                accent = 0xFF4F46E5.toInt(),
                accentSoft = 0x2C4F46E5,
                accentText = 0xFF3730A3.toInt(),
                danger = 0xFFDC2626.toInt(),
                isLight = true
            )
            PaintPreferences.THEME_MIDNIGHT -> ThemeTokens(
                id = themeId,
                bg = 0xFF0E1014.toInt(),
                panel = 0xFF151820.toInt(),
                surface = 0xFF1C202B.toInt(),
                surfaceHover = 0xFF242937.toInt(),
                border = 0xFF232836.toInt(),
                text = 0xFFE4E7F0.toInt(),
                textMuted = 0xFF858DA1.toInt(),
                accent = 0xFF6366F1.toInt(),
                accentSoft = 0x386366F1,
                accentText = 0xFFA5B4FC.toInt(),
                danger = 0xFFEF5350.toInt(),
                isLight = false
            )
            else -> ThemeTokens(
                id = PaintPreferences.THEME_KORBELO_DARK,
                bg = 0xFF16181D.toInt(),
                panel = 0xFF1D2027.toInt(),
                surface = 0xFF242832.toInt(),
                surfaceHover = 0xFF2B303C.toInt(),
                border = 0xFF2C313C.toInt(),
                text = 0xFFE6E8EE.toInt(),
                textMuted = 0xFF8C92A4.toInt(),
                accent = 0xFF14B8A6.toInt(),
                accentSoft = 0x3814B8A6,
                accentText = 0xFF5EEAD4.toInt(),
                danger = 0xFFD95B5B.toInt(),
                isLight = false
            )
        }

        if (accentId == PaintPreferences.ACCENT_AUTO) return base

        val isLight = base.isLight
        val (accent, accentText) = when (accentId) {
            PaintPreferences.ACCENT_TEAL ->
                if (isLight) 0xFF0D9488.toInt() to 0xFF0F766E.toInt()
                else 0xFF14B8A6.toInt() to 0xFF5EEAD4.toInt()
            PaintPreferences.ACCENT_INDIGO ->
                if (isLight) 0xFF4F46E5.toInt() to 0xFF3730A3.toInt()
                else 0xFF6366F1.toInt() to 0xFFA5B4FC.toInt()
            PaintPreferences.ACCENT_AMBER ->
                if (isLight) 0xFFD97706.toInt() to 0xFFB45309.toInt()
                else 0xFFF59E0B.toInt() to 0xFFFCD34D.toInt()
            PaintPreferences.ACCENT_BLUE ->
                if (isLight) 0xFF2563EB.toInt() to 0xFF1D4ED8.toInt()
                else 0xFF4A7EC7.toInt() to 0xFF90B8F0.toInt()
            PaintPreferences.ACCENT_ROSE ->
                if (isLight) 0xFFE11D48.toInt() to 0xFFBE123C.toInt()
                else 0xFFF43F5E.toInt() to 0xFFFDA4AF.toInt()
            else -> return base
        }

        val softAlpha = if (isLight) 0x2C else 0x38
        return base.copy(
            accent = accent,
            accentSoft = withAlpha(accent, softAlpha),
            accentText = accentText
        )
    }

    fun createGhostButtonDrawable(tokens: ThemeTokens, density: Float): Drawable {
        val radius = 6f * density
        val strokePx = (1.5f * density).toInt().coerceAtLeast(2)

        val selected = GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            cornerRadius = radius
            setColor(tokens.accentSoft)
            setStroke(strokePx, tokens.accent)
        }
        val pressed = GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            cornerRadius = radius
            setColor(tokens.surfaceHover)
        }
        val hovered = GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            cornerRadius = radius
            setColor(tokens.surfaceHover)
        }
        val passive = GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            cornerRadius = radius
            setColor(Color.TRANSPARENT)
        }

        return StateListDrawable().apply {
            addState(intArrayOf(android.R.attr.state_selected), selected)
            addState(intArrayOf(android.R.attr.state_activated), selected)
            addState(intArrayOf(android.R.attr.state_checked), selected)
            addState(intArrayOf(android.R.attr.state_pressed), pressed)
            addState(intArrayOf(android.R.attr.state_hovered), hovered)
            addState(intArrayOf(), passive)
        }
    }

    fun createRowDrawable(tokens: ThemeTokens, density: Float, selected: Boolean): Drawable {
        val radius = 6f * density
        val strokePx = (1f * density).toInt().coerceAtLeast(1)
        if (selected) {
            return GradientDrawable().apply {
                shape = GradientDrawable.RECTANGLE
                cornerRadius = radius
                setColor(tokens.accentSoft)
                setStroke(strokePx, withAlpha(tokens.accent, 0x99))
            }
        }
        val pressed = GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            cornerRadius = radius
            setColor(tokens.surfaceHover)
        }
        val passive = GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            cornerRadius = radius
            setColor(Color.TRANSPARENT)
        }
        return StateListDrawable().apply {
            addState(intArrayOf(android.R.attr.state_pressed), pressed)
            addState(intArrayOf(), passive)
        }
    }

    fun createFloatingPanelDrawable(tokens: ThemeTokens, density: Float): Drawable =
        GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            cornerRadius = 6f * density
            setColor(tokens.panel)
            setStroke((1f * density).toInt().coerceAtLeast(1), tokens.border)
        }

    fun createDockedBgDrawable(tokens: ThemeTokens, density: Float, borderEdge: DockEdge): Drawable {
        val strokePx = (1f * density).toInt().coerceAtLeast(1)
        val borderLayer = GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            setColor(tokens.border)
        }
        val fillLayer = GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            setColor(tokens.panel)
        }
        return LayerDrawable(arrayOf(borderLayer, fillLayer)).apply {
            when (borderEdge) {
                DockEdge.BOTTOM -> setLayerInset(1, 0, 0, 0, strokePx)
                DockEdge.TOP -> setLayerInset(1, 0, strokePx, 0, 0)
                DockEdge.RIGHT -> setLayerInset(1, 0, 0, strokePx, 0)
                DockEdge.LEFT -> setLayerInset(1, strokePx, 0, 0, 0)
            }
        }
    }

    fun createButtonTextColors(tokens: ThemeTokens): ColorStateList = ColorStateList(
        arrayOf(
            intArrayOf(android.R.attr.state_selected),
            intArrayOf(android.R.attr.state_activated),
            intArrayOf(android.R.attr.state_checked),
            intArrayOf(android.R.attr.state_pressed),
            intArrayOf()
        ),
        intArrayOf(tokens.accentText, tokens.accentText, tokens.accentText, tokens.text, tokens.textMuted)
    )

    fun createIconTintColors(tokens: ThemeTokens): ColorStateList = ColorStateList(
        arrayOf(
            intArrayOf(android.R.attr.state_selected),
            intArrayOf(android.R.attr.state_activated),
            intArrayOf(android.R.attr.state_checked),
            intArrayOf(android.R.attr.state_pressed),
            intArrayOf()
        ),
        intArrayOf(tokens.accent, tokens.accent, tokens.accent, tokens.text, tokens.textMuted)
    )

    fun flatRect(fill: Int, border: Int = Color.TRANSPARENT, strokePx: Int = 0, radiusPx: Float = 0f): Drawable =
        GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            cornerRadius = radiusPx
            setColor(fill)
            if (strokePx > 0) setStroke(strokePx, border)
        }

    @SuppressLint("ClickableViewAccessibility")
    fun attachPressScale(view: View) {
        if (view.getTag(R.id.tag_press_scale) == true) return
        view.setTag(R.id.tag_press_scale, true)
        view.setOnTouchListener { v, event ->
            when (event.actionMasked) {
                MotionEvent.ACTION_DOWN ->
                    v.animate().scaleX(0.96f).scaleY(0.96f).setDuration(60L).start()
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL ->
                    v.animate().scaleX(1f).scaleY(1f).setDuration(90L).start()
            }
            false
        }
    }

    fun styleAlertDialog(dialog: AlertDialog, tokens: ThemeTokens, density: Float) {
        dialog.window?.setBackgroundDrawable(createFloatingPanelDrawable(tokens, density))
        dialog.findViewById<TextView>(androidx.appcompat.R.id.alertTitle)?.setTextColor(tokens.text)
        dialog.findViewById<TextView>(android.R.id.title)?.setTextColor(tokens.text)
        dialog.findViewById<TextView>(android.R.id.message)?.setTextColor(tokens.textMuted)
        val ghost = createGhostButtonDrawable(tokens, density)
        dialog.getButton(AlertDialog.BUTTON_POSITIVE)?.apply {
            setTextColor(tokens.accentText)
            background = ghost.constantState?.newDrawable()?.mutate() ?: ghost
            attachPressScale(this)
        }
        dialog.getButton(AlertDialog.BUTTON_NEGATIVE)?.apply {
            setTextColor(tokens.textMuted)
            background = ghost.constantState?.newDrawable()?.mutate() ?: ghost
            attachPressScale(this)
        }
        dialog.getButton(AlertDialog.BUTTON_NEUTRAL)?.apply {
            setTextColor(tokens.textMuted)
            background = ghost.constantState?.newDrawable()?.mutate() ?: ghost
            attachPressScale(this)
        }
    }

    fun createSwitchThumbTint(tokens: ThemeTokens): ColorStateList = ColorStateList(
        arrayOf(
            intArrayOf(android.R.attr.state_checked),
            intArrayOf()
        ),
        intArrayOf(tokens.accent, tokens.textMuted)
    )

    fun createSwitchTrackTint(tokens: ThemeTokens): ColorStateList = ColorStateList(
        arrayOf(
            intArrayOf(android.R.attr.state_checked),
            intArrayOf()
        ),
        intArrayOf(withAlpha(tokens.accent, 0x66), tokens.border)
    )
}
