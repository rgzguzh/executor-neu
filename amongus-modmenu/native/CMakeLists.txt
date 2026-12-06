cmake_minimum_required(VERSION 3.22.1)
project(modmenu LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# ImGui is pinned; point MODMENU_IMGUI_DIR at a checkout to build offline.
set(IMGUI_TAG v1.91.8)
if(MODMENU_IMGUI_DIR)
    set(IMGUI_DIR "${MODMENU_IMGUI_DIR}")
else()
    include(FetchContent)
    FetchContent_Declare(
        imgui
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG ${IMGUI_TAG}
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(imgui)
    set(IMGUI_DIR "${imgui_SOURCE_DIR}")
endif()

add_library(modmenu SHARED
    src/entry.cpp
    src/il2cpp_api.cpp
    src/util.cpp
    src/game.cpp
    src/hooks.cpp
    src/overlay.cpp
    third_party/and64inlinehook/And64InlineHook.cpp

    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp
)

target_include_directories(modmenu PRIVATE
    include
    third_party/and64inlinehook
    ${IMGUI_DIR}
    ${IMGUI_DIR}/backends
)

target_compile_options(modmenu PRIVATE
    -O2
    -fvisibility=hidden
    -fvisibility-inlines-hidden
    -ffunction-sections
    -fdata-sections
    -Wall
    -Wextra
    -Wno-unused-parameter
    -Wno-missing-field-initializers
)

# Upstream code, kept byte-identical to the vendored copy.
set_source_files_properties(
    third_party/and64inlinehook/And64InlineHook.cpp
    PROPERTIES COMPILE_OPTIONS "-Wno-sign-compare"
)

target_compile_definitions(modmenu PRIVATE IMGUI_IMPL_OPENGL_ES3)

target_link_options(modmenu PRIVATE
    -Wl,--gc-sections
    -Wl,--no-undefined
    -Wl,-z,max-page-size=16384
    -Wl,--exclude-libs,ALL
    -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/exports.map
)

target_link_libraries(modmenu
    android
    log
    EGL
    GLESv3
)
