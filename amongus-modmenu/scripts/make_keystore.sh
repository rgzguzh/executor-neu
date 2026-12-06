#!/usr/bin/env bash
# Creates the local signing key used for every re-signed split.
# A patched build cannot carry Innersloth's signature, so a fresh key is
# required and the stock install must be removed before the modded one.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
KS="${ROOT}/keys/modmenu.jks"
ALIAS="modmenu"
PASS="modmenu"

if [[ -f "${KS}" ]]; then
    echo "keystore already present: ${KS}"
    exit 0
fi

mkdir -p "${ROOT}/keys"
keytool -genkeypair \
    -keystore "${KS}" \
    -alias "${ALIAS}" \
    -keyalg RSA -keysize 2048 -validity 10000 \
    -storepass "${PASS}" -keypass "${PASS}" \
    -dname "CN=Among Us Mod Menu, O=local, C=US"

echo "created ${KS} (alias ${ALIAS}, password ${PASS})"
