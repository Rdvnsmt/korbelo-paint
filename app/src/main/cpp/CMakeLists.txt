cmake_minimum_required(VERSION 3.22.1)
project(korbelo_paint_engine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(korbelo_paint_engine SHARED
    MiniJson.cpp
    Bvh.cpp
    ModelLoader.cpp
    SmartUV.cpp
    PaintDocument.cpp
    GpuPaintPipeline.cpp
    PbrRenderer.cpp
    GlbExporter.cpp
    PaintEngine.cpp
    jni_bridge.cpp
)

target_include_directories(korbelo_paint_engine PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(korbelo_paint_engine
    GLESv3
    EGL
    android
    log
    z
)
