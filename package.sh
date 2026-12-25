#!/bin/bash
# Makes the ready-made download: programs that run on any distribution with glibc 2.34 or newer.
# Run it on an old distribution (the release uses Debian 12), because newer ones make programs that older ones cannot start.
# Needs git, cmake and binutils besides what ./deps.sh --build installs.
set -e
cd "$(dirname "$(readlink -f "$0")")"; version=$(grep -oP "version: '\K[^']+" meson.build); name=waller-$version-linux-$(uname -m)
rm -rf build portable dist; work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# The shader compiler differs a lot between distributions, so a fixed version goes inside the programs.
tag=v2026.4 commit=b64fd42c4a2a9d501c47aca5d3571f7673a5e9cc
# SHADERC_CACHE keeps the result for the next time.
shc=${SHADERC_CACHE:-$work/shc}/$commit
if [ ! -f "$shc/done" ]; then
  git -c advice.detachedHead=false clone -q --depth 1 -b $tag https://github.com/google/shaderc "$work/shaderc"
  [ "$(git -C "$work/shaderc" rev-parse HEAD)" = $commit ] || { echo "shaderc is not the expected version" >&2; exit 1; }
  (cd "$work/shaderc"; python3 utils/git-sync-deps >sync.log 2>&1 || { tail -30 sync.log; exit 1; }
   cmake -G Ninja -S . -B out -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$shc" -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DSHADERC_SKIP_TESTS=ON -DSHADERC_SKIP_EXAMPLES=ON -DSHADERC_SKIP_COPYRIGHT_CHECK=ON -DSPIRV_SKIP_EXECUTABLES=ON -DENABLE_GLSLANG_BINARIES=OFF >cmake.log 2>&1 || { tail -30 cmake.log; exit 1; }
   ninja -C out install >ninja.log 2>&1 || { tail -30 ninja.log; exit 1; }
   mkdir -p "$shc/licenses"; cp LICENSE "$shc/licenses/shaderc.txt"; cp third_party/glslang/LICENSE.txt "$shc/licenses/glslang.txt"; cp third_party/spirv-tools/LICENSE "$shc/licenses/spirv-tools.txt")
  touch "$shc/done"
fi
export PKG_CONFIG_PATH="$shc/lib/pkgconfig" MESON_ARGS=-Down_shaderc=enabled LDFLAGS='-Wl,--disable-new-dtags,-rpath,$ORIGIN/../lib'; ./build.sh
mkdir -p portable/bin portable/lib/licenses dist; for p in waller-scene waller-shot; do strip -o portable/bin/$p build/$p; done
# libjpeg has two incompatible versions in use, so it comes along. The rest must match the desktop.
cp -L "$(ldd build/waller-scene | awk '/libjpeg/ {print $3}')" portable/lib/; cp /usr/share/doc/libjpeg62-turbo/copyright portable/lib/licenses/libjpeg-turbo.txt
cp "$shc"/licenses/* portable/lib/licenses/
readelf -d portable/bin/waller-scene | grep -q 'RPATH.*ORIGIN' || { echo "the library path was not set" >&2; exit 1; }
if readelf -d portable/bin/* | grep -q shaderc; then echo "shaderc was not built in" >&2; exit 1; fi
echo "needs at least: $(objdump -T portable/bin/* portable/lib/*.so* | grep -oE 'GLIBC_[0-9.]+' | sort -Vu | tail -1)"; ls portable/lib
tar czf dist/$name.tar.gz --transform "s,^,waller-$version/," README.md LICENSE install.sh deps.sh build.sh package.sh meson.build meson_options.txt bin data plasma proto src tests wallerlib portable
(cd dist && sha256sum *.tar.gz > SHA256SUMS && cat SHA256SUMS)
