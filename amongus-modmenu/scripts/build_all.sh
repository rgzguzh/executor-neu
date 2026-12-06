#!/usr/bin/env bash
# Native build + APK patch + sign + verify, end to end.
#   build_all.sh --apkm FILE.apkm --build-tools DIR [--out FILE.apkm]
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
APKM=""
BUILD_TOOLS="${ANDROID_BUILD_TOOLS:-}"
OUT="${ROOT}/build/amongus-modmenu.apkm"

while [[ $# -gt 0 ]]; do
    case "$1" in
        --apkm) APKM="$2"; shift 2 ;;
        --build-tools) BUILD_TOOLS="$2"; shift 2 ;;
        --out) OUT="$2"; shift 2 ;;
        *) echo "unknown argument: $1" >&2; exit 2 ;;
    esac
done

[[ -n "${APKM}" ]] || { echo "--apkm is required" >&2; exit 2; }
[[ -n "${BUILD_TOOLS}" ]] || { echo "--build-tools is required (or set ANDROID_BUILD_TOOLS)" >&2; exit 2; }
[[ -x "${BUILD_TOOLS}/zipalign" ]] || { echo "zipalign not found in ${BUILD_TOOLS}" >&2; exit 2; }

"${ROOT}/scripts/make_keystore.sh"
"${ROOT}/scripts/build_native.sh"

python3 "${ROOT}/scripts/patch_apk.py" \
    "${APKM}" \
    --so "${ROOT}/build/native/libmodmenu.so" \
    --ks "${ROOT}/keys/modmenu.jks" \
    --build-tools "${BUILD_TOOLS}" \
    --out "${OUT}"

sha256sum "${OUT}"
