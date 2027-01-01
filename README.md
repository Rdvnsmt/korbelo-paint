# Korbelo Paint

A mobile 3D PBR texture painting studio for Android, built with a custom **C++20 + OpenGL ES 3.0** GPU painting engine and a **Kotlin** studio interface (`v0.1.1`).

> **Download APK:** Get the latest pre-release build from [GitHub Releases](https://github.com/Rdvnsmt/korbelo-paint/releases) *(early alpha — bug reports and feedback welcome!)*.

![Korbelo Paint Demo](docs/demo.gif)

---

## Features

- **GPU-Accelerated PBR Painting:** Real-time 3D & 2D UV texture painting at `1024×1024` and `2048×2048` with live seam dilation, ping-pong layer compositing, and affected-triangle subset rendering.
- **PBR Channels:** Base Color, Roughness, Metallic, Height (live 2-scale Sobel → tangent-space Normal Map + RNM blending over imported normal maps), and Emissive.
- **Brush Engine & Tools:**
  - Brush, Eraser, Eyedropper, Fill, Smudge (GPU-resident pickup), and Blur
  - 6 procedural alpha tips (Round, Square, Grunge, Scratches, Speckle, Pores), spacing, jitter, pressure-sensitive size/opacity, and X/Y/Z symmetry
- **Material Presets & Smart Masks:**
  - 8 built-in PBR material presets
  - Position-welded AO & Curvature baker with Cavity/Edge Smart Masks
  - UV Island / Part Masking
- **Layers & Blending:**
  - Multi-layer stack with visibility, opacity, blend modes (Normal, Multiply, Overlay, Screen, Add)
  - Reorder, duplicate, merge down, and tile/rect Undo/Redo history
- **UV Tools & Viewport:**
  - Smart 6-Axis Box and Cylindrical Auto-UV unwrapping
  - Interactive 2D UV Map view with direct 2D UV painting
  - 4 studio IBL lighting presets with rotatable environment & exposure
  - PBR, Base Color, Roughness, Metallic, Normal, Emissive, and UV inspection modes
- **Import & Export:**
  - Full PBR `.glb` import (BaseColor, MetallicRoughness, Normal, Emissive) and `.obj` import
  - `.glb` export (embedded PNG maps) and per-channel PNG export (BaseColor, Roughness, Metallic, MetallicRoughness, Normal, Emissive)
  - Automatic background autosave and recovery
- **Studio Interface & Input:**
  - Landscape studio layout with Samsung S Pen side-button eraser toggle
  - Live FPS / ms performance HUD
  - 4 themes (**Korbelo Dark**, **Blender Classic**, **Studio Light**, **Midnight**) and 5 accent colors
  - English (`EN`) and Turkish (`TR`) localization

---

## Architecture

```text
app/src/main/
├── cpp/                            # C++20 native GPU painting engine (JNI + OpenGL ES 3.0)
│   ├── CMakeLists.txt
│   ├── PaintEngine.h / .cpp        # Core engine orchestration, camera, tools & undo/redo
│   ├── GpuPaintPipeline.h / .cpp   # GPU layer compositing, dabs, Sobel normal & dilation
│   ├── PbrRenderer.h / .cpp        # OpenGL ES 3.0 PBR viewport & 2D UV view renderer
│   ├── PaintDocument.h / .cpp      # Document state, layers & imported PBR map storage
│   ├── SmartUV.h / .cpp            # UV analysis, Smart Box / Cylindrical unwrap & baking
│   ├── Bvh.h / .cpp                # Raycast & sphere-query BVH acceleration
│   ├── ModelLoader.h / .cpp        # GLB (with embedded PBR textures) & OBJ loader
│   ├── GlbExporter.h / .cpp        # GLB & PNG channel exporter
│   ├── MiniJson.h / .cpp           # Lightweight JSON parser for glTF metadata
│   ├── MeshData.h                  # Shared mesh, material & dirty-rect types
│   ├── VecMath.h                   # Vector, matrix & math utilities
│   └── jni_bridge.cpp              # Kotlin ↔ C++ JNI bridge
└── java/com/korbelo/paint/         # Kotlin Android UI layer
    ├── MainActivity.kt
    ├── PaintGLSurfaceView.kt
    ├── PaintEngineBridge.kt
    ├── PaintPreferences.kt
    ├── PaintTheme.kt
    ├── ScrubNumberView.kt
    └── VerticalSliderView.kt
```

---

## Tech Stack & Requirements

- **Android:** `minSdk 28`, `targetSdk 36`, `compileSdk 37` (`arm64-v8a`)
- **Native:** C++20, Android NDK, CMake `3.22.1+`, OpenGL ES `3.0` (`GLESv3`, `EGL`)
- **JVM / Build:** JDK 17, Gradle `9.1.0`, Android Gradle Plugin `9.0.1`
- **Dependencies:** AndroidX Core KTX `1.15.0`, AppCompat `1.7.0`, Material Components `1.12.0`

---

## Building

Open the repository root in **Android Studio** and let Gradle sync, then build/run the `app` configuration on an `arm64-v8a` device or emulator supporting OpenGL ES 3.0.

> **Note:** Only `gradle/wrapper/gradle-wrapper.properties` is currently tracked (the `gradlew` / `gradlew.bat` scripts are not included yet).

---

## Korbelo Creative Suite

| App | Description | Download |
|---|---|---|
| **[Korbelo](https://github.com/Rdvnsmt/korbelo)** | 3D Modeling & Sculpting (C++20 / OpenGL ES 3.0) | [Releases](https://github.com/Rdvnsmt/korbelo/releases) |
| **[Korbelo Paint](https://github.com/Rdvnsmt/korbelo-paint)** | 3D PBR Texture Painting (C++20 / OpenGL ES 3.0) | [Releases](https://github.com/Rdvnsmt/korbelo-paint/releases) |
| **[Korbelo Draw](https://github.com/Rdvnsmt/korbelo-draw)** | 2D Digital Drawing & Painting (C++20 / OpenGL ES 3.0) | [Releases](https://github.com/Rdvnsmt/korbelo-draw/releases) |
| **[Korbelo Pixel](https://github.com/Rdvnsmt/korbelo-pixel)** | Pixel Art & Sprite Animation (Kotlin) | [Releases](https://github.com/Rdvnsmt/korbelo-pixel/releases) |

---

## License

This project is licensed under the **PolyForm Noncommercial License 1.0.0** — free for personal, educational, and non-commercial use; commercial use or redistribution for profit is prohibited without permission. See the [LICENSE](LICENSE) file for details.
