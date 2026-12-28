package com.korbelo.paint

import android.content.Context

object PaintPreferences {
    private const val PREFS_NAME = "korbelo_paint_prefs"
    private const val KEY_THEME = "theme_id"
    private const val KEY_ACCENT = "accent_id"
    private const val KEY_TOUCH_PAINT = "touch_paint_enabled"
    private const val KEY_LANG = "language"
    private const val KEY_ORBIT_SENS = "orbit_sensitivity"
    private const val KEY_INVERT_Y = "invert_orbit_y"
    private const val KEY_DEFAULT_RES = "default_tex_resolution"
    private const val KEY_SAVED_COLORS = "saved_custom_colors"
    private const val KEY_GPU_ENGINE = "gpu_engine_enabled"
    private const val KEY_PERF_HUD = "perf_hud_enabled"

    const val THEME_KORBELO_DARK = "korbelo_dark"
    const val THEME_BLENDER_CLASSIC = "blender_classic"
    const val THEME_STUDIO_LIGHT = "studio_light"
    const val THEME_MIDNIGHT = "midnight"

    const val ACCENT_AUTO = "auto"
    const val ACCENT_TEAL = "teal"
    const val ACCENT_INDIGO = "indigo"
    const val ACCENT_AMBER = "amber"
    const val ACCENT_BLUE = "blue"
    const val ACCENT_ROSE = "rose"

    const val LANG_TR = "tr"
    const val LANG_EN = "en"

    private fun prefs(context: Context) =
        context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

    fun getThemeId(context: Context): String =
        prefs(context).getString(KEY_THEME, THEME_KORBELO_DARK) ?: THEME_KORBELO_DARK

    fun setThemeId(context: Context, id: String) {
        prefs(context).edit().putString(KEY_THEME, id).apply()
    }

    fun getAccentId(context: Context): String =
        prefs(context).getString(KEY_ACCENT, ACCENT_AUTO) ?: ACCENT_AUTO

    fun setAccentId(context: Context, id: String) {
        prefs(context).edit().putString(KEY_ACCENT, id).apply()
    }

    // Default false: S Pen paints, finger controls only UI & camera.
    fun isTouchPaintEnabled(context: Context): Boolean =
        prefs(context).getBoolean(KEY_TOUCH_PAINT, false)

    fun setTouchPaintEnabled(context: Context, enabled: Boolean) {
        prefs(context).edit().putBoolean(KEY_TOUCH_PAINT, enabled).apply()
    }

    fun getLanguage(context: Context): String =
        prefs(context).getString(KEY_LANG, LANG_TR) ?: LANG_TR

    fun setLanguage(context: Context, lang: String) {
        prefs(context).edit().putString(KEY_LANG, lang).apply()
    }

    fun getOrbitSensitivity(context: Context): Float =
        prefs(context).getFloat(KEY_ORBIT_SENS, 1.0f).coerceIn(0.5f, 2.0f)

    fun setOrbitSensitivity(context: Context, sens: Float) {
        prefs(context).edit().putFloat(KEY_ORBIT_SENS, sens.coerceIn(0.5f, 2.0f)).apply()
    }

    fun isInvertOrbitY(context: Context): Boolean =
        prefs(context).getBoolean(KEY_INVERT_Y, false)

    fun setInvertOrbitY(context: Context, invert: Boolean) {
        prefs(context).edit().putBoolean(KEY_INVERT_Y, invert).apply()
    }

    fun getDefaultTexResolution(context: Context): Int =
        if (prefs(context).getInt(KEY_DEFAULT_RES, 1024) >= 2048) 2048 else 1024

    fun setDefaultTexResolution(context: Context, res: Int) {
        prefs(context).edit().putInt(KEY_DEFAULT_RES, if (res >= 2048) 2048 else 1024).apply()
    }

    fun getSavedColors(context: Context): List<Int> {
        val raw = prefs(context).getString(KEY_SAVED_COLORS, "") ?: ""
        if (raw.isBlank()) return emptyList()
        return raw.split(",").mapNotNull { it.toIntOrNull() }
    }

    fun setSavedColors(context: Context, colors: List<Int>) {
        val str = colors.take(12).joinToString(",")
        prefs(context).edit().putString(KEY_SAVED_COLORS, str).apply()
    }

    fun isGpuEngineEnabled(context: Context): Boolean =
        prefs(context).getBoolean(KEY_GPU_ENGINE, true)

    fun setGpuEngineEnabled(context: Context, enabled: Boolean) {
        prefs(context).edit().putBoolean(KEY_GPU_ENGINE, enabled).apply()
    }

    fun isPerfHudEnabled(context: Context): Boolean =
        prefs(context).getBoolean(KEY_PERF_HUD, true)

    fun setPerfHudEnabled(context: Context, enabled: Boolean) {
        prefs(context).edit().putBoolean(KEY_PERF_HUD, enabled).apply()
    }

    fun resetDefaults(context: Context) {
        prefs(context).edit()
            .putString(KEY_THEME, THEME_KORBELO_DARK)
            .putString(KEY_ACCENT, ACCENT_AUTO)
            .putBoolean(KEY_TOUCH_PAINT, false)
            .putString(KEY_LANG, LANG_TR)
            .putFloat(KEY_ORBIT_SENS, 1.0f)
            .putBoolean(KEY_INVERT_Y, false)
            .putInt(KEY_DEFAULT_RES, 1024)
            .apply()
    }
}
