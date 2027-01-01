#!/bin/bash
# Build, test and run WSJT-W on this Mac (Apple silicon, Homebrew libraries).
# Everything goes in build/. Nothing is written to /Applications.
set -euo pipefail
cd "$(dirname "$0")/.."
brew_prefix=/opt/homebrew
name=wsjtw-test

case "${1:-}" in
  build)
    cmake -G Ninja -S . -B build -Wno-dev \
      -DCMAKE_PREFIX_PATH="$brew_prefix/opt/qt@5;$brew_prefix" \
      -DCMAKE_Fortran_COMPILER="$brew_prefix/bin/gfortran" \
      -DCMAKE_INSTALL_PREFIX="$PWD/build/install" \
      -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
      -DWSJT_RELEASE_CHANNEL=GA \
      -DWSJT_SKIP_MANPAGES=ON -DWSJT_GENERATE_DOCS=OFF -DWSJT_SKIP_MAP65=ON \
      -DWSJT_SKIP_BUNDLE_FIXUP=ON -DWSJT_BUILD_TESTS=ON
    cmake --build build
    cmake --install build > build/install.log
    # A test copy with its own bundle id, so macOS keeps its preferences and
    # permissions apart from the installed WSJT-X copies.
    rm -rf build/wsjtw-test.app
    cp -R build/install/wsjtx.app build/wsjtw-test.app
    /usr/libexec/PlistBuddy -c "Set :CFBundleIdentifier com.ww8l.$name" \
      -c "Set :CFBundleName $name" build/wsjtw-test.app/Contents/Info.plist
    codesign --force --sign - build/wsjtw-test.app
    echo "Built build/wsjtw-test.app"
    ;;
  test)
    ctest --test-dir build -j4 --output-on-failure
    ;;
  run)
    # First run: no radio, monitor off, UDP port 2240 (the real setups use 2237).
    ini="$HOME/Library/Preferences/WSJT-X - $name.ini"
    if [ ! -e "$ini" ]; then
      printf '%s\n' '[Common]' 'Mode=FT8' '' '[MainWindow]' \
        "MRUdir=$PWD/samples/FT8" '' '[Configuration]' 'MyCall=N0CALL' \
        'MyGrid=AA00' 'Rig=None' 'MonitorOFF=true' 'PSKReporter=false' \
        'UDPServer=127.0.0.1' 'UDPServerPort=2240' 'AcceptUDPRequests=false' > "$ini"
    fi
    open -n build/wsjtw-test.app --args --rig-name "$name"
    ;;
  *)
    echo "usage: tools/dev.sh build|test|run" >&2
    exit 2
    ;;
esac
