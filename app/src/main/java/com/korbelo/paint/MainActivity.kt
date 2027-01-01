package com.korbelo.paint

import android.content.Context
import android.content.res.ColorStateList
import android.content.res.Configuration
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.provider.OpenableColumns
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.CheckBox
import android.widget.FrameLayout
import android.widget.ImageButton
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.RadioButton
import android.widget.RadioGroup
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import androidx.appcompat.widget.AppCompatButton
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import com.google.android.material.switchmaterial.SwitchMaterial
import org.json.JSONObject
import java.io.File
import java.nio.ByteBuffer
import java.util.Locale
import java.util.concurrent.CountDownLatch
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import kotlin.math.roundToInt

class MainActivity : AppCompatActivity() {

    private lateinit var tokens: ThemeTokens
    private val density by lazy { resources.displayMetrics.density }

    // Views
    private lateinit var rootContainer: FrameLayout
    private lateinit var viewport: PaintGLSurfaceView
    private lateinit var topHeaderBar: LinearLayout
    private lateinit var cameraQuickBar: LinearLayout
    private lateinit var leftToolbarScroll: ScrollView
    private lateinit var rightPanelScroll: ScrollView

    private lateinit var btnViewPbr: Button
    private lateinit var btnViewColor: Button
    private lateinit var btnViewRough: Button
    private lateinit var btnViewMetal: Button
    private lateinit var btnViewNormal: Button
    private lateinit var btnViewEmissive: Button
    private lateinit var btnViewUv: Button
    private lateinit var btnNewProject: Button
    private lateinit var btnImport: Button
    private lateinit var btnUndo: ImageButton
    private lateinit var btnRedo: ImageButton
    private lateinit var btnExport: Button
    private lateinit var btnTexRes: Button

    private lateinit var btnChanColor: Button
    private lateinit var btnChanRough: Button
    private lateinit var btnChanMetal: Button
    private lateinit var btnChanHeight: Button
    private lateinit var btnChanEmissive: Button
    private lateinit var btnTouchPaint: Button
    private lateinit var btnThemeQuick: ImageButton
    private lateinit var btnSettings: Button
    private lateinit var btnToggleTools: Button
    private lateinit var btnTogglePanel: Button
    private lateinit var btnFocusMode: ImageButton
    private lateinit var btnExitFocus: ImageButton
    private lateinit var sliderRowContainer: LinearLayout
    private lateinit var tvPerfHud: TextView
    private val isPhone: Boolean get() = resources.configuration.smallestScreenWidthDp < 600
    private var leftPanelVisible = true
    private var focusModeActive = false
    private var savedLeftPanelVisible = true
    private var savedRightPanelVisible = true
    private var savedCameraBarVisible = true
    private var savedPerfHudVisible = true

    private lateinit var btnCamFront: Button
    private lateinit var btnCamRight: Button
    private lateinit var btnCamTop: Button
    private lateinit var btnCamFocus: Button

    private lateinit var btnToolBrush: Button
    private lateinit var btnToolEraser: Button
    private lateinit var btnToolPick: Button
    private lateinit var btnToolFill: Button
    private lateinit var btnToolSmudge: Button
    private lateinit var btnToolBlur: Button
    private lateinit var sliderSize: VerticalSliderView
    private lateinit var sliderOpacity: VerticalSliderView
    private lateinit var scrubHardness: ScrubNumberView
    private lateinit var btnPressureSize: Button
    private lateinit var btnPressureOpacity: Button
    private lateinit var btnSymX: Button
    private lateinit var btnSymY: Button
    private lateinit var btnSymZ: Button
    private lateinit var btnPartMask: Button
    private lateinit var btnTipRound: Button
    private lateinit var btnTipSquare: Button
    private lateinit var btnTipGrunge: Button
    private lateinit var btnTipScratch: Button
    private lateinit var btnTipSpeckle: Button
    private lateinit var btnTipPores: Button
    private lateinit var scrubSpacing: ScrubNumberView
    private lateinit var scrubJitter: ScrubNumberView

    private lateinit var tabPaint: Button
    private lateinit var tabLayers: Button
    private lateinit var tabLight: Button
    private lateinit var contentPaint: LinearLayout
    private lateinit var contentLayers: LinearLayout
    private lateinit var contentLight: LinearLayout

    private lateinit var colorPreview: View
    private lateinit var swatchRow1: LinearLayout
    private lateinit var swatchRow2: LinearLayout
    private lateinit var btnSaveColor: Button
    private lateinit var lblSavedColors: TextView
    private lateinit var savedSwatchRow1: LinearLayout
    private lateinit var savedSwatchRow2: LinearLayout
    private lateinit var scrubRed: ScrubNumberView
    private lateinit var scrubGreen: ScrubNumberView
    private lateinit var scrubBlue: ScrubNumberView
    private lateinit var scrubRoughness: ScrubNumberView
    private lateinit var scrubMetallic: ScrubNumberView
    private lateinit var scrubHeight: ScrubNumberView
    private lateinit var scrubEmissive: ScrubNumberView
    private lateinit var btnPresetGold: Button
    private lateinit var btnPresetChrome: Button
    private lateinit var btnPresetSteel: Button
    private lateinit var btnPresetCopper: Button
    private lateinit var btnPresetPlastic: Button
    private lateinit var btnPresetRubber: Button
    private lateinit var btnPresetLeather: Button
    private lateinit var btnPresetWood: Button
    private lateinit var btnMaskOff: Button
    private lateinit var btnMaskCavity: Button
    private lateinit var btnMaskEdge: Button
    private lateinit var scrubMaskStrength: ScrubNumberView
    private lateinit var btnBakeAo: Button

    private lateinit var btnAddLayer: Button
    private lateinit var scrubLayerOpacity: ScrubNumberView
    private lateinit var btnLayerBlend: Button
    private lateinit var btnLayerUp: Button
    private lateinit var btnLayerDown: Button
    private lateinit var btnLayerDup: Button
    private lateinit var btnLayerMerge: Button
    private lateinit var layerListContainer: LinearLayout

    private lateinit var scrubEnvRot: ScrubNumberView
    private lateinit var scrubExposure: ScrubNumberView
    private lateinit var btnEnvStudio: Button
    private lateinit var btnEnvDaylight: Button
    private lateinit var btnEnvSunset: Button
    private lateinit var btnEnvDarkRim: Button
    private lateinit var btnResetCamera: Button

    // State
    private var activeTool = PaintEngineBridge.TOOL_BRUSH
    private var toolBeforeEraser = PaintEngineBridge.TOOL_BRUSH
    private var paintColor = true
    private var paintRough = true
    private var paintMetal = true
    private var paintHeight = false
    private var paintEmissive = false
    private var touchPaintEnabled = false
    private var symX = false
    private var symY = false
    private var symZ = false
    private var brushTip = 0
    private var brushSpacing = 0.15f
    private var brushJitter = 0.0f
    private var brushHeight = 0.90f
    private var emissiveStrength = 1.0f
    private var smartMaskMode = 0
    private var smartMaskStrength = 0.7f
    private var envPreset = 0
    private var partMaskActive = false
    private var perfHudEnabled = true
    private var viewMode = PaintEngineBridge.VIEW_PBR
    private var rightTab = 0
    private var rightPanelVisible = true

    private var brushR = 0.08f
    private var brushG = 0.72f
    private var brushB = 0.65f
    private var brushRough = 0.35f
    private var brushMetal = 0.0f
    private var brushOpacity = 0.9f
    private var blendStrength = 0.75f
    private var brushHardness = 0.65f
    private var pressureSize = true
    private var pressureOpacity = true
    private var envRotation = 0f
    private var exposure = 1.0f

    private var pendingExportKind = -1 // -1=GLB, 0..5=PNG
    private var pendingExportBytes: ByteArray? = null

    private val autosaveDir by lazy { File(filesDir, "autosave").apply { mkdirs() } }
    private val autosaveIo = Executors.newSingleThreadExecutor()
    private val mainHandler = Handler(Looper.getMainLooper())
    @Volatile private var autosaveDirty = false
    private val autosaveRunnable = Runnable { triggerAutosaveAsync() }

    private val openModelLauncher = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) handleModelPicked(uri)
    }

    private val saveFileLauncher = registerForActivityResult(ActivityResultContracts.CreateDocument("*/*")) { uri ->
        if (uri != null) performExportToUri(uri)
    }

    override fun attachBaseContext(newBase: Context) {
        val lang = PaintPreferences.getLanguage(newBase)
        val locale = Locale(lang)
        Locale.setDefault(locale)
        val config = Configuration(newBase.resources.configuration)
        config.setLocale(locale)
        super.attachBaseContext(newBase.createConfigurationContext(config))
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_main)
        enableImmersive()

        tokens = PaintTheme.resolve(
            PaintPreferences.getThemeId(this),
            PaintPreferences.getAccentId(this)
        )
        touchPaintEnabled = PaintPreferences.isTouchPaintEnabled(this)
        perfHudEnabled = PaintPreferences.isPerfHudEnabled(this)

        bindViews()
        setupSwatches()
        setupControls()
        syncEngineDefaults()
        applyTheme()
        if (isPhone) {
            applyPhoneResponsiveLayout()
        }
        refreshLayersUi()
    }

    override fun onResume() {
        super.onResume()
        viewport.onResume()
        enableImmersive()
    }

    override fun onPause() {
        flushAutosaveSync()
        viewport.onPause()
        super.onPause()
    }

    override fun onStop() {
        flushAutosaveSync()
        super.onStop()
    }

    override fun onDestroy() {
        mainHandler.removeCallbacks(autosaveRunnable)
        viewport.queueEvent { PaintEngineBridge.nativeDestroy() }
        autosaveIo.shutdown()
        super.onDestroy()
    }

    private fun scheduleAutosave() {
        autosaveDirty = true
        mainHandler.removeCallbacks(autosaveRunnable)
        mainHandler.postDelayed(autosaveRunnable, 2000L)
    }

    private fun triggerAutosaveAsync() {
        if (!autosaveDirty) return
        autosaveDirty = false
        viewport.queueEvent {
            if (PaintEngineBridge.nativeCaptureAutosaveOnGl()) {
                autosaveIo.execute {
                    PaintEngineBridge.nativeWriteAutosaveToDisk(autosaveDir.absolutePath)
                }
            }
        }
    }

    private fun flushAutosaveSync() {
        mainHandler.removeCallbacks(autosaveRunnable)
        if (!autosaveDirty) return
        autosaveDirty = false
        val latch = CountDownLatch(1)
        var captured = false
        viewport.queueEvent {
            try {
                captured = PaintEngineBridge.nativeCaptureAutosaveOnGl()
            } finally {
                latch.countDown()
            }
        }
        try {
            latch.await(1500, TimeUnit.MILLISECONDS)
        } catch (_: InterruptedException) {}
        if (captured) {
            PaintEngineBridge.nativeWriteAutosaveToDisk(autosaveDir.absolutePath)
        }
    }

    private fun restoreAutosaveOnGlThread() {
        val jsonFile = File(autosaveDir, "project.json")
        val modelFile = File(autosaveDir, "model.glb")
        if (!jsonFile.exists() || !modelFile.exists()) return
        try {
            val json = JSONObject(jsonFile.readText())
            val texRes = json.optInt("texRes", 1024)
            val activeLayerId = json.optInt("activeLayerId", 1)
            val pColor = json.optBoolean("paintColor", true)
            val pRough = json.optBoolean("paintRough", true)
            val pMetal = json.optBoolean("paintMetal", true)
            val savedTool = json.optInt("activeTool", PaintEngineBridge.TOOL_BRUSH)

            val glbBytes = modelFile.readBytes()
            if (!PaintEngineBridge.nativeRestoreAutosaveModelOnGl(glbBytes, texRes)) return

            val opts = BitmapFactory.Options().apply {
                inPremultiplied = false
                inPreferredConfig = Bitmap.Config.ARGB_8888
            }

            fun decodeRgba(fileName: String): ByteArray? {
                val f = File(autosaveDir, fileName)
                if (!f.exists()) return null
                val bmp = BitmapFactory.decodeFile(f.absolutePath, opts) ?: return null
                val buf = ByteBuffer.allocate(bmp.width * bmp.height * 4)
                bmp.copyPixelsToBuffer(buf)
                bmp.recycle()
                return buf.array()
            }

            val layersArr = json.optJSONArray("layers") ?: return
            for (i in 0 until layersArr.length()) {
                val lo = layersArr.getJSONObject(i)
                val lid = lo.optInt("id", i + 1)
                val lname = lo.optString("name", "Layer ${i + 1}")
                val lvis = lo.optBoolean("visible", true)
                val lop = lo.optDouble("opacity", 1.0).toFloat()
                val cBytes = decodeRgba(lo.optString("colorFile"))
                val rBytes = decodeRgba(lo.optString("roughFile"))
                val mBytes = decodeRgba(lo.optString("metalFile"))
                PaintEngineBridge.nativeRestoreAutosaveLayerOnGl(lid, lname, lvis, lop, cBytes, rBytes, mBytes)
            }

            PaintEngineBridge.nativeFinishRestoreAutosaveOnGl(activeLayerId)
            PaintEngineBridge.nativeSetChannelMask(pColor, pRough, pMetal)
            PaintEngineBridge.nativeSetTool(savedTool)

            runOnUiThread {
                paintColor = pColor
                paintRough = pRough
                paintMetal = pMetal
                activeTool = savedTool
                viewport.activeToolId = savedTool
                updateTexResButton(texRes)
                refreshButtonStates()
                refreshLayersUi()
                viewport.requestRender()
            }
        } catch (_: Throwable) {
            // Leave starter scene intact if autosave is corrupt
        }
    }

    private fun enableImmersive() {
        WindowCompat.setDecorFitsSystemWindows(window, false)
        WindowInsetsControllerCompat(window, window.decorView).apply {
            hide(WindowInsetsCompat.Type.systemBars())
            systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
    }

    private fun dp(v: Int): Int = (v * density).roundToInt()

    private fun bindViews() {
        rootContainer = findViewById(R.id.rootContainer)
        viewport = findViewById(R.id.viewport)
        topHeaderBar = findViewById(R.id.topHeaderBar)
        cameraQuickBar = findViewById(R.id.cameraQuickBar)
        leftToolbarScroll = findViewById(R.id.leftToolbarScroll)
        rightPanelScroll = findViewById(R.id.rightPanelScroll)

        btnViewPbr = findViewById(R.id.btnViewPbr)
        btnViewColor = findViewById(R.id.btnViewColor)
        btnViewRough = findViewById(R.id.btnViewRough)
        btnViewMetal = findViewById(R.id.btnViewMetal)
        btnViewNormal = findViewById(R.id.btnViewNormal)
        btnViewEmissive = findViewById(R.id.btnViewEmissive)
        btnViewUv = findViewById(R.id.btnViewUv)
        btnNewProject = findViewById(R.id.btnNewProject)
        btnImport = findViewById(R.id.btnImport)
        btnUndo = findViewById(R.id.btnUndo)
        btnRedo = findViewById(R.id.btnRedo)
        btnExport = findViewById(R.id.btnExport)
        btnTexRes = findViewById(R.id.btnTexRes)

        btnChanColor = findViewById(R.id.btnChanColor)
        btnChanRough = findViewById(R.id.btnChanRough)
        btnChanMetal = findViewById(R.id.btnChanMetal)
        btnChanHeight = findViewById(R.id.btnChanHeight)
        btnChanEmissive = findViewById(R.id.btnChanEmissive)
        btnTouchPaint = findViewById(R.id.btnTouchPaint)
        btnThemeQuick = findViewById(R.id.btnThemeQuick)
        btnSettings = findViewById(R.id.btnSettings)
        btnToggleTools = findViewById(R.id.btnToggleTools)
        btnTogglePanel = findViewById(R.id.btnTogglePanel)
        btnFocusMode = findViewById(R.id.btnFocusMode)
        btnExitFocus = findViewById(R.id.btnExitFocus)
        sliderRowContainer = findViewById(R.id.sliderRowContainer)
        tvPerfHud = findViewById(R.id.tvPerfHud)

        btnCamFront = findViewById(R.id.btnCamFront)
        btnCamRight = findViewById(R.id.btnCamRight)
        btnCamTop = findViewById(R.id.btnCamTop)
        btnCamFocus = findViewById(R.id.btnCamFocus)

        btnToolBrush = findViewById(R.id.btnToolBrush)
        btnToolEraser = findViewById(R.id.btnToolEraser)
        btnToolPick = findViewById(R.id.btnToolPick)
        btnToolFill = findViewById(R.id.btnToolFill)
        btnToolSmudge = findViewById(R.id.btnToolSmudge)
        btnToolBlur = findViewById(R.id.btnToolBlur)
        sliderSize = findViewById(R.id.sliderSize)
        sliderOpacity = findViewById(R.id.sliderOpacity)
        scrubHardness = findViewById(R.id.scrubHardness)
        btnPressureSize = findViewById(R.id.btnPressureSize)
        btnPressureOpacity = findViewById(R.id.btnPressureOpacity)
        btnSymX = findViewById(R.id.btnSymX)
        btnSymY = findViewById(R.id.btnSymY)
        btnSymZ = findViewById(R.id.btnSymZ)
        btnPartMask = findViewById(R.id.btnPartMask)
        btnTipRound = findViewById(R.id.btnTipRound)
        btnTipSquare = findViewById(R.id.btnTipSquare)
        btnTipGrunge = findViewById(R.id.btnTipGrunge)
        btnTipScratch = findViewById(R.id.btnTipScratch)
        btnTipSpeckle = findViewById(R.id.btnTipSpeckle)
        btnTipPores = findViewById(R.id.btnTipPores)
        scrubSpacing = findViewById(R.id.scrubSpacing)
        scrubJitter = findViewById(R.id.scrubJitter)

        tabPaint = findViewById(R.id.tabPaint)
        tabLayers = findViewById(R.id.tabLayers)
        tabLight = findViewById(R.id.tabLight)
        contentPaint = findViewById(R.id.contentPaint)
        contentLayers = findViewById(R.id.contentLayers)
        contentLight = findViewById(R.id.contentLight)

        colorPreview = findViewById(R.id.colorPreview)
        swatchRow1 = findViewById(R.id.swatchRow1)
        swatchRow2 = findViewById(R.id.swatchRow2)
        btnSaveColor = findViewById(R.id.btnSaveColor)
        lblSavedColors = findViewById(R.id.lblSavedColors)
        savedSwatchRow1 = findViewById(R.id.savedSwatchRow1)
        savedSwatchRow2 = findViewById(R.id.savedSwatchRow2)
        scrubRed = findViewById(R.id.scrubRed)
        scrubGreen = findViewById(R.id.scrubGreen)
        scrubBlue = findViewById(R.id.scrubBlue)
        scrubRoughness = findViewById(R.id.scrubRoughness)
        scrubMetallic = findViewById(R.id.scrubMetallic)
        scrubHeight = findViewById(R.id.scrubHeight)
        scrubEmissive = findViewById(R.id.scrubEmissive)
        btnPresetGold = findViewById(R.id.btnPresetGold)
        btnPresetChrome = findViewById(R.id.btnPresetChrome)
        btnPresetSteel = findViewById(R.id.btnPresetSteel)
        btnPresetCopper = findViewById(R.id.btnPresetCopper)
        btnPresetPlastic = findViewById(R.id.btnPresetPlastic)
        btnPresetRubber = findViewById(R.id.btnPresetRubber)
        btnPresetLeather = findViewById(R.id.btnPresetLeather)
        btnPresetWood = findViewById(R.id.btnPresetWood)
        btnMaskOff = findViewById(R.id.btnMaskOff)
        btnMaskCavity = findViewById(R.id.btnMaskCavity)
        btnMaskEdge = findViewById(R.id.btnMaskEdge)
        scrubMaskStrength = findViewById(R.id.scrubMaskStrength)
        btnBakeAo = findViewById(R.id.btnBakeAo)

        btnAddLayer = findViewById(R.id.btnAddLayer)
        scrubLayerOpacity = findViewById(R.id.scrubLayerOpacity)
        btnLayerBlend = findViewById(R.id.btnLayerBlend)
        btnLayerUp = findViewById(R.id.btnLayerUp)
        btnLayerDown = findViewById(R.id.btnLayerDown)
        btnLayerDup = findViewById(R.id.btnLayerDup)
        btnLayerMerge = findViewById(R.id.btnLayerMerge)
        layerListContainer = findViewById(R.id.layerListContainer)

        scrubEnvRot = findViewById(R.id.scrubEnvRot)
        scrubExposure = findViewById(R.id.scrubExposure)
        btnEnvStudio = findViewById(R.id.btnEnvStudio)
        btnEnvDaylight = findViewById(R.id.btnEnvDaylight)
        btnEnvSunset = findViewById(R.id.btnEnvSunset)
        btnEnvDarkRim = findViewById(R.id.btnEnvDarkRim)
        btnResetCamera = findViewById(R.id.btnResetCamera)
    }

    private fun setupSwatches() {
        val row1 = intArrayOf(
            0xFFE6E8EE.toInt(), 0xFFB0B7C3.toInt(), 0xFF6B7280.toInt(), 0xFF2B303C.toInt(),
            0xFF14B8A6.toInt(), 0xFF0EA5E9.toInt()
        )
        val row2 = intArrayOf(
            0xFF3B82F6.toInt(), 0xFF6366F1.toInt(), 0xFF8B5CF6.toInt(), 0xFFEF4444.toInt(),
            0xFFF59E0B.toInt(), 0xFF22C55E.toInt()
        )
        populateSwatchRow(swatchRow1, row1)
        populateSwatchRow(swatchRow2, row2)
        refreshSavedSwatches()
    }

    private fun refreshSavedSwatches() {
        val saved = PaintPreferences.getSavedColors(this)
        savedSwatchRow1.removeAllViews()
        savedSwatchRow2.removeAllViews()
        if (saved.isEmpty()) {
            lblSavedColors.visibility = View.GONE
            savedSwatchRow1.visibility = View.GONE
            savedSwatchRow2.visibility = View.GONE
            return
        }
        lblSavedColors.visibility = View.VISIBLE
        val first = saved.take(6)
        val second = saved.drop(6).take(6)
        savedSwatchRow1.visibility = View.VISIBLE
        fillSavedRow(savedSwatchRow1, first, 0)
        if (second.isNotEmpty()) {
            savedSwatchRow2.visibility = View.VISIBLE
            fillSavedRow(savedSwatchRow2, second, 6)
        } else {
            savedSwatchRow2.visibility = View.GONE
        }
    }

    private fun fillSavedRow(row: LinearLayout, colors: List<Int>, baseIndex: Int) {
        val currentAll = PaintPreferences.getSavedColors(this)
        for (slot in 0 until 6) {
            if (slot < colors.size) {
                val c = colors[slot]
                val removeIdx = baseIndex + slot
                val v = View(this).apply {
                    background = PaintTheme.flatRect(c, tokens.border, dp(1), dp(4).toFloat())
                    layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f).apply {
                        if (slot < 5) marginEnd = dp(4)
                    }
                    setOnClickListener {
                        brushR = Color.red(c) / 255f
                        brushG = Color.green(c) / 255f
                        brushB = Color.blue(c) / 255f
                        syncColorControls()
                        syncBrushColorToEngine()
                    }
                    setOnLongClickListener {
                        val next = currentAll.toMutableList()
                        if (removeIdx in next.indices) {
                            next.removeAt(removeIdx)
                            PaintPreferences.setSavedColors(this@MainActivity, next)
                            refreshSavedSwatches()
                            Toast.makeText(this@MainActivity, getString(R.string.msg_color_removed), Toast.LENGTH_SHORT).show()
                        }
                        true
                    }
                }
                PaintTheme.attachPressScale(v)
                row.addView(v)
            } else {
                // Keep empty slot width consistent so swatches stay square/aligned
                row.addView(View(this).apply {
                    layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f).apply {
                        if (slot < 5) marginEnd = dp(4)
                    }
                })
            }
        }
    }

    private fun populateSwatchRow(row: LinearLayout, colors: IntArray) {
        row.removeAllViews()
        colors.forEachIndexed { idx, c ->
            val v = View(this).apply {
                background = PaintTheme.flatRect(c, tokens.border, dp(1), dp(4).toFloat())
                layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f).apply {
                    if (idx < colors.size - 1) marginEnd = dp(4)
                }
                setOnClickListener {
                    brushR = Color.red(c) / 255f
                    brushG = Color.green(c) / 255f
                    brushB = Color.blue(c) / 255f
                    syncColorControls()
                    syncBrushColorToEngine()
                }
            }
            PaintTheme.attachPressScale(v)
            row.addView(v)
        }
    }

    private fun setupControls() {
        viewport.touchPaintEnabled = touchPaintEnabled
        viewport.perfHudEnabled = perfHudEnabled
        tvPerfHud.visibility = if (perfHudEnabled) View.VISIBLE else View.GONE
        viewport.onPerfStatsUpdated = { fps, frameMs ->
            if (perfHudEnabled) {
                tvPerfHud.text = getString(R.string.perf_hud_format, fps, frameMs)
            }
        }
        viewport.onPartMaskPicked = { ok ->
            runOnUiThread {
                partMaskActive = ok
                btnPartMask.text = getString(if (partMaskActive) R.string.btn_part_mask_clear else R.string.btn_part_mask)
                refreshButtonStates()
                Toast.makeText(this, getString(if (ok) R.string.msg_part_mask_on else R.string.msg_part_mask_off), Toast.LENGTH_SHORT).show()
            }
        }
        viewport.onTwoFingerUndo = { runOnUiThread { doUndo() } }
        viewport.onThreeFingerRedo = { runOnUiThread { doRedo() } }
        viewport.onStylusSideButton = {
            runOnUiThread {
                val target = if (activeTool == PaintEngineBridge.TOOL_ERASER) {
                    toolBeforeEraser
                } else {
                    PaintEngineBridge.TOOL_ERASER
                }
                selectTool(target)
                viewport.requestRender()
            }
        }
        viewport.onMaterialSampled = { sm -> runOnUiThread { applySampledMaterial(sm) } }
        viewport.onStrokeFinished = { scheduleAutosave() }
        viewport.onGlSurfaceReady = { restoreAutosaveOnGlThread() }

        // View mode chips
        val viewChips = listOf(
            btnViewPbr to PaintEngineBridge.VIEW_PBR,
            btnViewColor to PaintEngineBridge.VIEW_BASE_COLOR,
            btnViewRough to PaintEngineBridge.VIEW_ROUGHNESS,
            btnViewMetal to PaintEngineBridge.VIEW_METALLIC,
            btnViewNormal to PaintEngineBridge.VIEW_NORMAL,
            btnViewEmissive to PaintEngineBridge.VIEW_EMISSIVE,
            btnViewUv to PaintEngineBridge.VIEW_UV
        )
        for ((btn, mode) in viewChips) {
            btn.setOnClickListener {
                viewMode = mode
                PaintEngineBridge.nativeSetViewMode(mode)
                when (mode) {
                    PaintEngineBridge.VIEW_BASE_COLOR -> paintColor = true
                    PaintEngineBridge.VIEW_ROUGHNESS -> paintRough = true
                    PaintEngineBridge.VIEW_METALLIC -> paintMetal = true
                    PaintEngineBridge.VIEW_NORMAL -> {
                        paintHeight = true
                        PaintEngineBridge.nativeSetBrushHeight(brushHeight)
                    }
                    PaintEngineBridge.VIEW_EMISSIVE -> {
                        paintEmissive = true
                        PaintEngineBridge.nativeSetBrushEmissive(
                            brushR * emissiveStrength,
                            brushG * emissiveStrength,
                            brushB * emissiveStrength
                        )
                    }
                }
                PaintEngineBridge.nativeSetChannelMask5(paintColor, paintRough, paintMetal, paintHeight, paintEmissive)
                refreshButtonStates()
                viewport.requestRender()
            }
        }

        // Top actions
        btnNewProject.setOnClickListener { showNewProjectDialog() }
        btnImport.setOnClickListener { openModelLauncher.launch(arrayOf("*/*")) }
        btnUndo.setOnClickListener { doUndo() }
        btnRedo.setOnClickListener { doRedo() }
        btnExport.setOnClickListener { showExportDialog() }
        btnTexRes.setOnClickListener {
            val curRes = PaintEngineBridge.nativeGetTextureResolution()
            val nextRes = if (curRes >= 2048) 1024 else 2048
            PaintEngineBridge.nativeSetTextureResolution(nextRes)
            PaintPreferences.setDefaultTexResolution(this, nextRes)
            updateTexResButton(nextRes)
            viewport.requestRender()
            scheduleAutosave()
            Toast.makeText(this, "$nextRes × $nextRes", Toast.LENGTH_SHORT).show()
        }

        fun pushChannels() {
            PaintEngineBridge.nativeSetChannelMask5(paintColor, paintRough, paintMetal, paintHeight, paintEmissive)
            refreshButtonStates()
        }
        btnChanColor.setOnClickListener { paintColor = !paintColor; pushChannels() }
        btnChanRough.setOnClickListener { paintRough = !paintRough; pushChannels() }
        btnChanMetal.setOnClickListener { paintMetal = !paintMetal; pushChannels() }
        btnChanHeight.setOnClickListener { paintHeight = !paintHeight; pushChannels() }
        btnChanEmissive.setOnClickListener {
            paintEmissive = !paintEmissive
            PaintEngineBridge.nativeSetBrushEmissive(brushR * emissiveStrength, brushG * emissiveStrength, brushB * emissiveStrength)
            pushChannels()
        }

        // Touch Paint toggle (OFF by default: S Pen paints, finger = camera/UI only)
        btnTouchPaint.setOnClickListener {
            touchPaintEnabled = !touchPaintEnabled
            viewport.touchPaintEnabled = touchPaintEnabled
            PaintPreferences.setTouchPaintEnabled(this, touchPaintEnabled)
            refreshButtonStates()
            Toast.makeText(
                this,
                if (touchPaintEnabled) getString(R.string.msg_touch_paint_on) else getString(R.string.msg_touch_paint_off),
                Toast.LENGTH_SHORT
            ).show()
        }

        btnThemeQuick.setOnClickListener { showThemeQuickDialog() }
        btnSettings.setOnClickListener { showSettingsDialog() }
        btnToggleTools.setOnClickListener {
            setLeftPanelVisible(!leftPanelVisible)
        }
        btnTogglePanel.setOnClickListener {
            setRightPanelVisible(!rightPanelVisible)
        }
        btnFocusMode.setOnClickListener { setFocusMode(true) }
        btnExitFocus.setOnClickListener { setFocusMode(false) }

        // Camera Quick Bar presets
        btnCamFront.setOnClickListener { PaintEngineBridge.nativeSetCameraPreset(0); viewport.requestRender() }
        btnCamRight.setOnClickListener { PaintEngineBridge.nativeSetCameraPreset(1); viewport.requestRender() }
        btnCamTop.setOnClickListener { PaintEngineBridge.nativeSetCameraPreset(2); viewport.requestRender() }
        btnCamFocus.setOnClickListener { PaintEngineBridge.nativeFocus(); viewport.requestRender() }

        // Left Tool Shelf
        btnToolBrush.setOnClickListener { selectTool(PaintEngineBridge.TOOL_BRUSH) }
        btnToolEraser.setOnClickListener { selectTool(PaintEngineBridge.TOOL_ERASER) }
        btnToolPick.setOnClickListener { selectTool(PaintEngineBridge.TOOL_EYEDROPPER) }
        btnToolFill.setOnClickListener {
            PaintEngineBridge.nativeFill()
            viewport.requestRender()
            scheduleAutosave()
        }
        btnToolSmudge.setOnClickListener { selectTool(PaintEngineBridge.TOOL_SMUDGE) }
        btnToolBlur.setOnClickListener { selectTool(PaintEngineBridge.TOOL_BLUR) }

        sliderSize.label = getString(R.string.slider_size)
        sliderSize.minValue = 4f
        sliderSize.maxValue = 520f
        sliderSize.powerCurve = 1.8f
        sliderSize.value = 48f
        sliderSize.valueFormatter = { "${it.roundToInt()}" }
        sliderSize.onValueChanged = { PaintEngineBridge.nativeSetBrushSize(it) }

        sliderOpacity.label = getString(R.string.slider_opacity)
        sliderOpacity.minValue = 0.05f
        sliderOpacity.maxValue = 1f
        sliderOpacity.value = brushOpacity
        sliderOpacity.valueFormatter = { "${(it * 100).roundToInt()}%" }
        sliderOpacity.onValueChanged = { v ->
            if (activeTool == PaintEngineBridge.TOOL_SMUDGE || activeTool == PaintEngineBridge.TOOL_BLUR) {
                blendStrength = v
                PaintEngineBridge.nativeSetBlendStrength(v)
            } else {
                brushOpacity = v
                PaintEngineBridge.nativeSetBrushOpacity(v)
            }
        }

        scrubHardness.configure(getString(R.string.label_hardness), 0f, 1f, 0.05f, brushHardness, false, "%.2f", "", 0.65f, 1f)
        scrubHardness.onValueChanged = { v, _ ->
            brushHardness = v
            PaintEngineBridge.nativeSetBrushHardness(v)
        }

        btnPressureSize.setOnClickListener {
            pressureSize = !pressureSize
            PaintEngineBridge.nativeSetPressureSettings(pressureSize, pressureOpacity)
            refreshButtonStates()
        }
        btnPressureOpacity.setOnClickListener {
            pressureOpacity = !pressureOpacity
            PaintEngineBridge.nativeSetPressureSettings(pressureSize, pressureOpacity)
            refreshButtonStates()
        }

        // Symmetry X/Y/Z
        fun pushSym() {
            PaintEngineBridge.nativeSetSymmetry(symX, symY, symZ)
            refreshButtonStates()
        }
        btnSymX.setOnClickListener { symX = !symX; pushSym() }
        btnSymY.setOnClickListener { symY = !symY; pushSym() }
        btnSymZ.setOnClickListener { symZ = !symZ; pushSym() }

        // Part Mask (tap mesh island to isolate, tap again to clear)
        btnPartMask.setOnClickListener {
            if (partMaskActive) {
                PaintEngineBridge.nativeClearPartMask()
                partMaskActive = false
                viewport.partMaskPickMode = false
                btnPartMask.text = getString(R.string.btn_part_mask)
                refreshButtonStates()
                viewport.requestRender()
                Toast.makeText(this, getString(R.string.msg_part_mask_off), Toast.LENGTH_SHORT).show()
            } else {
                viewport.partMaskPickMode = !viewport.partMaskPickMode
                refreshButtonStates()
                if (viewport.partMaskPickMode) {
                    Toast.makeText(this, getString(R.string.msg_part_mask_pick), Toast.LENGTH_SHORT).show()
                }
            }
        }

        // Brush Alpha Tips
        val tipButtons = listOf(
            btnTipRound to 0, btnTipSquare to 1, btnTipGrunge to 2,
            btnTipScratch to 3, btnTipSpeckle to 4, btnTipPores to 5
        )
        for ((tb, kind) in tipButtons) {
            tb.setOnClickListener {
                brushTip = kind
                PaintEngineBridge.nativeSetBrushTip(kind)
                refreshButtonStates()
            }
        }
        scrubSpacing.configure(getString(R.string.label_spacing), 0.05f, 1.0f, 0.02f, brushSpacing, false, "%.2f", "", 0.15f, 1.0f)
        scrubSpacing.onValueChanged = { v, _ ->
            brushSpacing = v
            PaintEngineBridge.nativeSetBrushSpacing(v)
        }
        scrubJitter.configure(getString(R.string.label_jitter), 0.0f, 1.0f, 0.05f, brushJitter, false, "%.2f", "", 0.0f, 1.0f)
        scrubJitter.onValueChanged = { v, _ ->
            brushJitter = v
            PaintEngineBridge.nativeSetBrushJitter(v)
        }

        // Right Inspector Tabs
        tabPaint.setOnClickListener { rightTab = 0; updateTabVisibility(); refreshButtonStates() }
        tabLayers.setOnClickListener { rightTab = 1; updateTabVisibility(); refreshButtonStates(); refreshLayersUi() }
        tabLight.setOnClickListener { rightTab = 2; updateTabVisibility(); refreshButtonStates() }

        // Color & Material ScrubNumberViews
        scrubRed.configure("R", 0f, 255f, 1f, (brushR * 255).roundToInt().toFloat(), true, "%.0f", "", 20f, 255f)
        scrubRed.onValueChanged = { v, _ -> brushR = v / 255f; updateColorPreview(); syncBrushColorToEngine() }

        scrubGreen.configure("G", 0f, 255f, 1f, (brushG * 255).roundToInt().toFloat(), true, "%.0f", "", 184f, 255f)
        scrubGreen.onValueChanged = { v, _ -> brushG = v / 255f; updateColorPreview(); syncBrushColorToEngine() }

        scrubBlue.configure("B", 0f, 255f, 1f, (brushB * 255).roundToInt().toFloat(), true, "%.0f", "", 166f, 255f)
        scrubBlue.onValueChanged = { v, _ -> brushB = v / 255f; updateColorPreview(); syncBrushColorToEngine() }

        btnSaveColor.setOnClickListener {
            val c = Color.rgb(
                (brushR * 255).roundToInt().coerceIn(0, 255),
                (brushG * 255).roundToInt().coerceIn(0, 255),
                (brushB * 255).roundToInt().coerceIn(0, 255)
            )
            val list = PaintPreferences.getSavedColors(this).toMutableList()
            list.remove(c)
            list.add(0, c)
            PaintPreferences.setSavedColors(this, list.take(12))
            refreshSavedSwatches()
            Toast.makeText(this, getString(R.string.msg_color_saved), Toast.LENGTH_SHORT).show()
        }

        scrubRoughness.configure(getString(R.string.label_roughness), 0.04f, 1f, 0.02f, brushRough, false, "%.2f", "", 0.35f, 0.96f)
        scrubRoughness.onValueChanged = { v, _ ->
            brushRough = v
            if (!paintRough) {
                paintRough = true
                PaintEngineBridge.nativeSetChannelMask5(paintColor, paintRough, paintMetal, paintHeight, paintEmissive)
                refreshButtonStates()
            }
            PaintEngineBridge.nativeSetBrushRoughness(v)
        }

        scrubMetallic.configure(getString(R.string.label_metallic), 0f, 1f, 0.02f, brushMetal, false, "%.2f", "", 0f, 1f)
        scrubMetallic.onValueChanged = { v, _ ->
            brushMetal = v
            if (!paintMetal) {
                paintMetal = true
                PaintEngineBridge.nativeSetChannelMask5(paintColor, paintRough, paintMetal, paintHeight, paintEmissive)
                refreshButtonStates()
            }
            PaintEngineBridge.nativeSetBrushMetallic(v)
        }

        scrubHeight.configure(getString(R.string.label_height), -1.0f, 1.0f, 0.05f, (brushHeight - 0.5f) * 2.0f, false, "%.2f", "", 0.5f, 1.0f)
        scrubHeight.onValueChanged = { v, _ ->
            brushHeight = (v * 0.5f + 0.5f).coerceIn(0f, 1f)
            PaintEngineBridge.nativeSetBrushHeight(brushHeight)
            if (!paintHeight) {
                paintHeight = true
                PaintEngineBridge.nativeSetChannelMask5(paintColor, paintRough, paintMetal, paintHeight, paintEmissive)
                refreshButtonStates()
            }
        }
        scrubEmissive.configure(getString(R.string.label_emissive), 0.0f, 1.0f, 0.05f, emissiveStrength, false, "%.2f", "", 1.0f, 1.0f)
        scrubEmissive.onValueChanged = { v, _ ->
            emissiveStrength = v
            PaintEngineBridge.nativeSetBrushEmissive(brushR * v, brushG * v, brushB * v)
            if (!paintEmissive && v > 0.01f) {
                paintEmissive = true
                PaintEngineBridge.nativeSetChannelMask5(paintColor, paintRough, paintMetal, paintHeight, paintEmissive)
                refreshButtonStates()
            }
        }

        // PBR Material Presets
        fun applyPreset(r: Float, g: Float, b: Float, rough: Float, metal: Float) {
            brushR = r; brushG = g; brushB = b
            brushRough = rough; brushMetal = metal
            paintColor = true; paintRough = true; paintMetal = true
            syncColorControls()
            scrubRoughness.setValue(rough)
            scrubMetallic.setValue(metal)
            PaintEngineBridge.nativeSetBrushColor(r, g, b)
            PaintEngineBridge.nativeSetBrushRoughness(rough)
            PaintEngineBridge.nativeSetBrushMetallic(metal)
            PaintEngineBridge.nativeSetBrushEmissive(r * emissiveStrength, g * emissiveStrength, b * emissiveStrength)
            PaintEngineBridge.nativeSetChannelMask5(paintColor, paintRough, paintMetal, paintHeight, paintEmissive)
            refreshButtonStates()
        }
        btnPresetGold.setOnClickListener { applyPreset(0.95f, 0.76f, 0.30f, 0.22f, 1.0f) }
        btnPresetChrome.setOnClickListener { applyPreset(0.90f, 0.92f, 0.95f, 0.06f, 1.0f) }
        btnPresetSteel.setOnClickListener { applyPreset(0.58f, 0.61f, 0.66f, 0.34f, 0.95f) }
        btnPresetCopper.setOnClickListener { applyPreset(0.88f, 0.48f, 0.32f, 0.28f, 0.95f) }
        btnPresetPlastic.setOnClickListener { applyPreset(0.16f, 0.56f, 0.92f, 0.38f, 0.0f) }
        btnPresetRubber.setOnClickListener { applyPreset(0.12f, 0.13f, 0.15f, 0.88f, 0.0f) }
        btnPresetLeather.setOnClickListener { applyPreset(0.42f, 0.24f, 0.13f, 0.68f, 0.0f) }
        btnPresetWood.setOnClickListener { applyPreset(0.56f, 0.38f, 0.21f, 0.76f, 0.0f) }

        // Smart Masks & AO/Curvature Bake
        val maskBtns = listOf(btnMaskOff to 0, btnMaskCavity to 1, btnMaskEdge to 2)
        for ((mb, mode) in maskBtns) {
            mb.setOnClickListener {
                smartMaskMode = mode
                PaintEngineBridge.nativeSetSmartMask(smartMaskMode, smartMaskStrength)
                refreshButtonStates()
                if (mode != 0) viewport.requestRender()
            }
        }
        scrubMaskStrength.configure(getString(R.string.label_mask_strength), 0.0f, 1.0f, 0.05f, smartMaskStrength, false, "%.2f", "", 0.7f, 1.0f)
        scrubMaskStrength.onValueChanged = { v, _ ->
            smartMaskStrength = v
            PaintEngineBridge.nativeSetSmartMask(smartMaskMode, smartMaskStrength)
        }
        btnBakeAo.setOnClickListener {
            PaintEngineBridge.nativeBakeAoCurvature()
            viewport.requestRender()
            Toast.makeText(this, getString(R.string.msg_ao_baked), Toast.LENGTH_SHORT).show()
        }

        // Layers
        btnAddLayer.setOnClickListener {
            PaintEngineBridge.nativeAddLayer("")
            refreshLayersUi()
            scheduleAutosave()
        }
        btnLayerBlend.setOnClickListener {
            val active = PaintEngineBridge.nativeGetLayers().firstOrNull { it.active } ?: return@setOnClickListener
            val nextMode = (active.blendMode + 1) % 5
            PaintEngineBridge.nativeSetLayerBlendMode(active.id, nextMode)
            viewport.requestRender()
            mainHandler.postDelayed({ refreshLayersUi() }, 60L)
            scheduleAutosave()
        }
        btnLayerUp.setOnClickListener {
            val active = PaintEngineBridge.nativeGetLayers().firstOrNull { it.active } ?: return@setOnClickListener
            PaintEngineBridge.nativeMoveLayer(active.id, 1)
            viewport.requestRender()
            mainHandler.postDelayed({ refreshLayersUi() }, 60L)
            scheduleAutosave()
        }
        btnLayerDown.setOnClickListener {
            val active = PaintEngineBridge.nativeGetLayers().firstOrNull { it.active } ?: return@setOnClickListener
            PaintEngineBridge.nativeMoveLayer(active.id, -1)
            viewport.requestRender()
            mainHandler.postDelayed({ refreshLayersUi() }, 60L)
            scheduleAutosave()
        }
        btnLayerDup.setOnClickListener {
            val active = PaintEngineBridge.nativeGetLayers().firstOrNull { it.active } ?: return@setOnClickListener
            PaintEngineBridge.nativeDuplicateLayer(active.id)
            viewport.requestRender()
            mainHandler.postDelayed({ refreshLayersUi() }, 90L)
            scheduleAutosave()
        }
        btnLayerMerge.setOnClickListener {
            val active = PaintEngineBridge.nativeGetLayers().firstOrNull { it.active } ?: return@setOnClickListener
            PaintEngineBridge.nativeMergeLayerDown(active.id)
            viewport.requestRender()
            mainHandler.postDelayed({ refreshLayersUi() }, 90L)
            scheduleAutosave()
        }
        scrubLayerOpacity.configure(getString(R.string.label_layer_opacity), 0f, 100f, 1f, 100f, true, "%.0f", "%", 100f, 100f)
        scrubLayerOpacity.onValueChanged = { v, isFinal ->
            val active = PaintEngineBridge.nativeGetLayers().firstOrNull { it.active }
            if (active != null) {
                PaintEngineBridge.nativeSetLayerOpacity(active.id, v / 100f)
                viewport.requestRender()
                if (isFinal) scheduleAutosave()
            }
        }

        // Light & Env Presets
        val envBtns = listOf(btnEnvStudio to 0, btnEnvDaylight to 1, btnEnvSunset to 2, btnEnvDarkRim to 3)
        for ((eb, p) in envBtns) {
            eb.setOnClickListener {
                envPreset = p
                PaintEngineBridge.nativeSetEnvPreset(p)
                refreshButtonStates()
                viewport.requestRender()
            }
        }
        scrubEnvRot.configure(getString(R.string.label_env_rotation), 0f, 360f, 5f, envRotation, true, "%.0f", "°", 0f, 360f)
        scrubEnvRot.onValueChanged = { v, _ ->
            envRotation = v
            PaintEngineBridge.nativeSetEnvRotation(v)
            viewport.requestRender()
        }
        scrubExposure.configure(getString(R.string.label_exposure), 0.25f, 2.25f, 0.05f, exposure, false, "%.2f", "", 1f, 2f)
        scrubExposure.onValueChanged = { v, _ ->
            exposure = v
            PaintEngineBridge.nativeSetExposure(v)
            viewport.requestRender()
        }
        btnResetCamera.setOnClickListener {
            PaintEngineBridge.nativeFocus()
            viewport.requestRender()
        }

        // Attach subtle press scale feedback matching Korbelo
        listOf(
            btnViewPbr, btnViewColor, btnViewRough, btnViewMetal, btnViewNormal, btnViewEmissive, btnViewUv,
            btnNewProject, btnImport, btnUndo, btnRedo, btnExport, btnTexRes,
            btnChanColor, btnChanRough, btnChanMetal, btnChanHeight, btnChanEmissive,
            btnTouchPaint, btnThemeQuick, btnSettings, btnTogglePanel,
            btnCamFront, btnCamRight, btnCamTop, btnCamFocus,
            btnToolBrush, btnToolEraser, btnToolPick, btnToolFill, btnToolSmudge, btnToolBlur,
            btnPressureSize, btnPressureOpacity, btnSymX, btnSymY, btnSymZ, btnPartMask,
            btnTipRound, btnTipSquare, btnTipGrunge, btnTipScratch, btnTipSpeckle, btnTipPores,
            btnPresetGold, btnPresetChrome, btnPresetSteel, btnPresetCopper,
            btnPresetPlastic, btnPresetRubber, btnPresetLeather, btnPresetWood,
            btnMaskOff, btnMaskCavity, btnMaskEdge, btnBakeAo,
            btnLayerBlend, btnLayerUp, btnLayerDown, btnLayerDup, btnLayerMerge,
            btnEnvStudio, btnEnvDaylight, btnEnvSunset, btnEnvDarkRim,
            tabPaint, tabLayers, tabLight, btnSaveColor, btnAddLayer, btnResetCamera
        ).forEach { PaintTheme.attachPressScale(it) }
    }

    private fun selectTool(toolId: Int) {
        if (toolId != PaintEngineBridge.TOOL_ERASER) {
            toolBeforeEraser = toolId
        }
        activeTool = toolId
        viewport.activeToolId = toolId
        PaintEngineBridge.nativeSetTool(toolId)
        val isBlend = (toolId == PaintEngineBridge.TOOL_SMUDGE || toolId == PaintEngineBridge.TOOL_BLUR)
        sliderOpacity.label = getString(if (isBlend) R.string.slider_strength else R.string.slider_opacity)
        sliderOpacity.value = if (isBlend) blendStrength else brushOpacity
        refreshButtonStates()
    }

    private fun syncEngineDefaults() {
        viewport.activeToolId = activeTool
        PaintEngineBridge.nativeSetUseGpuEngine(PaintPreferences.isGpuEngineEnabled(this))
        val defRes = PaintPreferences.getDefaultTexResolution(this)
        updateTexResButton(defRes)
        if (defRes >= 2048) {
            PaintEngineBridge.nativeSetTextureResolution(defRes)
        }
        PaintEngineBridge.nativeSetTool(activeTool)
        PaintEngineBridge.nativeSetBrushSize(48f)
        PaintEngineBridge.nativeSetBrushOpacity(brushOpacity)
        PaintEngineBridge.nativeSetBlendStrength(blendStrength)
        PaintEngineBridge.nativeSetBrushHardness(brushHardness)
        PaintEngineBridge.nativeSetBrushColor(brushR, brushG, brushB)
        PaintEngineBridge.nativeSetBrushRoughness(brushRough)
        PaintEngineBridge.nativeSetBrushMetallic(brushMetal)
        PaintEngineBridge.nativeSetBrushHeight(brushHeight)
        PaintEngineBridge.nativeSetBrushEmissive(
            brushR * emissiveStrength,
            brushG * emissiveStrength,
            brushB * emissiveStrength
        )
        PaintEngineBridge.nativeSetChannelMask5(paintColor, paintRough, paintMetal, paintHeight, paintEmissive)
        PaintEngineBridge.nativeSetPressureSettings(pressureSize, pressureOpacity)
        PaintEngineBridge.nativeSetEnvRotation(envRotation)
        PaintEngineBridge.nativeSetExposure(exposure)
        PaintEngineBridge.nativeSetViewMode(viewMode)
        PaintEngineBridge.nativeSetCameraOptions(
            PaintPreferences.getOrbitSensitivity(this),
            PaintPreferences.isInvertOrbitY(this)
        )
    }

    private fun updateTabVisibility() {
        contentPaint.visibility = if (rightTab == 0) View.VISIBLE else View.GONE
        contentLayers.visibility = if (rightTab == 1) View.VISIBLE else View.GONE
        contentLight.visibility = if (rightTab == 2) View.VISIBLE else View.GONE
    }

    private fun applyTheme() {
        rootContainer.setBackgroundColor(tokens.bg)
        topHeaderBar.background = PaintTheme.createDockedBgDrawable(tokens, density, DockEdge.BOTTOM)
        leftToolbarScroll.background = PaintTheme.createDockedBgDrawable(tokens, density, DockEdge.RIGHT)
        rightPanelScroll.background = PaintTheme.createDockedBgDrawable(tokens, density, DockEdge.LEFT)
        cameraQuickBar.background = PaintTheme.createFloatingPanelDrawable(tokens, density)
        tvPerfHud.background = PaintTheme.createFloatingPanelDrawable(tokens, density)
        tvPerfHud.setTextColor(tokens.text)

        val dividers = listOf(
            R.id.topDiv1, R.id.topDiv2, R.id.topDiv3, R.id.topDiv4,
            R.id.camDiv, R.id.leftDiv1, R.id.leftDiv2, R.id.rightDiv1, R.id.rightDiv2
        )
        dividers.forEach { findViewById<View>(it)?.setBackgroundColor(tokens.border) }

        val sectionLabels = listOf(
            R.id.lblTools, R.id.lblBrush, R.id.lblSpen, R.id.lblSymmetry, R.id.lblBrushTip,
            R.id.lblColor, R.id.lblSavedColors, R.id.lblMaterial, R.id.lblPresets, R.id.lblSmartMask,
            R.id.lblLayers, R.id.lblLighting, R.id.lblEnvPreset
        )
        sectionLabels.forEach { findViewById<TextView>(it)?.setTextColor(tokens.textMuted) }

        val textColors = PaintTheme.createButtonTextColors(tokens)
        val iconTints = PaintTheme.createIconTintColors(tokens)

        val allButtons = listOf(
            btnViewPbr, btnViewColor, btnViewRough, btnViewMetal, btnViewNormal, btnViewEmissive, btnViewUv,
            btnNewProject, btnImport, btnExport, btnTexRes,
            btnChanColor, btnChanRough, btnChanMetal, btnChanHeight, btnChanEmissive,
            btnTouchPaint, btnSettings, btnToggleTools, btnTogglePanel,
            btnCamFront, btnCamRight, btnCamTop, btnCamFocus,
            btnToolBrush, btnToolEraser, btnToolPick, btnToolFill, btnToolSmudge, btnToolBlur,
            btnPressureSize, btnPressureOpacity, btnSymX, btnSymY, btnSymZ, btnPartMask,
            btnTipRound, btnTipSquare, btnTipGrunge, btnTipScratch, btnTipSpeckle, btnTipPores,
            btnPresetGold, btnPresetChrome, btnPresetSteel, btnPresetCopper,
            btnPresetPlastic, btnPresetRubber, btnPresetLeather, btnPresetWood,
            btnMaskOff, btnMaskCavity, btnMaskEdge, btnBakeAo,
            btnLayerBlend, btnLayerUp, btnLayerDown, btnLayerDup, btnLayerMerge,
            btnEnvStudio, btnEnvDaylight, btnEnvSunset, btnEnvDarkRim,
            tabPaint, tabLayers, tabLight, btnSaveColor, btnAddLayer, btnResetCamera
        )
        allButtons.forEach { b ->
            b.background = PaintTheme.createGhostButtonDrawable(tokens, density)
            b.setTextColor(textColors)
            b.compoundDrawablesRelative.filterNotNull().forEach { it.setTintList(iconTints) }
        }

        listOf(btnUndo, btnRedo, btnThemeQuick, btnFocusMode).forEach { ib ->
            ib.background = PaintTheme.createGhostButtonDrawable(tokens, density)
            ib.imageTintList = iconTints
        }
        btnExitFocus.background = PaintTheme.createFloatingPanelDrawable(tokens, density)
        btnExitFocus.imageTintList = iconTints

        sliderSize.applyTheme(tokens)
        sliderOpacity.applyTheme(tokens)
        listOf(
            scrubHardness, scrubSpacing, scrubJitter,
            scrubRed, scrubGreen, scrubBlue, scrubRoughness, scrubMetallic,
            scrubHeight, scrubEmissive, scrubMaskStrength,
            scrubLayerOpacity, scrubEnvRot, scrubExposure
        ).forEach { it.applyTheme(tokens) }

        setupSwatches()
        updateColorPreview()
        refreshButtonStates()
        refreshLayersUi()

        PaintEngineBridge.nativeSetBgColor(
            Color.red(tokens.bg) / 255f,
            Color.green(tokens.bg) / 255f,
            Color.blue(tokens.bg) / 255f
        )
        viewport.requestRender()
    }

    private fun setLeftPanelVisible(visible: Boolean) {
        if (isPhone && visible && rightPanelVisible) {
            setRightPanelVisible(false)
        }
        leftPanelVisible = visible
        leftToolbarScroll.visibility = if (visible) View.VISIBLE else View.GONE
        btnToggleTools.isSelected = visible
        val lp = tvPerfHud.layoutParams as FrameLayout.LayoutParams
        lp.marginStart = if (isPhone) {
            if (visible) dp(172) else dp(6)
        } else {
            if (visible) dp(184) else dp(6)
        }
        tvPerfHud.layoutParams = lp
    }

    private fun setRightPanelVisible(visible: Boolean) {
        if (isPhone && visible && leftPanelVisible) {
            setLeftPanelVisible(false)
        }
        rightPanelVisible = visible
        rightPanelScroll.visibility = if (visible) View.VISIBLE else View.GONE
        val lp = cameraQuickBar.layoutParams as FrameLayout.LayoutParams
        lp.marginEnd = if (isPhone) {
            if (visible) dp(200) else dp(6)
        } else {
            if (visible) dp(260) else dp(10)
        }
        cameraQuickBar.layoutParams = lp
        refreshButtonStates()
    }

    private fun setFocusMode(enabled: Boolean) {
        if (enabled == focusModeActive) return
        focusModeActive = enabled
        if (enabled) {
            savedLeftPanelVisible = leftToolbarScroll.visibility == View.VISIBLE
            savedRightPanelVisible = rightPanelScroll.visibility == View.VISIBLE
            savedCameraBarVisible = cameraQuickBar.visibility == View.VISIBLE
            savedPerfHudVisible = tvPerfHud.visibility == View.VISIBLE
            topHeaderBar.visibility = View.GONE
            leftToolbarScroll.visibility = View.GONE
            rightPanelScroll.visibility = View.GONE
            cameraQuickBar.visibility = View.GONE
            tvPerfHud.visibility = View.GONE
            btnExitFocus.visibility = View.VISIBLE
        } else {
            btnExitFocus.visibility = View.GONE
            topHeaderBar.visibility = View.VISIBLE
            leftToolbarScroll.visibility = if (savedLeftPanelVisible) View.VISIBLE else View.GONE
            rightPanelScroll.visibility = if (savedRightPanelVisible) View.VISIBLE else View.GONE
            cameraQuickBar.visibility = if (savedCameraBarVisible) View.VISIBLE else View.GONE
            tvPerfHud.visibility = if (savedPerfHudVisible) View.VISIBLE else View.GONE
        }
    }

    private fun applyPhoneResponsiveLayout() {
        btnToggleTools.visibility = View.VISIBLE

        // Compact top bar (~40dp height, ~34dp buttons, ~2dp margins, 11sp text)
        topHeaderBar.layoutParams = topHeaderBar.layoutParams.apply { height = dp(40) }
        topHeaderBar.setPadding(dp(2), 0, dp(2), 0)
        fun compactTopTree(v: View) {
            when (v) {
                is Button -> {
                    v.layoutParams = (v.layoutParams as? ViewGroup.MarginLayoutParams)?.apply {
                        height = dp(34)
                        marginStart = dp(2)
                        marginEnd = dp(2)
                    } ?: v.layoutParams
                    v.minHeight = dp(34)
                    v.minWidth = dp(34)
                    v.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11f)
                    v.setPadding(dp(6), 0, dp(6), 0)
                }
                is ImageButton -> {
                    v.layoutParams = (v.layoutParams as? ViewGroup.MarginLayoutParams)?.apply {
                        width = dp(34)
                        height = dp(34)
                        marginStart = dp(2)
                        marginEnd = dp(2)
                    } ?: v.layoutParams
                    v.setPadding(dp(8), dp(8), dp(8), dp(8))
                }
                is ViewGroup -> {
                    for (i in 0 until v.childCount) compactTopTree(v.getChildAt(i))
                }
                else -> {
                    val lp = v.layoutParams as? ViewGroup.MarginLayoutParams
                    if (lp != null && lp.width <= dp(2)) {
                        lp.height = dp(18)
                        lp.marginStart = dp(2)
                        lp.marginEnd = dp(2)
                        v.layoutParams = lp
                    }
                }
            }
        }
        compactTopTree(topHeaderBar)

        fun compactPanelButtons(v: View, btnH: Int, textSp: Float) {
            when (v) {
                is Button -> {
                    v.layoutParams = (v.layoutParams as? ViewGroup.MarginLayoutParams)?.apply {
                        height = dp(btnH)
                        marginStart = dp(2)
                        marginEnd = dp(2)
                        topMargin = minOf(topMargin, dp(2))
                        bottomMargin = minOf(bottomMargin, dp(2))
                    } ?: v.layoutParams
                    v.minHeight = dp(btnH)
                    v.minWidth = dp(30)
                    v.setTextSize(TypedValue.COMPLEX_UNIT_SP, textSp)
                    v.setPadding(dp(4), 0, dp(4), 0)
                }
                is ViewGroup -> {
                    for (i in 0 until v.childCount) compactPanelButtons(v.getChildAt(i), btnH, textSp)
                }
            }
        }

        // Compact Left Tool & Slider Drawer (168dp, starts closed)
        (leftToolbarScroll.layoutParams as FrameLayout.LayoutParams).let { lp ->
            lp.width = dp(168)
            lp.topMargin = dp(40)
            leftToolbarScroll.layoutParams = lp
        }
        leftToolbarScroll.getChildAt(0)?.setPadding(dp(4), dp(4), dp(4), dp(4))
        sliderRowContainer.layoutParams = sliderRowContainer.layoutParams.apply { height = dp(136) }
        compactPanelButtons(leftToolbarScroll, 32, 10.5f)

        // Compact Right Inspector Drawer (196dp, starts closed)
        (rightPanelScroll.layoutParams as FrameLayout.LayoutParams).let { lp ->
            lp.width = dp(196)
            lp.topMargin = dp(40)
            rightPanelScroll.layoutParams = lp
        }
        rightPanelScroll.getChildAt(0)?.setPadding(dp(4), dp(4), dp(4), dp(4))
        compactPanelButtons(rightPanelScroll, 34, 10.5f)

        // Compact Camera Quick Bar
        (cameraQuickBar.layoutParams as FrameLayout.LayoutParams).let { lp ->
            lp.height = dp(34)
            lp.topMargin = dp(44)
            cameraQuickBar.layoutParams = lp
        }
        compactPanelButtons(cameraQuickBar, 30, 10.5f)

        // Compact Perf HUD
        (tvPerfHud.layoutParams as FrameLayout.LayoutParams).let { lp ->
            lp.topMargin = dp(44)
            tvPerfHud.layoutParams = lp
        }
        tvPerfHud.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10.5f)
        tvPerfHud.setPadding(dp(6), dp(2), dp(6), dp(2))

        // Start with both panels closed on phone for unobstructed 3D viewport
        setLeftPanelVisible(false)
        setRightPanelVisible(false)
    }

    private fun refreshButtonStates() {
        btnViewPbr.isSelected = (viewMode == PaintEngineBridge.VIEW_PBR)
        btnViewColor.isSelected = (viewMode == PaintEngineBridge.VIEW_BASE_COLOR)
        btnViewRough.isSelected = (viewMode == PaintEngineBridge.VIEW_ROUGHNESS)
        btnViewMetal.isSelected = (viewMode == PaintEngineBridge.VIEW_METALLIC)
        btnViewNormal.isSelected = (viewMode == PaintEngineBridge.VIEW_NORMAL)
        btnViewEmissive.isSelected = (viewMode == PaintEngineBridge.VIEW_EMISSIVE)
        btnViewUv.isSelected = (viewMode == PaintEngineBridge.VIEW_UV)

        btnChanColor.isSelected = paintColor
        btnChanRough.isSelected = paintRough
        btnChanMetal.isSelected = paintMetal
        btnChanHeight.isSelected = paintHeight
        btnChanEmissive.isSelected = paintEmissive
        btnTouchPaint.isSelected = touchPaintEnabled
        btnTogglePanel.isSelected = rightPanelVisible

        btnToolBrush.isSelected = (activeTool == PaintEngineBridge.TOOL_BRUSH)
        btnToolEraser.isSelected = (activeTool == PaintEngineBridge.TOOL_ERASER)
        btnToolPick.isSelected = (activeTool == PaintEngineBridge.TOOL_EYEDROPPER)
        btnToolSmudge.isSelected = (activeTool == PaintEngineBridge.TOOL_SMUDGE)
        btnToolBlur.isSelected = (activeTool == PaintEngineBridge.TOOL_BLUR)

        btnPressureSize.isSelected = pressureSize
        btnPressureOpacity.isSelected = pressureOpacity
        btnSymX.isSelected = symX
        btnSymY.isSelected = symY
        btnSymZ.isSelected = symZ
        btnPartMask.isSelected = partMaskActive || viewport.partMaskPickMode

        btnTipRound.isSelected = (brushTip == 0)
        btnTipSquare.isSelected = (brushTip == 1)
        btnTipGrunge.isSelected = (brushTip == 2)
        btnTipScratch.isSelected = (brushTip == 3)
        btnTipSpeckle.isSelected = (brushTip == 4)
        btnTipPores.isSelected = (brushTip == 5)

        btnMaskOff.isSelected = (smartMaskMode == 0)
        btnMaskCavity.isSelected = (smartMaskMode == 1)
        btnMaskEdge.isSelected = (smartMaskMode == 2)

        btnEnvStudio.isSelected = (envPreset == 0)
        btnEnvDaylight.isSelected = (envPreset == 1)
        btnEnvSunset.isSelected = (envPreset == 2)
        btnEnvDarkRim.isSelected = (envPreset == 3)

        tabPaint.isSelected = (rightTab == 0)
        tabLayers.isSelected = (rightTab == 1)
        tabLight.isSelected = (rightTab == 2)
    }

    private fun refreshLayersUi() {
        layerListContainer.removeAllViews()
        val layers = PaintEngineBridge.nativeGetLayers()
        val activeLayer = layers.firstOrNull { it.active }
        if (activeLayer != null) {
            scrubLayerOpacity.setValue((activeLayer.opacity * 100).roundToInt().toFloat())
            val blendRes = when (activeLayer.blendMode) {
                1 -> R.string.blend_multiply
                2 -> R.string.blend_overlay
                3 -> R.string.blend_screen
                4 -> R.string.blend_add
                else -> R.string.blend_normal
            }
            btnLayerBlend.text = getString(blendRes)
        }

        val iconTints = PaintTheme.createIconTintColors(tokens)
        for (layer in layers) {
            val row = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                setPadding(dp(8), dp(2), dp(4), dp(2))
                background = PaintTheme.createRowDrawable(tokens, density, layer.active)
                layoutParams = LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(44)).apply {
                    bottomMargin = dp(4)
                }
                setOnClickListener {
                    PaintEngineBridge.nativeSetActiveLayer(layer.id)
                    refreshLayersUi()
                }
            }

            val nameView = TextView(this).apply {
                text = layer.name
                textSize = 13f
                setTextColor(if (layer.active) tokens.accentText else tokens.text)
                layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
            }
            val visBtn = ImageButton(this).apply {
                setImageResource(if (layer.visible) R.drawable.ic_lucide_eye else R.drawable.ic_lucide_eye_off)
                imageTintList = iconTints
                isSelected = layer.visible
                scaleType = ImageView.ScaleType.CENTER_INSIDE
                setPadding(dp(10), dp(10), dp(10), dp(10))
                background = PaintTheme.createGhostButtonDrawable(tokens, density)
                layoutParams = LinearLayout.LayoutParams(dp(40), dp(40))
                setOnClickListener {
                    PaintEngineBridge.nativeSetLayerVisible(layer.id, !layer.visible)
                    refreshLayersUi()
                    viewport.requestRender()
                    scheduleAutosave()
                }
            }
            val delBtn = ImageButton(this).apply {
                setImageResource(R.drawable.ic_lucide_trash)
                imageTintList = iconTints
                scaleType = ImageView.ScaleType.CENTER_INSIDE
                setPadding(dp(10), dp(10), dp(10), dp(10))
                background = PaintTheme.createGhostButtonDrawable(tokens, density)
                layoutParams = LinearLayout.LayoutParams(dp(40), dp(40))
                isEnabled = layers.size > 1
                alpha = if (layers.size > 1) 1f else 0.35f
                setOnClickListener {
                    PaintEngineBridge.nativeDeleteLayer(layer.id)
                    refreshLayersUi()
                    viewport.requestRender()
                    scheduleAutosave()
                }
            }

            row.addView(nameView)
            row.addView(visBtn)
            row.addView(delBtn)
            layerListContainer.addView(row)
        }
    }

    private fun updateColorPreview() {
        val color = Color.rgb(
            (brushR * 255).roundToInt().coerceIn(0, 255),
            (brushG * 255).roundToInt().coerceIn(0, 255),
            (brushB * 255).roundToInt().coerceIn(0, 255)
        )
        colorPreview.background = PaintTheme.flatRect(color, tokens.border, dp(1), dp(6).toFloat())
    }

    private fun syncBrushColorToEngine() {
        PaintEngineBridge.nativeSetBrushColor(brushR, brushG, brushB)
        PaintEngineBridge.nativeSetBrushEmissive(
            brushR * emissiveStrength,
            brushG * emissiveStrength,
            brushB * emissiveStrength
        )
        if (!paintColor) {
            paintColor = true
            PaintEngineBridge.nativeSetChannelMask5(paintColor, paintRough, paintMetal, paintHeight, paintEmissive)
            refreshButtonStates()
        }
    }

    private fun syncColorControls() {
        scrubRed.setValue((brushR * 255).roundToInt().toFloat())
        scrubGreen.setValue((brushG * 255).roundToInt().toFloat())
        scrubBlue.setValue((brushB * 255).roundToInt().toFloat())
        updateColorPreview()
    }

    private fun applySampledMaterial(sm: SampledMaterial) {
        brushR = sm.r
        brushG = sm.g
        brushB = sm.b
        brushRough = sm.roughness.coerceIn(0.04f, 1f)
        brushMetal = sm.metallic.coerceIn(0f, 1f)
        syncColorControls()
        scrubRoughness.setValue(brushRough)
        scrubMetallic.setValue(brushMetal)
    }

    private fun doUndo() {
        if (PaintEngineBridge.nativeUndo()) {
            refreshLayersUi()
            viewport.requestRender()
            scheduleAutosave()
        }
    }

    private fun doRedo() {
        if (PaintEngineBridge.nativeRedo()) {
            refreshLayersUi()
            viewport.requestRender()
            scheduleAutosave()
        }
    }

    private fun showNewProjectDialog() {
        val dlg = AlertDialog.Builder(this, R.style.KorbeloDialogTheme)
            .setTitle(R.string.new_project_title)
            .setMessage(R.string.new_project_msg)
            .setPositiveButton(R.string.new_project_confirm) { _, _ ->
                mainHandler.removeCallbacks(autosaveRunnable)
                autosaveDirty = false
                autosaveDir.listFiles()?.forEach { it.delete() }
                val res = PaintPreferences.getDefaultTexResolution(this)
                PaintEngineBridge.nativeResetNewProject(res)
                updateTexResButton(res)
                refreshLayersUi()
                viewport.requestRender()
            }
            .setNegativeButton(R.string.import_cancel, null)
            .show()
        PaintTheme.styleAlertDialog(dlg, tokens, density)
    }

    private fun handleModelPicked(uri: Uri) {
        try {
            val name = queryFileName(uri) ?: "model.glb"
            val ext = name.substringAfterLast('.', "glb").lowercase()
            val bytes = contentResolver.openInputStream(uri)?.use { it.readBytes() } ?: return
            val uv = PaintEngineBridge.nativeInspectModel(bytes, ext)
            if (uv == null || uv.reasonCode < 0) {
                Toast.makeText(this, uv?.error ?: "Failed to load model", Toast.LENGTH_LONG).show()
                return
            }
            showImportDialog(uv)
        } catch (e: Exception) {
            Toast.makeText(this, "Import error: ${e.message}", Toast.LENGTH_LONG).show()
        }
    }

    private fun showImportDialog(uv: UvAnalysis) {
        val box = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(20), dp(14), dp(20), dp(8))
        }
        val statusMsg = when (uv.reasonCode) {
            1 -> getString(R.string.import_uv_missing)
            2 -> getString(R.string.import_uv_palette)
            3 -> getString(R.string.import_uv_overlap)
            4 -> getString(R.string.import_uv_oor)
            else -> getString(R.string.import_uv_ok)
        }
        box.addView(TextView(this).apply {
            text = "$statusMsg\n(${uv.vertexCount} verts, ${uv.triangleCount} tris)"
            textSize = 13f
            setTextColor(if (uv.recommendAutoUv) tokens.accentText else tokens.text)
            setPadding(0, 0, 0, dp(10))
        })

        val uvGroup = RadioGroup(this)
        val rbExisting = RadioButton(this).apply {
            text = getString(R.string.import_use_existing)
            isEnabled = uv.hasUv
            setTextColor(tokens.text)
        }
        val rbAuto = RadioButton(this).apply {
            text = getString(R.string.import_auto_uv)
            setTextColor(tokens.text)
        }
        val rbAutoCyl = RadioButton(this).apply {
            text = getString(R.string.import_auto_uv_cyl)
            setTextColor(tokens.text)
        }
        uvGroup.addView(rbExisting)
        uvGroup.addView(rbAuto)
        uvGroup.addView(rbAutoCyl)
        if (uv.recommendAutoUv || !uv.hasUv) rbAuto.isChecked = true else rbExisting.isChecked = true
        box.addView(uvGroup)

        val cbBake = CheckBox(this).apply {
            text = getString(R.string.import_bake_colors)
            isChecked = uv.hasVertexColor || uv.hasBaseTexture
            setTextColor(tokens.text)
        }
        box.addView(cbBake)

        box.addView(TextView(this).apply {
            text = getString(R.string.import_resolution)
            textSize = 12f
            setTextColor(tokens.textMuted)
            setPadding(0, dp(10), 0, dp(2))
        })
        val resGroup = RadioGroup(this).apply { orientation = RadioGroup.HORIZONTAL }
        val defRes = PaintPreferences.getDefaultTexResolution(this)
        val rb1024 = RadioButton(this).apply { text = "1024 × 1024"; isChecked = (defRes < 2048); setTextColor(tokens.text) }
        val rb2048 = RadioButton(this).apply { text = "2048 × 2048"; isChecked = (defRes >= 2048); setTextColor(tokens.text) }
        resGroup.addView(rb1024)
        resGroup.addView(rb2048)
        box.addView(resGroup)

        val dlg = AlertDialog.Builder(this)
            .setTitle(getString(R.string.import_title))
            .setView(box)
            .setPositiveButton(getString(R.string.import_confirm)) { _, _ ->
                val useAuto = rbAuto.isChecked || rbAutoCyl.isChecked
                val autoMode = if (rbAutoCyl.isChecked) 1 else 0
                finalizeImportModel(useAuto, cbBake.isChecked, if (rb2048.isChecked) 2048 else 1024, autoMode)
            }
            .setNegativeButton(getString(R.string.import_cancel), null)
            .show()
        PaintTheme.styleAlertDialog(dlg, tokens, density)
    }

    private fun decodeRgbaBitmap(raw: ByteArray?): Triple<ByteArray, Int, Int>? {
        if (raw == null || raw.isEmpty()) return null
        val opts = BitmapFactory.Options().apply {
            inPreferredConfig = Bitmap.Config.ARGB_8888
            inPremultiplied = false
            inScaled = false
        }
        val bmp = BitmapFactory.decodeByteArray(raw, 0, raw.size, opts) ?: return null
        val argb = if (bmp.config == Bitmap.Config.ARGB_8888) bmp else bmp.copy(Bitmap.Config.ARGB_8888, false)
        val w = argb.width
        val h = argb.height
        val buf = ByteBuffer.allocate(w * h * 4)
        argb.copyPixelsToBuffer(buf)
        if (argb !== bmp) argb.recycle()
        bmp.recycle()
        return Triple(buf.array(), w, h)
    }

    private fun finalizeImportModel(useAutoUv: Boolean, bakeColors: Boolean, res: Int, autoUvMode: Int = 0) {
        val baseDec = if (bakeColors) decodeRgbaBitmap(PaintEngineBridge.nativeGetPendingEmbeddedTextureKind(0)) else null
        val mrDec = if (bakeColors) decodeRgbaBitmap(PaintEngineBridge.nativeGetPendingEmbeddedTextureKind(1)) else null
        val normDec = if (bakeColors) decodeRgbaBitmap(PaintEngineBridge.nativeGetPendingEmbeddedTextureKind(2)) else null
        val emDec = if (bakeColors) decodeRgbaBitmap(PaintEngineBridge.nativeGetPendingEmbeddedTextureKind(3)) else null

        val ok = PaintEngineBridge.nativeFinalizeImport(
            useAutoUv, bakeColors, res,
            baseDec?.first, baseDec?.second ?: 0, baseDec?.third ?: 0,
            autoUvMode,
            mrDec?.first, mrDec?.second ?: 0, mrDec?.third ?: 0,
            normDec?.first, normDec?.second ?: 0, normDec?.third ?: 0,
            emDec?.first, emDec?.second ?: 0, emDec?.third ?: 0
        )
        if (ok) {
            updateTexResButton(res)
            refreshLayersUi()
            viewport.requestRender()
            scheduleAutosave()
        } else {
            Toast.makeText(this, "Finalize import failed", Toast.LENGTH_SHORT).show()
        }
    }

    private fun updateTexResButton(res: Int) {
        val is2k = (res >= 2048)
        btnTexRes.text = if (is2k) "2K" else "1K"
        btnTexRes.isSelected = is2k
    }

    private fun showExportDialog() {
        val items = arrayOf(
            getString(R.string.export_glb),
            getString(R.string.export_png_base),
            getString(R.string.export_png_rough),
            getString(R.string.export_png_metal),
            getString(R.string.export_png_mr),
            getString(R.string.export_png_normal),
            getString(R.string.export_png_emissive)
        )
        val dlg = AlertDialog.Builder(this)
            .setTitle(getString(R.string.export_title))
            .setItems(items) { _, which ->
                pendingExportKind = when (which) {
                    0 -> -1
                    1 -> PaintEngineBridge.PNG_BASE_COLOR
                    2 -> PaintEngineBridge.PNG_ROUGHNESS
                    3 -> PaintEngineBridge.PNG_METALLIC
                    4 -> PaintEngineBridge.PNG_METALLIC_ROUGHNESS
                    5 -> PaintEngineBridge.PNG_NORMAL
                    else -> PaintEngineBridge.PNG_EMISSIVE
                }
                val fileName = when (pendingExportKind) {
                    -1 -> "korbelo_painted.glb"
                    PaintEngineBridge.PNG_BASE_COLOR -> "BaseColor.png"
                    PaintEngineBridge.PNG_ROUGHNESS -> "Roughness.png"
                    PaintEngineBridge.PNG_METALLIC -> "Metallic.png"
                    PaintEngineBridge.PNG_NORMAL -> "Normal.png"
                    PaintEngineBridge.PNG_EMISSIVE -> "Emissive.png"
                    else -> "MetallicRoughness.png"
                }
                val kind = pendingExportKind
                viewport.queueEvent {
                    val captured = try {
                        if (kind == -1) {
                            PaintEngineBridge.nativeExportGlb()
                        } else {
                            PaintEngineBridge.nativeExportPng(kind)
                        }
                    } catch (_: Throwable) {
                        null
                    }
                    runOnUiThread {
                        if (captured == null || captured.isEmpty()) {
                            pendingExportBytes = null
                            Toast.makeText(this, getString(R.string.export_failed), Toast.LENGTH_SHORT).show()
                        } else {
                            pendingExportBytes = captured
                            saveFileLauncher.launch(fileName)
                        }
                    }
                }
            }
            .show()
        PaintTheme.styleAlertDialog(dlg, tokens, density)
    }

    private fun performExportToUri(uri: Uri) {
        val bytes = pendingExportBytes
        pendingExportBytes = null
        if (bytes == null || bytes.isEmpty()) {
            Toast.makeText(this, getString(R.string.export_failed), Toast.LENGTH_SHORT).show()
            return
        }
        autosaveIo.execute {
            try {
                contentResolver.openOutputStream(uri)?.use { it.write(bytes) }
                runOnUiThread {
                    Toast.makeText(this, getString(R.string.export_done), Toast.LENGTH_SHORT).show()
                }
            } catch (e: Exception) {
                runOnUiThread {
                    Toast.makeText(this, "${getString(R.string.export_failed)}: ${e.message}", Toast.LENGTH_LONG).show()
                }
            }
        }
    }

    private fun buildThemePickerSection(onChanged: () -> Unit): LinearLayout {
        val container = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
        }

        val themeLabel = TextView(this).apply {
            text = getString(R.string.settings_theme)
            setTextColor(tokens.accentText)
            textSize = 13f
            setPadding(0, 0, 0, dp(6))
        }
        container.addView(themeLabel)

        val themes = listOf(
            PaintPreferences.THEME_KORBELO_DARK to getString(R.string.theme_dark),
            PaintPreferences.THEME_BLENDER_CLASSIC to getString(R.string.theme_blender),
            PaintPreferences.THEME_STUDIO_LIGHT to getString(R.string.theme_light),
            PaintPreferences.THEME_MIDNIGHT to getString(R.string.theme_midnight)
        )

        val themeButtons = mutableListOf<Pair<String, Button>>()
        val row1 = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL }
        val row2 = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply { topMargin = dp(6) }
        }

        fun refreshPickerColors() {
            val t = tokens
            themeLabel.setTextColor(t.accentText)
            val txtColors = PaintTheme.createButtonTextColors(t)
            for ((tid, btn) in themeButtons) {
                btn.isSelected = (PaintPreferences.getThemeId(this) == tid)
                btn.background = PaintTheme.createGhostButtonDrawable(t, density)
                btn.setTextColor(txtColors)
            }
        }

        val currentTheme = PaintPreferences.getThemeId(this)
        themes.forEachIndexed { idx, (tid, label) ->
            val btn = AppCompatButton(this).apply {
                text = label
                textSize = 13f
                isAllCaps = false
                minHeight = dp(42)
                isSelected = (currentTheme == tid)
                background = PaintTheme.createGhostButtonDrawable(tokens, density)
                setTextColor(PaintTheme.createButtonTextColors(tokens))
                layoutParams = LinearLayout.LayoutParams(0, dp(42), 1f).apply {
                    if (idx % 2 == 0) marginEnd = dp(6)
                }
                setOnClickListener {
                    PaintPreferences.setThemeId(this@MainActivity, tid)
                    tokens = PaintTheme.resolve(tid, PaintPreferences.getAccentId(this@MainActivity))
                    applyTheme()
                    refreshPickerColors()
                    onChanged()
                }
                PaintTheme.attachPressScale(this)
            }
            themeButtons.add(tid to btn)
            (if (idx < 2) row1 else row2).addView(btn)
        }
        container.addView(row1)
        container.addView(row2)

        val accentLabel = TextView(this).apply {
            text = getString(R.string.settings_accent)
            setTextColor(tokens.textMuted)
            textSize = 12.5f
            setPadding(0, dp(12), 0, dp(6))
        }
        container.addView(accentLabel)

        val accentRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val accents = listOf(
            PaintPreferences.ACCENT_TEAL to R.string.accent_teal,
            PaintPreferences.ACCENT_INDIGO to R.string.accent_indigo,
            PaintPreferences.ACCENT_AMBER to R.string.accent_amber,
            PaintPreferences.ACCENT_BLUE to R.string.accent_blue,
            PaintPreferences.ACCENT_ROSE to R.string.accent_rose
        )
        val swatchViews = mutableListOf<Pair<String, View>>()

        fun refreshAccentSwatches() {
            val t = tokens
            val curAcc = PaintPreferences.getAccentId(this)
            accentLabel.setTextColor(t.textMuted)
            for ((aid, v) in swatchViews) {
                val active = (curAcc == aid) || (curAcc == PaintPreferences.ACCENT_AUTO && PaintTheme.accentSwatchColor(aid) == t.accent)
                val bg = GradientDrawable().apply {
                    shape = GradientDrawable.RECTANGLE
                    cornerRadius = 6f * density
                    setColor(PaintTheme.accentSwatchColor(aid))
                    if (active) setStroke((2.5f * density).toInt(), t.text)
                }
                v.background = bg
            }
        }

        for ((aid, labelRes) in accents) {
            val sw = View(this).apply {
                contentDescription = getString(labelRes)
                layoutParams = LinearLayout.LayoutParams(dp(42), dp(42)).apply {
                    marginEnd = dp(8)
                }
                setOnClickListener {
                    PaintPreferences.setAccentId(this@MainActivity, aid)
                    tokens = PaintTheme.resolve(PaintPreferences.getThemeId(this@MainActivity), aid)
                    applyTheme()
                    refreshPickerColors()
                    refreshAccentSwatches()
                    onChanged()
                }
            }
            swatchViews.add(aid to sw)
            accentRow.addView(sw)
        }
        refreshAccentSwatches()
        container.addView(accentRow)
        return container
    }

    private fun showThemeQuickDialog() {
        val pad = dp(16)
        val body = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(pad, pad, pad, pad)
        }
        var dlgRef: AlertDialog? = null
        body.addView(buildThemePickerSection {
            dlgRef?.let { PaintTheme.styleAlertDialog(it, tokens, density) }
        })

        val dlg = AlertDialog.Builder(this, R.style.KorbeloDialogTheme)
            .setTitle(R.string.settings_theme)
            .setView(body)
            .setPositiveButton(R.string.dialog_ok, null)
            .create()
        dlgRef = dlg
        dlg.show()
        PaintTheme.styleAlertDialog(dlg, tokens, density)
    }

    private fun showSettingsDialog() {
        val pad = dp(18)
        val tInit = tokens

        var draftLang = PaintPreferences.getLanguage(this)
        var draftSens = PaintPreferences.getOrbitSensitivity(this)
        var draftInvertY = PaintPreferences.isInvertOrbitY(this)
        var draftTouchPaint = touchPaintEnabled
        var draftPSize = pressureSize
        var draftPOpac = pressureOpacity
        var draftRes = PaintPreferences.getDefaultTexResolution(this)
        var draftGpu = PaintPreferences.isGpuEngineEnabled(this)
        var draftPerfHud = perfHudEnabled

        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(pad, dp(10), pad, dp(10))
        }

        val dialogSwitches = mutableListOf<SwitchMaterial>()
        val dialogHeaders = mutableListOf<TextView>()
        val dialogRadios = mutableListOf<RadioButton>()
        val dialogDividers = mutableListOf<View>()
        val dialogScrubs = mutableListOf<ScrubNumberView>()
        var dlgRef: AlertDialog? = null

        fun refreshDialogTheme() {
            val t = tokens
            val swThumb = PaintTheme.createSwitchThumbTint(t)
            val swTrack = PaintTheme.createSwitchTrackTint(t)
            val rTint = ColorStateList.valueOf(t.accent)
            for (h in dialogHeaders) h.setTextColor(t.accentText)
            for (d in dialogDividers) d.setBackgroundColor(t.border)
            for (sw in dialogSwitches) {
                sw.setTextColor(t.text)
                sw.thumbTintList = swThumb
                sw.trackTintList = swTrack
            }
            for (rb in dialogRadios) {
                rb.setTextColor(t.text)
                rb.buttonTintList = rTint
            }
            for (sc in dialogScrubs) sc.applyTheme(t)
            dlgRef?.let { PaintTheme.styleAlertDialog(it, t, density) }
        }

        root.addView(buildThemePickerSection { refreshDialogTheme() })

        val divider = View(this).apply {
            setBackgroundColor(tInit.border)
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                (1f * density).toInt().coerceAtLeast(1)
            ).apply {
                topMargin = dp(12)
                bottomMargin = dp(10)
            }
        }
        dialogDividers.add(divider)
        root.addView(divider)

        fun makeSwitch(titleRes: Int, checked: Boolean, onChanged: (Boolean) -> Unit): SwitchMaterial {
            return SwitchMaterial(this).apply {
                text = getString(titleRes)
                setTextColor(tInit.text)
                textSize = 13.5f
                minHeight = dp(44)
                isChecked = checked
                thumbTintList = PaintTheme.createSwitchThumbTint(tInit)
                trackTintList = PaintTheme.createSwitchTrackTint(tInit)
                setOnCheckedChangeListener { _, isChecked -> onChanged(isChecked) }
                dialogSwitches.add(this)
            }
        }

        // Language selector (TR / EN)
        val langLabel = TextView(this).apply {
            text = getString(R.string.settings_language)
            setTextColor(tInit.accentText)
            textSize = 13f
            dialogHeaders.add(this)
        }
        val langGroup = RadioGroup(this).apply { orientation = RadioGroup.HORIZONTAL }
        val rbTr = RadioButton(this).apply {
            id = View.generateViewId()
            text = getString(R.string.settings_lang_tr)
            textSize = 13.5f
            minHeight = dp(44)
            setTextColor(tInit.text)
            buttonTintList = ColorStateList.valueOf(tInit.accent)
            dialogRadios.add(this)
        }
        val rbEn = RadioButton(this).apply {
            id = View.generateViewId()
            text = getString(R.string.settings_lang_en)
            textSize = 13.5f
            minHeight = dp(44)
            setPadding(dp(14), 0, 0, 0)
            setTextColor(tInit.text)
            buttonTintList = ColorStateList.valueOf(tInit.accent)
            dialogRadios.add(this)
        }
        langGroup.addView(rbTr)
        langGroup.addView(rbEn)
        if (draftLang == PaintPreferences.LANG_EN) rbEn.isChecked = true else rbTr.isChecked = true
        langGroup.setOnCheckedChangeListener { _, checkedId ->
            draftLang = if (checkedId == rbEn.id) PaintPreferences.LANG_EN else PaintPreferences.LANG_TR
        }
        root.addView(langLabel)
        root.addView(langGroup)

        // Default texture resolution selector (1024 / 2048)
        val resLabel = TextView(this).apply {
            text = getString(R.string.settings_default_res)
            setTextColor(tInit.accentText)
            textSize = 13f
            setPadding(0, dp(6), 0, 0)
            dialogHeaders.add(this)
        }
        val resGroup = RadioGroup(this).apply { orientation = RadioGroup.HORIZONTAL }
        val rb1024 = RadioButton(this).apply {
            id = View.generateViewId()
            text = "1024 × 1024"
            textSize = 13.5f
            minHeight = dp(44)
            setTextColor(tInit.text)
            buttonTintList = ColorStateList.valueOf(tInit.accent)
            dialogRadios.add(this)
        }
        val rb2048 = RadioButton(this).apply {
            id = View.generateViewId()
            text = "2048 × 2048"
            textSize = 13.5f
            minHeight = dp(44)
            setPadding(dp(14), 0, 0, 0)
            setTextColor(tInit.text)
            buttonTintList = ColorStateList.valueOf(tInit.accent)
            dialogRadios.add(this)
        }
        resGroup.addView(rb1024)
        resGroup.addView(rb2048)
        if (draftRes >= 2048) rb2048.isChecked = true else rb1024.isChecked = true
        resGroup.setOnCheckedChangeListener { _, checkedId ->
            draftRes = if (checkedId == rb2048.id) 2048 else 1024
        }
        root.addView(resLabel)
        root.addView(resGroup)

        // Orbit sensitivity ScrubNumberView
        val sensScrub = ScrubNumberView(this).apply {
            configure(
                label = getString(R.string.settings_orbit_sens),
                min = 0.5f,
                max = 2.0f,
                step = 0.1f,
                current = draftSens,
                isInteger = false,
                format = "%.1f",
                suffix = "x",
                default = 1.0f
            )
            onValueChanged = { value, _ -> draftSens = value }
            applyTheme(tInit)
            dialogScrubs.add(this)
        }
        root.addView(
            sensScrub,
            LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                dp(42)
            ).apply {
                topMargin = dp(6)
                bottomMargin = dp(8)
            }
        )

        root.addView(makeSwitch(R.string.settings_invert_y, draftInvertY) { draftInvertY = it })
        root.addView(makeSwitch(R.string.settings_touch_paint, draftTouchPaint) { draftTouchPaint = it })
        root.addView(makeSwitch(R.string.label_pressure_size, draftPSize) { draftPSize = it })
        root.addView(makeSwitch(R.string.label_pressure_opacity, draftPOpac) { draftPOpac = it })
        root.addView(makeSwitch(R.string.settings_gpu_engine, draftGpu) { draftGpu = it })
        root.addView(makeSwitch(R.string.settings_perf_hud, draftPerfHud) { draftPerfHud = it })

        val scroll = ScrollView(this).apply { addView(root) }

        val dlg = AlertDialog.Builder(this, R.style.KorbeloDialogTheme)
            .setTitle(R.string.settings_title)
            .setView(scroll)
            .setPositiveButton(R.string.dialog_ok) { _, _ ->
                val langChanged = draftLang != PaintPreferences.getLanguage(this)
                PaintPreferences.setLanguage(this, draftLang)
                PaintPreferences.setOrbitSensitivity(this, draftSens)
                PaintPreferences.setInvertOrbitY(this, draftInvertY)
                PaintPreferences.setDefaultTexResolution(this, draftRes)
                PaintPreferences.setTouchPaintEnabled(this, draftTouchPaint)
                PaintPreferences.setGpuEngineEnabled(this, draftGpu)
                PaintPreferences.setPerfHudEnabled(this, draftPerfHud)

                perfHudEnabled = draftPerfHud
                viewport.perfHudEnabled = draftPerfHud
                tvPerfHud.visibility = if (draftPerfHud) View.VISIBLE else View.GONE

                touchPaintEnabled = draftTouchPaint
                viewport.touchPaintEnabled = draftTouchPaint
                pressureSize = draftPSize
                pressureOpacity = draftPOpac

                PaintEngineBridge.nativeSetUseGpuEngine(draftGpu)
                PaintEngineBridge.nativeSetCameraOptions(draftSens, draftInvertY)
                PaintEngineBridge.nativeSetPressureSettings(pressureSize, pressureOpacity)
                refreshButtonStates()
                viewport.requestRender()

                if (langChanged) {
                    recreate()
                }
            }
            .setNeutralButton(R.string.settings_reset) { _, _ ->
                val langChanged = PaintPreferences.getLanguage(this) != PaintPreferences.LANG_TR
                PaintPreferences.resetDefaults(this)
                tokens = PaintTheme.resolve(PaintPreferences.THEME_KORBELO_DARK, PaintPreferences.ACCENT_AUTO)
                touchPaintEnabled = false
                viewport.touchPaintEnabled = false
                pressureSize = true
                pressureOpacity = true
                PaintEngineBridge.nativeSetCameraOptions(1.0f, false)
                PaintEngineBridge.nativeSetPressureSettings(true, true)
                applyTheme()
                if (langChanged) {
                    recreate()
                }
            }
            .create()
        dlgRef = dlg
        dlg.show()
        PaintTheme.styleAlertDialog(dlg, tokens, density)
    }

    private fun queryFileName(uri: Uri): String? {
        contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
            if (c.moveToFirst()) return c.getString(0)
        }
        return null
    }
}
