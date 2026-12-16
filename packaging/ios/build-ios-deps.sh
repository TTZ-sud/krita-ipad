#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Cross-compiles Krita 6's required 3rd-party C/C++ libraries and KDE Frameworks 6 (KF6)
# as static archives for iPadOS / iOS (arm64 device or arm64 simulator).
#
# Required environment variables:
#   QT_IOS_PREFIX          - Path to Qt 6 iOS kit (e.g. /path/to/Qt/6.8.3/ios)
#   QT_HOST_PATH           - Path to matching Qt 6 macOS desktop kit (e.g. /path/to/Qt/6.8.3/macos)
# Optional environment variables:
#   IOS_PLATFORM           - OS64 (default, physical iPad) or SIMULATORARM64 (iPad Simulator)
#   IOS_DEPLOYMENT_TARGET  - Minimum iPadOS version (default: 16.0)
#   KRITA_IOS_DEPS_PREFIX  - Install prefix for iOS static deps (default: $PWD/_ios_deps/$IOS_PLATFORM)
#   KRITA_HOST_DEPS_PREFIX - Install prefix for macOS host KF6 tools (default: $PWD/_ios_deps/host)
#   BUILD_JOBS             - Parallel build jobs (default: sysctl -n hw.ncpu)

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
KRITA_SRC_DIR="$(cd "${SCRIPT_DIR}/../.." && pwd)"
TOOLCHAIN_FILE="${SCRIPT_DIR}/ios.toolchain.cmake"
PATCHES_DIR="${SCRIPT_DIR}/patches"

: "${IOS_PLATFORM:=OS64}"
: "${IOS_DEPLOYMENT_TARGET:=16.0}"
: "${KRITA_IOS_DEPS_PREFIX:=${KRITA_SRC_DIR}/_ios_deps/${IOS_PLATFORM}}"
: "${KRITA_HOST_DEPS_PREFIX:=${KRITA_SRC_DIR}/_ios_deps/host}"
: "${DEPS_BUILD_ROOT:=${KRITA_SRC_DIR}/_ios_deps_build/${IOS_PLATFORM}}"
: "${DEPS_DOWNLOAD_DIR:=${KRITA_SRC_DIR}/_ios_deps_downloads}"
: "${BUILD_JOBS:=$(sysctl -n hw.ncpu)}"

if [[ -z "${QT_IOS_PREFIX:-}" || -z "${QT_HOST_PATH:-}" ]]; then
    echo "ERROR: QT_IOS_PREFIX and QT_HOST_PATH must be set." >&2
    exit 1
fi

export IOS_PLATFORM IOS_DEPLOYMENT_TARGET KRITA_IOS_DEPS_PREFIX QT_IOS_PREFIX QT_HOST_PATH

mkdir -p "${KRITA_IOS_DEPS_PREFIX}/.stamps" \
         "${KRITA_HOST_DEPS_PREFIX}/.stamps" \
         "${DEPS_BUILD_ROOT}" \
         "${DEPS_DOWNLOAD_DIR}"

if [[ "${IOS_PLATFORM}" == "OS64" ]]; then
    IOS_SDK_NAME="iphoneos"
    MIN_VERSION_FLAG="-miphoneos-version-min=${IOS_DEPLOYMENT_TARGET}"
elif [[ "${IOS_PLATFORM}" == "SIMULATORARM64" ]]; then
    IOS_SDK_NAME="iphonesimulator"
    MIN_VERSION_FLAG="-mios-simulator-version-min=${IOS_DEPLOYMENT_TARGET}"
else
    IOS_SDK_NAME="iphonesimulator"
    MIN_VERSION_FLAG="-mios-simulator-version-min=${IOS_DEPLOYMENT_TARGET}"
fi

IOS_SDK_PATH="$(xcrun --sdk "${IOS_SDK_NAME}" --show-sdk-path)"
IOS_CC="$(xcrun --sdk "${IOS_SDK_NAME}" --find clang)"
IOS_CXX="$(xcrun --sdk "${IOS_SDK_NAME}" --find clang++)"
IOS_AR="$(xcrun --sdk "${IOS_SDK_NAME}" --find ar)"
IOS_RANLIB="$(xcrun --sdk "${IOS_SDK_NAME}" --find ranlib)"

COMMON_CMAKE_IOS_ARGS=(
    -GNinja
    "-DCMAKE_TOOLCHAIN_FILE=${TOOLCHAIN_FILE}"
    "-DKRITA_IOS_PLATFORM=${IOS_PLATFORM}"
    "-DCMAKE_OSX_DEPLOYMENT_TARGET=${IOS_DEPLOYMENT_TARGET}"
    "-DCMAKE_INSTALL_PREFIX=${KRITA_IOS_DEPS_PREFIX}"
    "-DCMAKE_BUILD_TYPE=Release"
    "-DBUILD_SHARED_LIBS=OFF"
    "-DBUILD_TESTING=OFF"
    "-DQT_HOST_PATH=${QT_HOST_PATH}"
)

fetch_tarball() {
    local url="$1"
    local archive="${DEPS_DOWNLOAD_DIR}/$(basename "${url}")"
    if [[ ! -f "${archive}" ]]; then
        echo "  -> Downloading ${url}" >&2
        curl -fsSL --retry 3 "${url}" -o "${archive}.tmp"
        mv "${archive}.tmp" "${archive}"
    fi
    echo "${archive}"
}

is_built() {
    [[ -f "${KRITA_IOS_DEPS_PREFIX}/.stamps/$1.done" ]]
}

mark_built() {
    touch "${KRITA_IOS_DEPS_PREFIX}/.stamps/$1.done"
}

is_host_built() {
    [[ -f "${KRITA_HOST_DEPS_PREFIX}/.stamps/$1.done" ]]
}

mark_host_built() {
    touch "${KRITA_HOST_DEPS_PREFIX}/.stamps/$1.done"
}

KF6_VER_SHORT="6.8"
KF6_VER="6.8.0"
KF6_BASE_URL="https://download.kde.org/stable/frameworks/${KF6_VER_SHORT}"

echo "=================================================================="
echo " Building Krita iPadOS Dependencies (${IOS_PLATFORM}, SDK=${IOS_SDK_NAME})"
echo " Prefix: ${KRITA_IOS_DEPS_PREFIX}"
echo "=================================================================="

# ------------------------------------------------------------------------------
# 1. Extra CMake Modules (ECM) - shared between host & iOS prefixes
# ------------------------------------------------------------------------------
if ! is_built "ecm"; then
    echo "[1/22] Building extra-cmake-modules ${KF6_VER}..."
    arc="$(fetch_tarball "${KF6_BASE_URL}/extra-cmake-modules-${KF6_VER}.tar.xz")"
    rm -rf "${DEPS_BUILD_ROOT}/ecm" && mkdir -p "${DEPS_BUILD_ROOT}/ecm/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/ecm/src"
    cmake -GNinja -S "${DEPS_BUILD_ROOT}/ecm/src" -B "${DEPS_BUILD_ROOT}/ecm/bld_host" \
        -DCMAKE_INSTALL_PREFIX="${KRITA_HOST_DEPS_PREFIX}" \
        -DBUILD_TESTING=OFF -DBUILD_HTML_DOCS=OFF -DBUILD_MAN_DOCS=OFF -DBUILD_QTHELP_DOCS=OFF
    cmake --build "${DEPS_BUILD_ROOT}/ecm/bld_host" --target install
    cmake -GNinja -S "${DEPS_BUILD_ROOT}/ecm/src" -B "${DEPS_BUILD_ROOT}/ecm/bld_ios" \
        -DCMAKE_INSTALL_PREFIX="${KRITA_IOS_DEPS_PREFIX}" \
        -DBUILD_TESTING=OFF -DBUILD_HTML_DOCS=OFF -DBUILD_MAN_DOCS=OFF -DBUILD_QTHELP_DOCS=OFF
    cmake --build "${DEPS_BUILD_ROOT}/ecm/bld_ios" --target install
    mark_host_built "ecm"
    mark_built "ecm"
fi

# ------------------------------------------------------------------------------
# 2. Host macOS KF6 code generators (kconfig_compiler_kf6 & desktoptojson)
# ------------------------------------------------------------------------------
for host_kf in kconfig kcoreaddons; do
    if ! is_host_built "${host_kf}"; then
        echo "[2/22] Building macOS host tooling for ${host_kf} ${KF6_VER}..."
        arc="$(fetch_tarball "${KF6_BASE_URL}/${host_kf}-${KF6_VER}.tar.xz")"
        rm -rf "${DEPS_BUILD_ROOT}/host_${host_kf}" && mkdir -p "${DEPS_BUILD_ROOT}/host_${host_kf}/src"
        tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/host_${host_kf}/src"
        cmake -GNinja -S "${DEPS_BUILD_ROOT}/host_${host_kf}/src" -B "${DEPS_BUILD_ROOT}/host_${host_kf}/bld" \
            -DCMAKE_INSTALL_PREFIX="${KRITA_HOST_DEPS_PREFIX}" \
            -DCMAKE_PREFIX_PATH="${KRITA_HOST_DEPS_PREFIX};${QT_HOST_PATH}" \
            -DCMAKE_BUILD_TYPE=Release \
            -DBUILD_TESTING=OFF \
            -DKCONFIG_USE_DBUS=OFF \
            -DKCONFIG_USE_QML=OFF \
            -DKCOREADDONS_USE_QML=OFF
        cmake --build "${DEPS_BUILD_ROOT}/host_${host_kf}/bld" -j "${BUILD_JOBS}" --target install
        mark_host_built "${host_kf}"
    fi
done

# ------------------------------------------------------------------------------
# 3. Boost headers (Krita uses header-only Boost::boost)
# ------------------------------------------------------------------------------
if ! is_built "boost"; then
    echo "[3/22] Installing Boost 1.86.0 headers & CMake config..."
    if [[ -d "/opt/homebrew/opt/boost/include/boost" && -d "/opt/homebrew/opt/boost/lib/cmake" ]]; then
        mkdir -p "${KRITA_IOS_DEPS_PREFIX}/include" "${KRITA_IOS_DEPS_PREFIX}/lib/cmake"
        cp -R "/opt/homebrew/opt/boost/include/boost" "${KRITA_IOS_DEPS_PREFIX}/include/"
        cp -R /opt/homebrew/opt/boost/lib/cmake/Boost* "${KRITA_IOS_DEPS_PREFIX}/lib/cmake/"
        cp -R /opt/homebrew/opt/boost/lib/cmake/boost_headers* "${KRITA_IOS_DEPS_PREFIX}/lib/cmake/"
    else
        arc="$(fetch_tarball "https://archives.boost.io/release/1.86.0/source/boost_1_86_0.tar.bz2")"
        rm -rf "${DEPS_BUILD_ROOT}/boost" && mkdir -p "${DEPS_BUILD_ROOT}/boost/src"
        tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/boost/src"
        mkdir -p "${KRITA_IOS_DEPS_PREFIX}/include"
        cp -R "${DEPS_BUILD_ROOT}/boost/src/boost" "${KRITA_IOS_DEPS_PREFIX}/include/"
    fi
    mark_built "boost"
fi

# ------------------------------------------------------------------------------
# 4. Header-only math & functional libraries: Eigen3, xsimd, immer, zug, lager
# ------------------------------------------------------------------------------
if ! is_built "eigen3"; then
    echo "[4/22] Installing Eigen 3.4.0..."
    arc="$(fetch_tarball "https://gitlab.com/libeigen/eigen/-/archive/3.4.0/eigen-3.4.0.tar.bz2")"
    rm -rf "${DEPS_BUILD_ROOT}/eigen3" && mkdir -p "${DEPS_BUILD_ROOT}/eigen3/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/eigen3/src"
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/eigen3/src" -B "${DEPS_BUILD_ROOT}/eigen3/bld" \
        -DEIGEN_BUILD_DOC=OFF -DBUILD_TESTING=OFF -DEIGEN_BUILD_PKGCONFIG=OFF
    cmake --build "${DEPS_BUILD_ROOT}/eigen3/bld" --target install
    mark_built "eigen3"
fi

if ! is_built "xsimd"; then
    echo "[5/22] Installing xsimd 14.1.0..."
    arc="$(fetch_tarball "https://github.com/xtensor-stack/xsimd/archive/refs/tags/14.1.0.tar.gz")"
    rm -rf "${DEPS_BUILD_ROOT}/xsimd" && mkdir -p "${DEPS_BUILD_ROOT}/xsimd/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/xsimd/src"
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/xsimd/src" -B "${DEPS_BUILD_ROOT}/xsimd/bld"
    cmake --build "${DEPS_BUILD_ROOT}/xsimd/bld" --target install
    mark_built "xsimd"
fi

if ! is_built "immer"; then
    echo "[6/22] Installing immer v0.9.1..."
    arc="$(fetch_tarball "https://github.com/arximboldi/immer/archive/refs/tags/v0.9.1.tar.gz")"
    rm -rf "${DEPS_BUILD_ROOT}/immer" && mkdir -p "${DEPS_BUILD_ROOT}/immer/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/immer/src"
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/immer/src" -B "${DEPS_BUILD_ROOT}/immer/bld" \
        -Dimmer_BUILD_TESTS=OFF -Dimmer_BUILD_EXAMPLES=OFF -Dimmer_BUILD_DOCS=OFF -Dimmer_BUILD_EXTRAS=OFF
    cmake --build "${DEPS_BUILD_ROOT}/immer/bld" --target install
    mark_built "immer"
fi

if ! is_built "zug"; then
    echo "[7/22] Installing zug v0.1.2..."
    arc="$(fetch_tarball "https://github.com/arximboldi/zug/archive/refs/tags/v0.1.2.tar.gz")"
    rm -rf "${DEPS_BUILD_ROOT}/zug" && mkdir -p "${DEPS_BUILD_ROOT}/zug/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/zug/src"
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/zug/src" -B "${DEPS_BUILD_ROOT}/zug/bld" \
        -Dzug_BUILD_TESTS=OFF -Dzug_BUILD_EXAMPLES=OFF
    cmake --build "${DEPS_BUILD_ROOT}/zug/bld" --target install
    mark_built "zug"
fi

if ! is_built "lager"; then
    echo "[8/22] Installing Krita lager (with Clang patches)..."
    rm -rf "${DEPS_BUILD_ROOT}/lager" && mkdir -p "${DEPS_BUILD_ROOT}/lager"
    git clone https://github.com/dimula73/lager.git "${DEPS_BUILD_ROOT}/lager/src"
    pushd "${DEPS_BUILD_ROOT}/lager/src" >/dev/null
    git checkout 0b6ab3e0e880bc36be5da4984d768fde03b7cf19
    for p in "${PATCHES_DIR}/lager/"*.patch; do
        [[ -f "${p}" ]] && patch -p1 < "${p}"
    done
    popd >/dev/null
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/lager/src" -B "${DEPS_BUILD_ROOT}/lager/bld" \
        -Dlager_BUILD_DEBUGGER_EXAMPLES=OFF -Dlager_BUILD_TESTS=OFF -Dlager_BUILD_EXAMPLES=OFF -Dlager_BUILD_DOCS=OFF
    cmake --build "${DEPS_BUILD_ROOT}/lager/bld" --target install
    mark_built "lager"
fi

# ------------------------------------------------------------------------------
# 5. Core compiled static C/C++ libraries
# ------------------------------------------------------------------------------
if ! is_built "expat"; then
    echo "[9/22] Building expat 2.6.4..."
    arc="$(fetch_tarball "https://github.com/libexpat/libexpat/releases/download/R_2_6_4/expat-2.6.4.tar.xz")"
    rm -rf "${DEPS_BUILD_ROOT}/expat" && mkdir -p "${DEPS_BUILD_ROOT}/expat/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/expat/src"
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/expat/src" -B "${DEPS_BUILD_ROOT}/expat/bld" \
        -DEXPAT_SHARED_LIBS=OFF -DEXPAT_BUILD_TOOLS=OFF -DEXPAT_BUILD_EXAMPLES=OFF -DEXPAT_BUILD_TESTS=OFF -DEXPAT_BUILD_DOCS=OFF
    cmake --build "${DEPS_BUILD_ROOT}/expat/bld" -j "${BUILD_JOBS}" --target install
    mark_built "expat"
fi

if ! is_built "libintl-lite"; then
    echo "[10/22] Building libintl-lite (for KI18n on iOS)..."
    rm -rf "${DEPS_BUILD_ROOT}/libintl-lite" && mkdir -p "${DEPS_BUILD_ROOT}/libintl-lite"
    git clone https://github.com/j-jorge/libintl-lite.git "${DEPS_BUILD_ROOT}/libintl-lite/src"
    pushd "${DEPS_BUILD_ROOT}/libintl-lite/src" >/dev/null
    git checkout edbb3064b2ee7ed42ffc5a4b9e0b8c3616d54cbf
    popd >/dev/null
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/libintl-lite/src" -B "${DEPS_BUILD_ROOT}/libintl-lite/bld" \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5
    cmake --build "${DEPS_BUILD_ROOT}/libintl-lite/bld" -j "${BUILD_JOBS}" --target install
    mark_built "libintl-lite"
fi

if [[ -d "${KRITA_IOS_DEPS_PREFIX}/lib/png.framework" ]] || ! is_built "libpng"; then
    echo "[11/22] Building libpng 1.6.44 (ARM64 NEON, static only)..."
    rm -rf "${KRITA_IOS_DEPS_PREFIX}/lib/png.framework"
    arc="$(fetch_tarball "https://downloads.sourceforge.net/project/libpng/libpng16/1.6.44/libpng-1.6.44.tar.xz")"
    rm -rf "${DEPS_BUILD_ROOT}/libpng" && mkdir -p "${DEPS_BUILD_ROOT}/libpng/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/libpng/src"
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/libpng/src" -B "${DEPS_BUILD_ROOT}/libpng/bld" \
        -DPNG_SHARED=OFF -DPNG_FRAMEWORK=OFF -DPNG_STATIC=ON -DPNG_TESTS=OFF -DPNG_TOOLS=OFF -DPNG_ARM_NEON=on
    cmake --build "${DEPS_BUILD_ROOT}/libpng/bld" -j "${BUILD_JOBS}" --target install
    mark_built "libpng"
fi

if ! is_built "libjpeg-turbo"; then
    echo "[12/22] Building libjpeg-turbo 3.0.4..."
    arc="$(fetch_tarball "https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.0.4/libjpeg-turbo-3.0.4.tar.gz")"
    rm -rf "${DEPS_BUILD_ROOT}/jpeg" && mkdir -p "${DEPS_BUILD_ROOT}/jpeg/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/jpeg/src"
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/jpeg/src" -B "${DEPS_BUILD_ROOT}/jpeg/bld" \
        -DENABLE_SHARED=OFF -DENABLE_STATIC=ON -DWITH_TURBOJPEG=ON
    cmake --build "${DEPS_BUILD_ROOT}/jpeg/bld" -j "${BUILD_JOBS}" --target install
    mark_built "libjpeg-turbo"
fi

if ! is_built "lcms2"; then
    echo "[13/22] Building LittleCMS 2.16 (Meson static)..."
    arc="$(fetch_tarball "https://github.com/mm2/Little-CMS/releases/download/lcms2.16/lcms2-2.16.tar.gz")"
    rm -rf "${DEPS_BUILD_ROOT}/lcms2" && mkdir -p "${DEPS_BUILD_ROOT}/lcms2/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/lcms2/src"
    cat > "${DEPS_BUILD_ROOT}/lcms2/ios-cross.ini" <<EOF
[binaries]
c = '${IOS_CC}'
cpp = '${IOS_CXX}'
ar = '${IOS_AR}'
ranlib = '${IOS_RANLIB}'
pkg-config = 'pkg-config'

[built-in options]
c_args = ['-arch', 'arm64', '-isysroot', '${IOS_SDK_PATH}', '${MIN_VERSION_FLAG}', '-fPIC']
c_link_args = ['-arch', 'arm64', '-isysroot', '${IOS_SDK_PATH}', '${MIN_VERSION_FLAG}']

[host_machine]
system = 'darwin'
cpu_family = 'aarch64'
cpu = 'arm64'
endian = 'little'
EOF
    meson setup "${DEPS_BUILD_ROOT}/lcms2/bld" "${DEPS_BUILD_ROOT}/lcms2/src" \
        --cross-file "${DEPS_BUILD_ROOT}/lcms2/ios-cross.ini" \
        --prefix="${KRITA_IOS_DEPS_PREFIX}" \
        --default-library=static \
        --buildtype=release \
        -Dfastfloat=true \
        -Dthreaded=true \
        -Dutils=false
    ninja -C "${DEPS_BUILD_ROOT}/lcms2/bld" -j "${BUILD_JOBS}" install
    mark_built "lcms2"
fi

if ! is_built "freetype_harfbuzz"; then
    echo "[14/22] Building FreeType 2.13.3 + HarfBuzz 9.0.0..."
    ft_arc="$(fetch_tarball "https://downloads.sourceforge.net/project/freetype/freetype2/2.13.3/freetype-2.13.3.tar.xz")"
    hb_arc="$(fetch_tarball "https://github.com/harfbuzz/harfbuzz/releases/download/9.0.0/harfbuzz-9.0.0.tar.xz")"
    rm -rf "${DEPS_BUILD_ROOT}/freetype" "${DEPS_BUILD_ROOT}/harfbuzz"
    mkdir -p "${DEPS_BUILD_ROOT}/freetype/src" "${DEPS_BUILD_ROOT}/harfbuzz/src"
    tar -xf "${ft_arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/freetype/src"
    tar -xf "${hb_arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/harfbuzz/src"

    # Bootstrap FreeType without HarfBuzz
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/freetype/src" -B "${DEPS_BUILD_ROOT}/freetype/bld1" \
        -DFT_DISABLE_BZIP2=ON -DFT_DISABLE_BROTLI=ON -DFT_DISABLE_HARFBUZZ=ON -DFT_REQUIRE_PNG=ON -DFT_REQUIRE_ZLIB=ON
    cmake --build "${DEPS_BUILD_ROOT}/freetype/bld1" -j "${BUILD_JOBS}" --target install

    # Build HarfBuzz with FreeType
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/harfbuzz/src" -B "${DEPS_BUILD_ROOT}/harfbuzz/bld" \
        -DHB_HAVE_FREETYPE=ON -DHB_HAVE_GLIB=OFF -DHB_HAVE_ICU=OFF -DHB_HAVE_CORETEXT=ON \
        -DHB_BUILD_SUBSET=OFF
    cmake --build "${DEPS_BUILD_ROOT}/harfbuzz/bld" -j "${BUILD_JOBS}" --target install

    # Rebuild FreeType with HarfBuzz enabled
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/freetype/src" -B "${DEPS_BUILD_ROOT}/freetype/bld2" \
        -DFT_DISABLE_BZIP2=ON -DFT_DISABLE_BROTLI=ON -DFT_REQUIRE_HARFBUZZ=ON -DFT_REQUIRE_PNG=ON -DFT_REQUIRE_ZLIB=ON
    cmake --build "${DEPS_BUILD_ROOT}/freetype/bld2" -j "${BUILD_JOBS}" --target install
    mark_built "freetype_harfbuzz"
fi

if ! is_built "fontconfig"; then
    echo "[15/22] Building Fontconfig 2.15.0 (Meson static)..."
    arc="$(fetch_tarball "https://www.freedesktop.org/software/fontconfig/release/fontconfig-2.15.0.tar.xz")"
    rm -rf "${DEPS_BUILD_ROOT}/fontconfig" && mkdir -p "${DEPS_BUILD_ROOT}/fontconfig/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/fontconfig/src"
    cat > "${DEPS_BUILD_ROOT}/fontconfig/ios-cross.ini" <<EOF
[binaries]
c = '${IOS_CC}'
cpp = '${IOS_CXX}'
ar = '${IOS_AR}'
ranlib = '${IOS_RANLIB}'
pkg-config = 'pkg-config'

[built-in options]
c_args = ['-arch', 'arm64', '-isysroot', '${IOS_SDK_PATH}', '${MIN_VERSION_FLAG}', '-fPIC', '-I${KRITA_IOS_DEPS_PREFIX}/include']
c_link_args = ['-arch', 'arm64', '-isysroot', '${IOS_SDK_PATH}', '${MIN_VERSION_FLAG}', '-L${KRITA_IOS_DEPS_PREFIX}/lib']

[host_machine]
system = 'darwin'
cpu_family = 'aarch64'
cpu = 'arm64'
endian = 'little'
EOF
    PKG_CONFIG_PATH="${KRITA_IOS_DEPS_PREFIX}/lib/pkgconfig" \
    meson setup "${DEPS_BUILD_ROOT}/fontconfig/bld" "${DEPS_BUILD_ROOT}/fontconfig/src" \
        --cross-file "${DEPS_BUILD_ROOT}/fontconfig/ios-cross.ini" \
        --prefix="${KRITA_IOS_DEPS_PREFIX}" \
        --default-library=static \
        --buildtype=release \
        -Ddoc=disabled \
        -Dtests=disabled \
        -Dtools=disabled \
        -Dnls=disabled \
        -Dcache-build=disabled
    ninja -C "${DEPS_BUILD_ROOT}/fontconfig/bld" -j "${BUILD_JOBS}" install
    mark_built "fontconfig"
fi

if ! is_built "libunibreak"; then
    echo "[16/22] Building libunibreak 7.0 (with Krita CMake patches)..."
    arc="$(fetch_tarball "https://github.com/adah1972/libunibreak/releases/download/libunibreak_7_0/libunibreak-7.0.tar.gz")"
    rm -rf "${DEPS_BUILD_ROOT}/unibreak" && mkdir -p "${DEPS_BUILD_ROOT}/unibreak/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/unibreak/src"
    pushd "${DEPS_BUILD_ROOT}/unibreak/src" >/dev/null
    for p in "${PATCHES_DIR}/unibreak/"*.patch; do
        [[ -f "${p}" ]] && patch -p1 < "${p}"
    done
    popd >/dev/null
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/unibreak/src" -B "${DEPS_BUILD_ROOT}/unibreak/bld" \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5
    cmake --build "${DEPS_BUILD_ROOT}/unibreak/bld" -j "${BUILD_JOBS}" --target install
    mark_built "libunibreak"
fi

if ! is_built "fribidi"; then
    echo "[16b/28] Building FriBidi 1.0.16 (Meson static for libraqm text layout)..."
    arc="$(fetch_tarball "https://github.com/fribidi/fribidi/releases/download/v1.0.16/fribidi-1.0.16.tar.xz")"
    rm -rf "${DEPS_BUILD_ROOT}/fribidi" && mkdir -p "${DEPS_BUILD_ROOT}/fribidi/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/fribidi/src"
    cat > "${DEPS_BUILD_ROOT}/fribidi/ios-cross.ini" <<EOF
[binaries]
c = '${IOS_CC}'
cpp = '${IOS_CXX}'
ar = '${IOS_AR}'
ranlib = '${IOS_RANLIB}'
pkg-config = 'pkg-config'

[built-in options]
c_args = ['-arch', 'arm64', '-isysroot', '${IOS_SDK_PATH}', '${MIN_VERSION_FLAG}', '-fPIC']
c_link_args = ['-arch', 'arm64', '-isysroot', '${IOS_SDK_PATH}', '${MIN_VERSION_FLAG}']

[host_machine]
system = 'darwin'
cpu_family = 'aarch64'
cpu = 'arm64'
endian = 'little'
EOF
    meson setup "${DEPS_BUILD_ROOT}/fribidi/bld" "${DEPS_BUILD_ROOT}/fribidi/src" \
        --cross-file "${DEPS_BUILD_ROOT}/fribidi/ios-cross.ini" \
        --prefix="${KRITA_IOS_DEPS_PREFIX}" \
        --default-library=static \
        --buildtype=release \
        -Ddocs=false \
        -Dbin=false \
        -Dtests=false
    ninja -C "${DEPS_BUILD_ROOT}/fribidi/bld" -j "${BUILD_JOBS}" install
    mark_built "fribidi"
fi

if ! is_built "exiv2"; then
    echo "[17/22] Building Exiv2 0.28.8..."
    arc="$(fetch_tarball "https://github.com/Exiv2/exiv2/archive/refs/tags/v0.28.8.tar.gz")"
    rm -rf "${DEPS_BUILD_ROOT}/exiv2" && mkdir -p "${DEPS_BUILD_ROOT}/exiv2/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/exiv2/src"
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/exiv2/src" -B "${DEPS_BUILD_ROOT}/exiv2/bld" \
        -DCMAKE_CXX_STANDARD=14 \
        -DCMAKE_CXX_FLAGS="-Wno-deprecated" \
        -DEXIV2_BUILD_SAMPLES=OFF \
        -DEXIV2_BUILD_EXIV2_COMMAND=OFF \
        -DEXIV2_BUILD_UNIT_TESTS=OFF \
        -DEXIV2_BUILD_FUZZ_TESTS=OFF \
        -DEXIV2_ENABLE_NLS=OFF \
        -DEXIV2_ENABLE_INIH=OFF \
        -DEXIV2_ENABLE_BROTLI=OFF \
        -DEXIV2_ENABLE_PNG=ON \
        -DEXIV2_ENABLE_BMFF=ON
    cmake --build "${DEPS_BUILD_ROOT}/exiv2/bld" -j "${BUILD_JOBS}" --target install
    mark_built "exiv2"
fi

if ! is_built "quazip"; then
    echo "[18/22] Building QuaZip 1.4 (Qt 6)..."
    arc="$(fetch_tarball "https://github.com/stachenov/quazip/archive/refs/tags/v1.4.tar.gz")"
    rm -rf "${DEPS_BUILD_ROOT}/quazip" && mkdir -p "${DEPS_BUILD_ROOT}/quazip/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/quazip/src"
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/quazip/src" -B "${DEPS_BUILD_ROOT}/quazip/bld" \
        -DQUAZIP_QT_MAJOR_VERSION=6 \
        -DQUAZIP_BZIP2=OFF \
        -DQUAZIP_ENABLE_TESTS=OFF
    cmake --build "${DEPS_BUILD_ROOT}/quazip/bld" -j "${BUILD_JOBS}" --target install
    mark_built "quazip"
fi

if ! is_built "webp"; then
    echo "[19/28] Building libwebp 1.4.0..."
    arc="$(fetch_tarball "https://storage.googleapis.com/downloads.webmproject.org/releases/webp/libwebp-1.4.0.tar.gz")"
    rm -rf "${DEPS_BUILD_ROOT}/webp" && mkdir -p "${DEPS_BUILD_ROOT}/webp/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/webp/src"
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/webp/src" -B "${DEPS_BUILD_ROOT}/webp/bld" \
        -DWEBP_BUILD_ANIM_UTILS=OFF -DWEBP_BUILD_CWEBP=OFF -DWEBP_BUILD_DWEBP=OFF \
        -DWEBP_BUILD_GIF2WEBP=OFF -DWEBP_BUILD_IMG2WEBP=OFF -DWEBP_BUILD_VWEBP=OFF \
        -DWEBP_BUILD_WEBPINFO=OFF -DWEBP_BUILD_WEBPMUX=OFF -DWEBP_BUILD_EXTRAS=OFF \
        -DWEBP_BUILD_LIBWEBPMUX=ON
    cmake --build "${DEPS_BUILD_ROOT}/webp/bld" -j "${BUILD_JOBS}" --target install
    mark_built "webp"
fi

if ! is_built "imath"; then
    echo "[20/28] Building Imath 3.2.2 (float16 / HDR math)..."
    arc="$(fetch_tarball "https://github.com/AcademySoftwareFoundation/Imath/releases/download/v3.2.2/Imath-3.2.2.tar.gz")"
    rm -rf "${DEPS_BUILD_ROOT}/imath" && mkdir -p "${DEPS_BUILD_ROOT}/imath/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/imath/src"
    pushd "${DEPS_BUILD_ROOT}/imath/src" >/dev/null
    for p in "${PATCHES_DIR}/imath/"*.patch; do
        [[ -f "${p}" ]] && patch -p1 < "${p}"
    done
    popd >/dev/null
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/imath/src" -B "${DEPS_BUILD_ROOT}/imath/bld" \
        -DBUILD_WEBSITE=OFF -DPYTHON=OFF
    cmake --build "${DEPS_BUILD_ROOT}/imath/bld" -j "${BUILD_JOBS}" --target install
    mark_built "imath"
fi

if ! is_built "openexr"; then
    echo "[21/28] Building OpenEXR 3.3.2 (16/32-bit HDR float painting & EXR support)..."
    arc="$(fetch_tarball "https://github.com/AcademySoftwareFoundation/openexr/releases/download/v3.3.2/openexr-3.3.2.tar.gz")"
    rm -rf "${DEPS_BUILD_ROOT}/openexr" && mkdir -p "${DEPS_BUILD_ROOT}/openexr/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/openexr/src"
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/openexr/src" -B "${DEPS_BUILD_ROOT}/openexr/bld" \
        -DNAMESPACE_VERSIONING=OFF \
        -DOPENEXR_FORCE_INTERNAL_DEFLATE=ON \
        -DOPENEXR_INSTALL_TOOLS=OFF \
        -DOPENEXR_BUILD_TOOLS=OFF \
        -DOPENEXR_INSTALL_EXAMPLES=OFF
    cmake --build "${DEPS_BUILD_ROOT}/openexr/bld" -j "${BUILD_JOBS}" --target install
    mark_built "openexr"
fi

if ! is_built "gsl"; then
    echo "[22/28] Building GNU Scientific Library (GSL for Transform Tool & Shaped Gradients)..."
    arc="$(fetch_tarball "https://github.com/ampl/gsl/archive/fb0cfbc82b5e9e4d22444efce9241924f4aefb83.tar.gz")"
    rm -rf "${DEPS_BUILD_ROOT}/gsl" && mkdir -p "${DEPS_BUILD_ROOT}/gsl/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/gsl/src"
    pushd "${DEPS_BUILD_ROOT}/gsl/src" >/dev/null
    for p in "${PATCHES_DIR}/gsl/"*.patch; do
        [[ -f "${p}" ]] && patch -p1 < "${p}"
    done
    popd >/dev/null
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/gsl/src" -B "${DEPS_BUILD_ROOT}/gsl/bld" \
        -DNO_AMPL_BINDINGS=ON -DGSL_DISABLE_TESTS=ON -DRUN_RESULT=0 -DCMAKE_POLICY_VERSION_MINIMUM=3.5
    cmake --build "${DEPS_BUILD_ROOT}/gsl/bld" -j "${BUILD_JOBS}" --target install
    mark_built "gsl"
fi

if ! is_built "fftw3"; then
    echo "[23/28] Building FFTW 3.3.10 (fast FFT convolution operators)..."
    arc="$(fetch_tarball "https://fftw.org/fftw-3.3.10.tar.gz")"
    rm -rf "${DEPS_BUILD_ROOT}/fftw3" && mkdir -p "${DEPS_BUILD_ROOT}/fftw3/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/fftw3/src"
    pushd "${DEPS_BUILD_ROOT}/fftw3/src" >/dev/null
    for p in "${PATCHES_DIR}/fftw3/"*.patch; do
        [[ -f "${p}" ]] && patch -p1 < "${p}"
    done
    popd >/dev/null
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/fftw3/src" -B "${DEPS_BUILD_ROOT}/fftw3/bld" \
        -DENABLE_THREADS=ON -DBUILD_TESTS=OFF -DCMAKE_POLICY_VERSION_MINIMUM=3.5
    cmake --build "${DEPS_BUILD_ROOT}/fftw3/bld" -j "${BUILD_JOBS}" --target install
    mark_built "fftw3"
fi

if ! is_built "json-c"; then
    echo "[24/28] Building json-c 0.18..."
    arc="$(fetch_tarball "https://github.com/json-c/json-c/archive/refs/tags/json-c-0.18-20240915.tar.gz")"
    rm -rf "${DEPS_BUILD_ROOT}/json-c" && mkdir -p "${DEPS_BUILD_ROOT}/json-c/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/json-c/src"
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/json-c/src" -B "${DEPS_BUILD_ROOT}/json-c/bld" \
        -DBUILD_STATIC_LIBS=ON -DBUILD_SHARED_LIBS=OFF -DDISABLE_WERROR=ON -DBUILD_APPS=OFF \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5
    cmake --build "${DEPS_BUILD_ROOT}/json-c/bld" -j "${BUILD_JOBS}" --target install
    mark_built "json-c"
fi

if [[ -f "${KRITA_IOS_DEPS_PREFIX}/lib/libmypaint.dylib" ]] || ! is_built "libmypaint"; then
    echo "[25/28] Building LibMyPaint 1.6.1 (MyPaint brush engine, static)..."
    rm -f "${KRITA_IOS_DEPS_PREFIX}/lib/libmypaint"*.dylib
    arc="$(fetch_tarball "https://github.com/mypaint/libmypaint/releases/download/v1.6.1/libmypaint-1.6.1.tar.xz")"
    rm -rf "${DEPS_BUILD_ROOT}/mypaint" && mkdir -p "${DEPS_BUILD_ROOT}/mypaint/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/mypaint/src"
    pushd "${DEPS_BUILD_ROOT}/mypaint/src" >/dev/null
    for p in "${PATCHES_DIR}/mypaint/"*.patch; do
        [[ -f "${p}" ]] && patch -p1 < "${p}"
    done
    # Upstream CMake patch hardcodes SHARED; build static for iOS/iPadOS.
    sed -i '' 's/add_library(mypaint SHARED/add_library(mypaint STATIC/' CMakeLists.txt
    popd >/dev/null
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" -S "${DEPS_BUILD_ROOT}/mypaint/src" -B "${DEPS_BUILD_ROOT}/mypaint/bld" \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5
    cmake --build "${DEPS_BUILD_ROOT}/mypaint/bld" -j "${BUILD_JOBS}" --target install
    mark_built "libmypaint"
fi

# ------------------------------------------------------------------------------
# 6. KDE Frameworks 6 (KF6) - Required 8 frameworks built statically for iOS
#    Order respects dependency DAG:
#    kconfig, kcoreaddons, ki18n, kwidgetsaddons, kitemviews, kguiaddons
#    -> kcolorscheme, kcompletion
# ------------------------------------------------------------------------------
build_kf6_ios() {
    local name="$1"
    shift
    if is_built "kf6_${name}"; then
        return 0
    fi
    echo "[KF6] Cross-compiling ${name} ${KF6_VER} for ${IOS_PLATFORM}..."
    local arc
    arc="$(fetch_tarball "${KF6_BASE_URL}/${name}-${KF6_VER}.tar.xz")"
    rm -rf "${DEPS_BUILD_ROOT}/kf6_${name}" && mkdir -p "${DEPS_BUILD_ROOT}/kf6_${name}/src"
    tar -xf "${arc}" --strip-components=1 -C "${DEPS_BUILD_ROOT}/kf6_${name}/src"
    if [[ -d "${PATCHES_DIR}/kf6_${name}" ]]; then
        pushd "${DEPS_BUILD_ROOT}/kf6_${name}/src" >/dev/null
        for p in "${PATCHES_DIR}/kf6_${name}/"*.patch; do
            [[ -f "${p}" ]] && patch -p1 < "${p}"
        done
        popd >/dev/null
    fi
    cmake "${COMMON_CMAKE_IOS_ARGS[@]}" \
        -S "${DEPS_BUILD_ROOT}/kf6_${name}/src" \
        -B "${DEPS_BUILD_ROOT}/kf6_${name}/bld" \
        "-DKF6_HOST_TOOLING=${KRITA_HOST_DEPS_PREFIX}/lib/cmake" \
        -DBUILD_QCH=OFF \
        -DBUILD_DOCS=OFF \
        "$@"
    cmake --build "${DEPS_BUILD_ROOT}/kf6_${name}/bld" -j "${BUILD_JOBS}" --target install
    mark_built "kf6_${name}"
}

echo "[20/22] Cross-compiling Tier-1 KDE Frameworks 6..."
build_kf6_ios kconfig        -DKCONFIG_USE_DBUS=OFF -DKCONFIG_USE_QML=OFF
build_kf6_ios kcoreaddons    -DKCOREADDONS_USE_QML=OFF -DENABLE_INOTIFY=OFF
build_kf6_ios ki18n          -DBUILD_WITH_QML=OFF
build_kf6_ios kcodecs
build_kf6_ios kwidgetsaddons -DBUILD_DESIGNERPLUGIN=OFF
build_kf6_ios kitemviews     -DBUILD_DESIGNERPLUGIN=OFF
build_kf6_ios kguiaddons     -DWITH_WAYLAND=OFF -DWITH_X11=OFF -DBUILD_GEO_SCHEME_HANDLER=OFF -DWITH_QML=OFF

echo "[21/22] Cross-compiling Tier-2 KDE Frameworks 6 (kcolorscheme, kcompletion)..."
build_kf6_ios kcolorscheme
build_kf6_ios kcompletion    -DBUILD_DESIGNERPLUGIN=OFF -DKCOMPLETION_USE_DBUS=OFF

echo "[22/22] All Krita iPadOS static dependencies installed successfully into:"
echo "  ${KRITA_IOS_DEPS_PREFIX}"
