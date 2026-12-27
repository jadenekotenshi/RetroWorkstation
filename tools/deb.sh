#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Makes the Debian package in build-deb. It fits the Debian it was made on and newer ones.
set -e
cd "$(dirname "$0")/.."
flags() { dpkg-buildflags --get "$1"; }
cmake -S . -B build-deb -DCMAKE_BUILD_TYPE=Release -DCMAKE_SKIP_INSTALL_ALL_DEPENDENCY=ON \
  -DCMAKE_CXX_FLAGS="$(flags CPPFLAGS) $(flags CXXFLAGS)" -DCMAKE_EXE_LINKER_FLAGS="$(flags LDFLAGS)"
cmake --build build-deb --target RetroWorkstation -j "$(nproc)"
rm -f build-deb/*.deb
(cd build-deb && cpack)
ls -l build-deb/*.deb
