#!/usr/bin/env bash
# Builds libmodmenu.so for arm64-v8a.
# Requires: Android NDK r27+ (ANDROID_NDK_HOME), cmake 3.22+, ninja or make.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
NDK="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-}}"
if [[ -z "${NDK}" || ! -f "${NDK}/build/cmake/android.toolchain.cmake" ]]; then
    echo "ANDROID_NDK_HOME must point at an Android NDK (r27c or newer)." >&2
    exit 1
fi

BUILD_DIR="${ROOT}/build/native"
cmake -S "${ROOT}/native" -B "${BUILD_DIR}" \
    -G "Unix Makefiles" \
    -DCMAKE_TOOLCHAIN_FILE="${NDK}/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-26 \
    -DANDROID_STL=c++_static \
    -DCMAKE_BUILD_TYPE=Release \
    ${MODMENU_IMGUI_DIR:+-DMODMENU_IMGUI_DIR="${MODMENU_IMGUI_DIR}"}

cmake --build "${BUILD_DIR}" -j "$(nproc)"

OUT="${ROOT}/build/native/libmodmenu.so"
if [[ ! -f "${OUT}" ]]; then
    echo "build finished without producing libmodmenu.so" >&2
    exit 1
fi
echo "built: ${OUT}"
