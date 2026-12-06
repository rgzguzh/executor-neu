#!/usr/bin/env bash
# Reproduces the IL2CPP dump this mod targets.
#   dump_il2cpp.sh BUNDLE.apkm [OUT_DIR]
# Leaves OUT_DIR/dump.cs, OUT_DIR/script.json and prints the metadata version
# plus the registration addresses. Needs dotnet 6+ (7/8/9/10 all work).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUNDLE="${1:?usage: dump_il2cpp.sh BUNDLE.apkm [OUT_DIR]}"
OUT="${2:-${ROOT}/build/dump}"
SPLIT="split_config.arm64_v8a.apk"
WORK="$(mktemp -d)"
trap 'rm -rf "${WORK}"' EXIT

command -v dotnet >/dev/null || { echo "dotnet is required" >&2; exit 1; }

DUMPER_VERSION="v6.7.46"
DUMPER_DIR="${WORK}/il2cppdumper"
mkdir -p "${DUMPER_DIR}" "${OUT}"

echo "[*] fetching Il2CppDumper ${DUMPER_VERSION}"
curl -fsSL -o "${WORK}/dumper.zip" \
    "https://github.com/Perfare/Il2CppDumper/releases/download/${DUMPER_VERSION}/Il2CppDumper-net7-${DUMPER_VERSION}.zip"
unzip -q -o "${WORK}/dumper.zip" -d "${DUMPER_DIR}"

echo "[*] extracting metadata and libil2cpp.so"
unzip -q -o "${BUNDLE}" "${SPLIT}" -d "${WORK}"
unzip -q -o "${WORK}/${SPLIT}" "lib/arm64-v8a/libil2cpp.so" -d "${WORK}"
BASE=$(unzip -l "${BUNDLE}" | awk '/ base\.apk$/ {print $4}' | head -1)
if [[ -z "${BASE}" ]]; then
    echo "${SPLIT} bundle must contain base.apk" >&2
    exit 1
fi
unzip -q -o "${WORK}/${BASE}" \
    "assets/bin/Data/Managed/Metadata/global-metadata.dat" -d "${WORK}"

python3 - "${WORK}/assets/bin/Data/Managed/Metadata/global-metadata.dat" <<'PY'
import struct, sys
data = open(sys.argv[1], "rb").read()
magic, version = struct.unpack_from("<Ii", data, 0)
print(f"[*] global-metadata.dat: {len(data)} bytes, magic {magic:#x}, version {version}")
PY

echo "[*] dumping (Il2CppDumper writes into the current directory)"
(
    cd "${OUT}"
    DOTNET_ROLL_FORWARD=Major dotnet "${DUMPER_DIR}/Il2CppDumper.dll" \
        "${WORK}/lib/arm64-v8a/libil2cpp.so" \
        "${WORK}/assets/bin/Data/Managed/Metadata/global-metadata.dat" \
        dump < /dev/null 2>&1 | grep -E "Metadata Version|CodeRegistration|MetadataRegistration|Done|ERROR" || true
)

echo "[*] output: ${OUT}/dump.cs"
