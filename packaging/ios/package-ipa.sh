#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Bundles installed Krita iPadOS build artifacts (krita.app + share/ resources)
# into a self-contained iPadOS .app bundle and packages an unsigned/ad-hoc signed .ipa
# ready for AltStore / SideStore / Sideloadly / Xcode re-signing or Simulator launch.
#
# Usage:
#   ./packaging/ios/package-ipa.sh <KRITA_INSTALL_PREFIX> <OUTPUT_DIR> [IPA_BASENAME]

set -euo pipefail

INSTALL_PREFIX="${1:?Usage: package-ipa.sh <KRITA_INSTALL_PREFIX> <OUTPUT_DIR> [IPA_BASENAME]}"
OUTPUT_DIR="${2:?Usage: package-ipa.sh <KRITA_INSTALL_PREFIX> <OUTPUT_DIR> [IPA_BASENAME]}"
IPA_BASENAME="${3:-Krita-iPadOS-arm64}"

APP_SRC="${INSTALL_PREFIX}/bin/krita.app"
if [[ ! -d "${APP_SRC}" ]]; then
    echo "ERROR: Expected app bundle not found at ${APP_SRC}" >&2
    exit 1
fi

mkdir -p "${OUTPUT_DIR}"
STAGE_DIR="$(mktemp -d "${OUTPUT_DIR}/.ipa_stage.XXXXXX")"
trap 'rm -rf "${STAGE_DIR}"' EXIT

PAYLOAD_DIR="${STAGE_DIR}/Payload"
APP_BUNDLE="${PAYLOAD_DIR}/Krita.app"
mkdir -p "${PAYLOAD_DIR}"

echo "==> Copying ${APP_SRC} -> ${APP_BUNDLE}"
cp -R "${APP_SRC}" "${APP_BUNDLE}"

# Verify no non-system dynamic libraries (@rpath / build-host dylibs) leaked into the static iOS binary
if command -v otool >/dev/null 2>&1; then
    echo "==> Verifying dynamic library dependencies of Krita.app/krita..."
    NON_SYS_DYLIBS="$(otool -L "${APP_BUNDLE}/krita" | tail -n +2 | awk '{print $1}' | grep -vE '^(/System/Library/|/usr/lib/)' || true)"
    if [[ -n "${NON_SYS_DYLIBS}" ]]; then
        echo "ERROR: Krita binary links against non-system dynamic libraries that are not bundled in Krita.app:" >&2
        echo "${NON_SYS_DYLIBS}" >&2
        exit 1
    fi
fi

# Bundle Krita runtime assets (brushes, ICC color profiles, shaders, presets, actions, fonts.conf, locales)
if [[ -d "${INSTALL_PREFIX}/share" ]]; then
    echo "==> Embedding share/ resources into Krita.app/share/"
    mkdir -p "${APP_BUNDLE}/share"
    rsync -a --exclude='doc' --exclude='man' --exclude='metainfo' --exclude='applications' \
        "${INSTALL_PREFIX}/share/" "${APP_BUNDLE}/share/"
fi

# Ensure fonts.conf exists inside Krita.app/share/etc/fonts/fonts.conf
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
if [[ ! -f "${APP_BUNDLE}/share/etc/fonts/fonts.conf" ]]; then
    mkdir -p "${APP_BUNDLE}/share/etc/fonts"
    cp "${SCRIPT_DIR}/../../krita/data/ios/fonts.conf" "${APP_BUNDLE}/share/etc/fonts/fonts.conf"
fi

# Apply ad-hoc signature (with increased-memory-limit entitlement preserved for SideStore / AltStore re-signing)
ENTITLEMENTS_PLIST="${SCRIPT_DIR}/Entitlements.plist"
if command -v codesign >/dev/null 2>&1; then
    echo "==> Applying ad-hoc signature + entitlements to Krita.app..."
    if [[ -f "${ENTITLEMENTS_PLIST}" ]]; then
        codesign --force --deep --entitlements "${ENTITLEMENTS_PLIST}" --sign - "${APP_BUNDLE}"
    else
        codesign --force --deep --sign - "${APP_BUNDLE}"
    fi
fi

# Export clean Krita.app copy for Simulator or Xcode inspection
rm -rf "${OUTPUT_DIR}/${IPA_BASENAME}.app"
cp -R "${APP_BUNDLE}" "${OUTPUT_DIR}/${IPA_BASENAME}.app"

# Package .ipa archive (ZIP containing Payload/Krita.app)
IPA_PATH="${OUTPUT_DIR}/${IPA_BASENAME}.ipa"
rm -f "${IPA_PATH}"
echo "==> Creating ${IPA_PATH}..."
(
    cd "${STAGE_DIR}"
    ditto -c -k --sequesterRsrc --keepParent "Payload" "${IPA_PATH}"
)

echo "==> Packaged iPadOS artifacts:"
ls -lh "${IPA_PATH}"
