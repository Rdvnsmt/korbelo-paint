package com.korbelo.paint

import android.content.Context
import android.opengl.GLSurfaceView
import android.os.SystemClock
import android.util.AttributeSet
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.ScaleGestureDetector
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10
import kotlin.math.hypot

/**
 * OpenGL ES 3.0 viewport matching Korbelo's S Pen-first model:
 * - S Pen (TOOL_TYPE_STYLUS / ERASER): paints with real pressure & historical points.
 * - Finger (TOOL_TYPE_FINGER): UI & camera ONLY by default (touchPaintEnabled = false).
 *   1-finger drag orbits; 2-finger pinch zooms + drag pans; 2-finger tap = Undo; 3-finger tap = Redo.
 *   When touchPaintEnabled = true, 1-finger drag on the mesh also paints.
 */
class PaintGLSurfaceView @JvmOverloads constructor(
    context: Context,
    attrs: AttributeSet? = null
) : GLSurfaceView(context, attrs), GLSurfaceView.Renderer {

    var touchPaintEnabled: Boolean = false
    var activeToolId: Int = PaintEngineBridge.TOOL_BRUSH
    var perfHudEnabled: Boolean = true
    var partMaskPickMode: Boolean = false

    var onMaterialSampled: ((SampledMaterial) -> Unit)? = null
    var onTwoFingerUndo: (() -> Unit)? = null
    var onThreeFingerRedo: (() -> Unit)? = null
    var onStrokeFinished: (() -> Unit)? = null
    var onGlSurfaceReady: (() -> Unit)? = null
    var onPerfStatsUpdated: ((fps: Int, frameMs: Float) -> Unit)? = null
    var onPartMaskPicked: ((ok: Boolean) -> Unit)? = null
    var onStylusSideButton: (() -> Unit)? = null

    private var smoothedFrameMs: Float = 0f
    private var lastPerfEmitMs: Long = 0L
    private var perfFramesInWindow: Int = 0
    private var prevStylusButtonDown: Boolean = false

    private var lastStylusTimeMs = 0L
    private var mode = Mode.IDLE

    private var singleLastX = 0f
    private var singleLastY = 0f

    private var multiDownTimeMs = 0L
    private var multiMaxPointers = 0
    private var multiStartCX = 0f
    private var multiStartCY = 0f
    private var multiLastCX = 0f
    private var multiLastCY = 0f
    private var multiMoved = false

    private val tapSlopPx = 18f * resources.displayMetrics.density

    private enum class Mode {
        IDLE, PAINT, ORBIT, MULTI
    }

    private val scaleDetector = ScaleGestureDetector(
        context,
        object : ScaleGestureDetector.SimpleOnScaleGestureListener() {
            override fun onScale(detector: ScaleGestureDetector): Boolean {
                val sf = detector.scaleFactor
                if (sf > 0.2f && sf < 5f) {
                    PaintEngineBridge.nativeZoom(sf)
                    multiMoved = true
                    requestRender()
                }
                return true
            }
        }
    )

    init {
        setEGLContextClientVersion(3)
        preserveEGLContextOnPause = true
        setRenderer(this)
        renderMode = RENDERMODE_WHEN_DIRTY
    }

    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
        PaintEngineBridge.nativeInit()
        onGlSurfaceReady?.invoke()
    }

    override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
        PaintEngineBridge.nativeResize(width, height)
    }

    override fun onDrawFrame(gl: GL10?) {
        if (!perfHudEnabled) {
            PaintEngineBridge.nativeDraw()
            return
        }
        val t0 = System.nanoTime()
        PaintEngineBridge.nativeDraw()
        val drawMs = (System.nanoTime() - t0) / 1_000_000f
        smoothedFrameMs = if (smoothedFrameMs <= 0.01f) drawMs else (smoothedFrameMs * 0.8f + drawMs * 0.2f)
        perfFramesInWindow++
        val nowMs = SystemClock.uptimeMillis()
        if (lastPerfEmitMs == 0L) lastPerfEmitMs = nowMs
        val elapsedMs = nowMs - lastPerfEmitMs
        if (elapsedMs >= 250L) {
            val estFps = (1000f / smoothedFrameMs.coerceAtLeast(8.33f)).toInt().coerceIn(1, 120)
            val msSnapshot = smoothedFrameMs
            perfFramesInWindow = 0
            lastPerfEmitMs = nowMs
            post { onPerfStatsUpdated?.invoke(estFps, msSnapshot) }
        }
    }

    private fun isStylusButtonPressed(event: MotionEvent): Boolean {
        val mask = MotionEvent.BUTTON_STYLUS_PRIMARY or MotionEvent.BUTTON_SECONDARY
        return (event.buttonState and mask) != 0
    }

    private fun checkStylusSideButton(event: MotionEvent): Boolean {
        val mask = MotionEvent.BUTTON_STYLUS_PRIMARY or MotionEvent.BUTTON_SECONDARY
        val buttonNow = isStylusButtonPressed(event)
        val risingEdge = (buttonNow && !prevStylusButtonDown) ||
            (event.actionMasked == MotionEvent.ACTION_BUTTON_PRESS && (event.actionButton and mask) != 0)
        prevStylusButtonDown = buttonNow
        if (risingEdge) {
            lastStylusTimeMs = SystemClock.uptimeMillis()
            performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK)
            onStylusSideButton?.invoke()
            return true
        }
        return false
    }

    override fun onHoverEvent(event: MotionEvent): Boolean {
        val toolType = event.getToolType(0)
        val isStylus = (toolType == MotionEvent.TOOL_TYPE_STYLUS || toolType == MotionEvent.TOOL_TYPE_ERASER)
        if (isStylus) {
            when (event.actionMasked) {
                MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE -> {
                    lastStylusTimeMs = SystemClock.uptimeMillis()
                    checkStylusSideButton(event)
                    PaintEngineBridge.nativeHover(event.x, event.y)
                    requestRender()
                }
                MotionEvent.ACTION_HOVER_EXIT -> {
                    prevStylusButtonDown = isStylusButtonPressed(event)
                }
                MotionEvent.ACTION_BUTTON_PRESS, MotionEvent.ACTION_BUTTON_RELEASE -> {
                    checkStylusSideButton(event)
                }
            }
        }
        return true
    }

    override fun onGenericMotionEvent(event: MotionEvent): Boolean {
        val toolType = event.getToolType(0)
        val isStylus = (toolType == MotionEvent.TOOL_TYPE_STYLUS || toolType == MotionEvent.TOOL_TYPE_ERASER)
        if (isStylus && (event.actionMasked == MotionEvent.ACTION_BUTTON_PRESS ||
                event.actionMasked == MotionEvent.ACTION_BUTTON_RELEASE)) {
            checkStylusSideButton(event)
            return true
        }
        return super.onGenericMotionEvent(event)
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        val now = SystemClock.uptimeMillis()
        val action = event.actionMasked
        val toolType = event.getToolType(0)
        val isStylus = (toolType == MotionEvent.TOOL_TYPE_STYLUS || toolType == MotionEvent.TOOL_TYPE_ERASER)

        if (isStylus) {
            lastStylusTimeMs = now
            checkStylusSideButton(event)
        } else if (touchPaintEnabled && now - lastStylusTimeMs < 350L && event.pointerCount == 1 && mode == Mode.IDLE) {
            // Palm rejection window when touch painting is enabled
            return true
        }

        if (event.pointerCount >= 2) {
            scaleDetector.onTouchEvent(event)
        }

        when (action) {
            MotionEvent.ACTION_DOWN -> {
                val x = event.x
                val y = event.y
                singleLastX = x
                singleLastY = y
                multiMaxPointers = 1

                if (partMaskPickMode) {
                    val ok = PaintEngineBridge.nativeSelectPartMask(x, y)
                    partMaskPickMode = false
                    requestRender()
                    onPartMaskPicked?.invoke(ok)
                    mode = Mode.IDLE
                    return true
                }

                if (isStylus) {
                    // S Pen always paints (or picks on GL thread)
                    if (activeToolId == PaintEngineBridge.TOOL_EYEDROPPER) {
                        mode = Mode.PAINT
                        queueEvent {
                            val sampled = PaintEngineBridge.nativePickMaterialOnGl(x, y)
                            if (sampled != null) onMaterialSampled?.invoke(sampled)
                        }
                    } else {
                        mode = Mode.PAINT
                        val pressure = event.pressure.coerceIn(0.05f, 1.0f)
                        val sampled = PaintEngineBridge.nativeStrokeDown(x, y, pressure)
                        if (sampled != null) onMaterialSampled?.invoke(sampled)
                        requestRender()
                    }
                } else if (touchPaintEnabled && PaintEngineBridge.nativeHitTest(x, y)) {
                    // Touch painting explicitly enabled AND finger touched the model
                    if (activeToolId == PaintEngineBridge.TOOL_EYEDROPPER) {
                        mode = Mode.PAINT
                        queueEvent {
                            val sampled = PaintEngineBridge.nativePickMaterialOnGl(x, y)
                            if (sampled != null) onMaterialSampled?.invoke(sampled)
                        }
                    } else {
                        mode = Mode.PAINT
                        val sampled = PaintEngineBridge.nativeStrokeDown(x, y, 0.72f)
                        if (sampled != null) onMaterialSampled?.invoke(sampled)
                        requestRender()
                    }
                } else {
                    // Finger default: camera orbit only, never paints
                    mode = Mode.ORBIT
                }
            }

            MotionEvent.ACTION_POINTER_DOWN -> {
                if (mode == Mode.PAINT) {
                    PaintEngineBridge.nativeStrokeUp()
                }
                mode = Mode.MULTI
                multiMaxPointers = maxOf(multiMaxPointers, event.pointerCount)
                if (event.pointerCount == 2) {
                    multiDownTimeMs = now
                    val (cx, cy) = centroid(event)
                    multiStartCX = cx
                    multiStartCY = cy
                    multiLastCX = cx
                    multiLastCY = cy
                    multiMoved = false
                }
            }

            MotionEvent.ACTION_MOVE -> {
                when (mode) {
                    Mode.PAINT -> {
                        if (activeToolId == PaintEngineBridge.TOOL_EYEDROPPER) {
                            val px = event.x
                            val py = event.y
                            queueEvent {
                                val sampled = PaintEngineBridge.nativePickMaterialOnGl(px, py)
                                if (sampled != null) onMaterialSampled?.invoke(sampled)
                            }
                            return true
                        }
                        val pressure = if (isStylus) event.pressure.coerceIn(0.05f, 1.0f) else 0.72f
                        var prevX = singleLastX
                        var prevY = singleLastY
                        val hist = event.historySize
                        for (h in 0 until hist) {
                            val hx = event.getHistoricalX(0, h)
                            val hy = event.getHistoricalY(0, h)
                            if (hypot((hx - prevX).toDouble(), (hy - prevY).toDouble()) >= 4.0) {
                                val hp = if (isStylus) event.getHistoricalPressure(0, h).coerceIn(0.05f, 1.0f) else 0.72f
                                PaintEngineBridge.nativeStrokeMove(hx, hy, hp)
                                prevX = hx
                                prevY = hy
                            }
                        }
                        val sampled = PaintEngineBridge.nativeStrokeMove(event.x, event.y, pressure)
                        singleLastX = event.x
                        singleLastY = event.y
                        if (sampled != null) onMaterialSampled?.invoke(sampled)
                        requestRender()
                    }
                    Mode.ORBIT -> {
                        val dx = event.x - singleLastX
                        val dy = event.y - singleLastY
                        singleLastX = event.x
                        singleLastY = event.y
                        PaintEngineBridge.nativeOrbit(dx, dy)
                        requestRender()
                    }
                    Mode.MULTI -> {
                        if (event.pointerCount >= 2) {
                            val (cx, cy) = centroid(event)
                            val dx = cx - multiLastCX
                            val dy = cy - multiLastCY
                            multiLastCX = cx
                            multiLastCY = cy
                            if (hypot((cx - multiStartCX).toDouble(), (cy - multiStartCY).toDouble()) > tapSlopPx) {
                                multiMoved = true
                            }
                            if (multiMoved) {
                                if (event.pointerCount == 2) {
                                    PaintEngineBridge.nativePan(dx, dy)
                                } else {
                                    PaintEngineBridge.nativeOrbit(dx, dy)
                                }
                                requestRender()
                            }
                        }
                    }
                    Mode.IDLE -> Unit
                }
            }

            MotionEvent.ACTION_POINTER_UP -> {
                if (mode == Mode.MULTI && event.pointerCount == 2) {
                    val dur = now - multiDownTimeMs
                    if (!multiMoved && dur < 260L) {
                        performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK)
                        if (multiMaxPointers == 2) {
                            onTwoFingerUndo?.invoke()
                        } else if (multiMaxPointers >= 3) {
                            onThreeFingerRedo?.invoke()
                        }
                    }
                }
            }

            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                if (mode == Mode.PAINT) {
                    PaintEngineBridge.nativeStrokeUp()
                    onStrokeFinished?.invoke()
                }
                mode = Mode.IDLE
                multiMaxPointers = 0
                requestRender()
            }
        }
        return true
    }

    private fun centroid(event: MotionEvent): Pair<Float, Float> {
        var sx = 0f
        var sy = 0f
        val count = event.pointerCount.coerceAtLeast(1)
        for (i in 0 until count) {
            sx += event.getX(i)
            sy += event.getY(i)
        }
        return (sx / count) to (sy / count)
    }
}
