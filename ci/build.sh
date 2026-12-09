#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ $(id -u) == 0 ]]; then
    echo 'Build and test as a non-root user.' >&2
    exit 1
fi
target=${1:?usage: ci/build.sh TARGET [EXPECTED_VERSION]}
case "$target" in
    debian13-core) gui=OFF ;;
    devuan6-tde) gui=ON ;;
    *) echo "Unknown build target: $target" >&2; exit 2 ;;
esac
version=$(sed -nE 's/^project\(tde-services VERSION ([0-9]+\.[0-9]+\.[0-9]+) LANGUAGES CXX\)$/\1/p' CMakeLists.txt)
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]
if [[ -n ${2:-} && $version != "$2" ]]; then
    echo "Tag version $2 does not match CMake project version $version" >&2
    exit 1
fi
arch=$(dpkg --print-architecture)
build="build-ci/$target-$arch"
output="dist/$target-$arch"
mkdir -p "$output"
args=(-DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON "-DBUILD_GUI=$gui")
if command -v ccache >/dev/null; then
    args+=(-DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
fi
cmake -S . -B "$build" "${args[@]}"
cmake --build "$build" --parallel "${BUILD_JOBS:-$(nproc)}"
ctest --test-dir "$build" --output-on-failure --no-tests=error
# The core build is a regression check only, never a release package.
if [[ $gui == OFF ]]; then exit 0; fi
(cd "$build" && cpack -G DEB)
package="$build/tde-services_${version}_${arch}.deb"
[[ -f $package ]]
[[ $(dpkg-deb -f "$package" Version) == "$version" ]]
[[ $(dpkg-deb -f "$package" Architecture) == "$arch" ]]
[[ $(dpkg-deb -f "$package" Package) == tde-services ]]
# One candidate package per architecture, independent of the destination OS.
asset="$output/tde-services_${version}_${arch}.deb"
cp "$package" "$asset"
dpkg-deb -I "$asset"
dpkg-deb -c "$asset" > "$output/package-contents.txt"
if [[ $gui == ON ]]; then
    grep -q '/tde-services-gui$' "$output/package-contents.txt"
    grep -q '/kcm_tdeservices.so$' "$output/package-contents.txt"
    grep -q '/kcm_tdeservices.la$' "$output/package-contents.txt"
fi
