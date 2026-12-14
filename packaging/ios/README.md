# Krita for iPadOS (`packaging/ios`)

This directory contains the cross-compilation toolchain, static 3rd-party + KDE Frameworks 6 (KF6) build scripts, dependency patches, and `.ipa` bundler to build **Krita 6 (Qt 6)** for **iPadOS** (`arm64` physical iPads and `arm64` Apple Silicon iPad Simulators).

## Contents

- `ios.toolchain.cmake` — Hermetic CMake iOS cross-compilation toolchain (`OS64`, `SIMULATORARM64`, `SIMULATOR64`) isolating target packages from host macOS Homebrew libraries.
- `build-ios-deps.sh` — Idempotent static builder for Krita's required C/C++ dependencies and 8 KF6 frameworks (`kconfig`, `kcoreaddons`, `ki18n`, `kwidgetsaddons`, `kitemviews`, `kguiaddons`, `kcolorscheme`, `kcompletion`), plus macOS host KF6 code generators (`kconfig_compiler_kf6`, `desktoptojson`).
- `package-ipa.sh` — Bundles `krita.app` + runtime `share/` assets (brushes, ICC profiles, shaders, presets, `fonts.conf`, locales), applies an ad-hoc signature, and packages `Krita-iPadOS-arm64.ipa`.
- `patches/` — Official Krita dependency patches from `KDE/krita-deps-management` (`lager`, `unibreak`, `lcms2`, `fontconfig`).

## Building via GitHub Actions (Recommended from Windows/Linux)

Push this branch (e.g. `ipad-port`) to your GitHub fork and trigger **Actions -> Build Krita for iPadOS** (`.github/workflows/ios-ipad-build.yml`), selecting:

- `OS64` — Produces `Krita-iPadOS-arm64.ipa` for sideloading onto physical iPads (AltStore, SideStore, Sideloadly, or Xcode dev signing).
- `SIMULATORARM64` — Produces `Krita-iPadSimulator-arm64.ipa` + runs an automated boot smoke-test in an iPad Simulator on `macos-15`.
- `BOTH` — Builds both targets in parallel.

## Building Locally on an Apple Silicon Mac

```bash
brew install cmake ninja meson pkg-config ccache boost gettext
export PATH="/opt/homebrew/opt/gettext/bin:$PATH"

python3 -m pip install aqtinstall
python3 -m aqt install-qt mac desktop 6.8.3 clang_64 -O "$HOME/Qt" -m qt5compat qtshadertools
python3 -m aqt install-qt mac ios     6.8.3 ios      -O "$HOME/Qt" -m qt5compat qtshadertools

export QT_HOST_PATH="$HOME/Qt/6.8.3/macos"
export QT_IOS_PREFIX="$HOME/Qt/6.8.3/ios"
export IOS_PLATFORM="OS64" # or SIMULATORARM64
export KRITA_IOS_DEPS_PREFIX="$PWD/_ios_deps/${IOS_PLATFORM}"
export KRITA_HOST_DEPS_PREFIX="$PWD/_ios_deps/host"

./packaging/ios/build-ios-deps.sh

cmake -GNinja -S . -B "_build_${IOS_PLATFORM}" \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/packaging/ios/ios.toolchain.cmake" \
  -DIOS_PLATFORM="${IOS_PLATFORM}" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$PWD/_install_${IOS_PLATFORM}" \
  -DBUILD_WITH_QT6=ON \
  -DALLOW_UNSTABLE=QT6 \
  -DKRITA_STATIC_PLUGINS=ON \
  -DKRITA_ENABLE_PYTHON=OFF \
  -DBUILD_TESTING=OFF \
  -DENABLE_UPDATERS=OFF \
  -DFOUNDATION_BUILD=ON \
  -DKRITA_ENABLE_PCH=ON \
  -DKF6_HOST_TOOLING="${KRITA_HOST_DEPS_PREFIX}/lib/cmake" \
  -DQT_HOST_PATH="${QT_HOST_PATH}"

cmake --build "_build_${IOS_PLATFORM}" --target install -j "$(sysctl -n hw.ncpu)"
./packaging/ios/package-ipa.sh "$PWD/_install_${IOS_PLATFORM}" "$PWD/_artifacts"
```
