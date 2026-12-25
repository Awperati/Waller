#!/bin/bash
# Makes the ready-made download: programs that run on any distribution with glibc 2.36 or newer.
# Run it on an old distribution (the release uses Debian 12), because newer ones make programs that older ones cannot start.
set -e
cd "$(dirname "$(readlink -f "$0")")"; version=$(grep -oP "version: '\K[^']+" meson.build); name=waller-$version-linux-$(uname -m)
rm -rf build portable dist; export LDFLAGS='-Wl,--disable-new-dtags,-rpath,$ORIGIN/../lib'; ./build.sh
mkdir -p portable/bin portable/lib dist; for p in waller-scene waller-shot; do strip -o portable/bin/$p build/$p; done
# Bring only the libraries whose versions differ between distributions; the rest must match the desktop.
ldd build/waller-scene | awk '$3 ~ /^\// {print $3}' | grep -E '/lib(shaderc|glslang|SPIRV|HLSL|OSDependent|MachineIndependent|GenericCodeGen|jpeg)' | while read -r l; do cp -L "$l" portable/lib/; done
mkdir -p portable/lib/licenses; for p in libshaderc1 glslang-tools spirv-tools libjpeg62-turbo; do [ -f /usr/share/doc/$p/copyright ] && cp /usr/share/doc/$p/copyright portable/lib/licenses/$p.txt || true; done
readelf -d portable/bin/waller-scene | grep -q 'RPATH.*ORIGIN' || { echo "the library path was not set" >&2; exit 1; }
echo "needs at least: $(objdump -T portable/bin/* portable/lib/*.so* | grep -oE 'GLIBC_[0-9.]+' | sort -Vu | tail -1)"; ls portable/lib
tar czf dist/$name.tar.gz --transform "s,^,waller-$version/," README.md LICENSE install.sh deps.sh build.sh package.sh meson.build bin data plasma proto src tests wallerlib portable
(cd dist && sha256sum *.tar.gz > SHA256SUMS && cat SHA256SUMS)
