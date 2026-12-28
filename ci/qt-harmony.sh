#!/usr/bin/env bash
# Cross-build Qt and its dependencies for the player. Run on Linux x86_64.
set -euo pipefail
: "${QT_HOST_PATH:?Set QT_HOST_PATH to the Qt 6.12.1 desktop prefix}"
: "${OHOS_SDK_ROOT:?Set OHOS_SDK_ROOT to the openharmony directory in the SDK}"
work=$(realpath -m "${1:-build-harmony-qt}")
jobs=${CMAKE_BUILD_PARALLEL_LEVEL:-4}
native="$OHOS_SDK_ROOT/native"
prefix="$work/deps"
qt="$work/Qt"
mkdir -p "$work/downloads" "$work/src"
cd "$work"

unpack_source() {
    local name=$1 url=$2 checksum=$3
    local file="downloads/${url##*/}"
    if [[ ! -f "$file" ]]; then
        curl --fail --location --silent --show-error --retry 3 --proto '=https' "$url" -o "$file.part"
        mv "$file.part" "$file"
    fi
    printf '%s  %s\n' "$checksum" "$file" | sha256sum -c -
    if [[ ! -f "src/$name/.qingyin-$checksum" ]]; then
        mkdir -p "src/$name"
        tar -xf "$file" --strip-components=1 -C "src/$name"
        touch "src/$name/.qingyin-$checksum"
    fi
}

unpack_source napi https://registry.npmjs.org/node-addon-api/-/node-addon-api-8.9.2.tgz \
    4cd65698541b19a33f798f1dc25c02c6ed1c9d7749b8824b1a1ccecdd197c8ea
unpack_source openssl https://github.com/openssl/openssl/releases/download/openssl-3.5.10/openssl-3.5.10.tar.gz \
    809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03
unpack_source freetype https://download.savannah.gnu.org/releases/freetype/freetype-2.15.0.tar.xz \
    93cd47eb719c325107f2d3cf087d06299e944c3b48a40b55537302304dea1dd5
unpack_source expat https://github.com/libexpat/libexpat/releases/download/R_2_11_0/expat-2.11.0.tar.xz \
    61e7614b602201c28a189dafee78f5bceaee192bbde46a930752ff09cf5542fa
unpack_source fontconfig https://www.freedesktop.org/software/fontconfig/release/fontconfig-2.16.0.tar.xz \
    6a33dc555cc9ba8b10caf7695878ef134eeb36d0af366041f639b1da9b6ed220

base=https://download.qt.io/official_releases/qt/6.12/6.12.1/submodules
unpack_source qtbase "$base/qtbase-everywhere-src-6.12.1.tar.xz" \
    cd837bb9fd631e20439a04eaa0c2f252f19ad92fdf5adf10229d0fbc2fab2d53
unpack_source qtsvg "$base/qtsvg-everywhere-src-6.12.1.tar.xz" \
    6a7157a9a0556a129ae6582c7fbe57a0d6c0b83083cfcbd38d5d4a93b30c46e1
unpack_source qtshadertools "$base/qtshadertools-everywhere-src-6.12.1.tar.xz" \
    f8c5b9c91eca0927198918c537d1b4d515f96dc9a3b178a88a1ff1d2f85c7877
unpack_source qtmultimedia "$base/qtmultimedia-everywhere-src-6.12.1.tar.xz" \
    5a125bc2bede8c6512296e0f3204a9922741fd144fcae7d4a66b3c007bb125e3

compile_module() {
    local name=$1
    shift
    cmake -G Ninja -S "src/$name" -B "build/$name" -DCMAKE_BUILD_TYPE=Release "$@"
    cmake --build "build/$name" --parallel "$jobs"
    cmake --install "build/$name"
}
dep_flags=(-DCMAKE_TOOLCHAIN_FILE="$native/build/cmake/ohos.toolchain.cmake"
    -DOHOS_ARCH=arm64-v8a -DCMAKE_POSITION_INDEPENDENT_CODE=ON
    -DCMAKE_INSTALL_PREFIX="$prefix" -DBUILD_SHARED_LIBS=OFF)
(
    mkdir -p build/openssl "$prefix/include" "$prefix/lib"
    cd build/openssl
    export PATH="$native/llvm/bin:$PATH"
    export CC=clang AR=llvm-ar RANLIB=llvm-ranlib
    export CFLAGS="--target=aarch64-linux-ohos --sysroot=$native/sysroot -O2 -fPIC -ffile-prefix-map=$work=."
    export LDFLAGS="--target=aarch64-linux-ohos --sysroot=$native/sysroot"
    ../../src/openssl/Configure linux-aarch64 no-shared no-module no-tests no-apps \
        --prefix=/usr --openssldir=/etc/ssl --libdir=lib
    # Keep the build host and SDK paths out of OpenSSL's version banner.
    mkdir -p crypto
    perl ../../src/openssl/util/mkbuildinf.pl "OHOS clang" "linux-aarch64" > crypto/buildinf.h
    make -j"$jobs" build_libs
    make DESTDIR="$work/openssl-stage" install_dev
    cp -R "$work/openssl-stage/usr/include/openssl" "$prefix/include/"
    cp "$work/openssl-stage/usr/lib/"{libcrypto,libssl}.a "$prefix/lib/"
)
compile_module freetype "${dep_flags[@]}" -DFT_DISABLE_ZLIB=ON -DFT_DISABLE_HARFBUZZ=ON \
    -DFT_DISABLE_BZIP2=ON -DFT_DISABLE_PNG=ON -DFT_DISABLE_BROTLI=ON
compile_module expat "${dep_flags[@]}" -DEXPAT_SHARED_LIBS=OFF -DEXPAT_BUILD_TOOLS=OFF \
    -DEXPAT_BUILD_EXAMPLES=OFF -DEXPAT_BUILD_TESTS=OFF -DEXPAT_BUILD_DOCS=OFF

cat > arm64.ini <<EOF
[binaries]
c = ['$native/llvm/bin/clang','--target=aarch64-linux-ohos','--sysroot=$native/sysroot']
cpp = ['$native/llvm/bin/clang++','--target=aarch64-linux-ohos','--sysroot=$native/sysroot']
ar = '$native/llvm/bin/llvm-ar'
strip = '$native/llvm/bin/llvm-strip'
pkg-config = '/usr/bin/pkg-config'
[properties]
needs_exe_wrapper = true
pkg_config_libdir = '$prefix/lib/pkgconfig'
[host_machine]
system = 'linux'
cpu_family = 'aarch64'
cpu = 'aarch64'
endian = 'little'
EOF
# Fontconfig embeds its prefix in its fallback configuration. Install under
# DESTDIR so the target never searches for fonts on the build host.
meson setup build/fontconfig src/fontconfig --cross-file arm64.ini --prefix /system \
    --libdir lib --buildtype release --default-library static -Db_staticpic=true \
    -Ddefault-fonts-dirs=/system/fonts -Dadditional-fonts-dirs=no \
    -Dtests=disabled -Ddoc=disabled -Dtools=disabled -Dnls=disabled -Dcache-build=disabled -Dxml-backend=expat
meson compile -C build/fontconfig -j "$jobs"
meson install -C build/fontconfig --destdir "$work/fontconfig-stage"
cp -R fontconfig-stage/system/include/fontconfig "$prefix/include/"
cp fontconfig-stage/system/lib/libfontconfig.a "$prefix/lib/"
sed "s|^prefix=/system$|prefix=\${pcfiledir}/../..|" \
    fontconfig-stage/system/lib/pkgconfig/fontconfig.pc > "$prefix/lib/pkgconfig/fontconfig.pc"

qt_flags=(-DQT_HOST_PATH="$QT_HOST_PATH" -DCMAKE_INSTALL_PREFIX="$qt"
    -DCMAKE_SKIP_RPATH=ON -DQT_DISABLE_RPATH=ON
    "-DCMAKE_CXX_FLAGS=-ffile-prefix-map=$work=." "-DCMAKE_C_FLAGS=-ffile-prefix-map=$work=."
    -DCMAKE_FIND_ROOT_PATH="$prefix" -DCMAKE_PREFIX_PATH="$prefix"
    -DNodeAddonApi_INCLUDE_DIR="$work/src/napi" -DQT_BUILD_TESTS=OFF -DQT_BUILD_EXAMPLES=OFF)
compile_module qtbase "${qt_flags[@]}" -DOHOS_SDK_ROOT="$OHOS_SDK_ROOT" -DOHOS_ARCH=arm64-v8a \
    -DQT_QMAKE_TARGET_MKSPEC=ohos-clang -DFEATURE_system_freetype=ON \
    -DFEATURE_ssl=ON -DFEATURE_openssl_linked=ON -DOPENSSL_ROOT_DIR="$prefix" \
    -DFEATURE_sql=OFF -DFEATURE_dbus=OFF -DFEATURE_printsupport=OFF
for module in qtsvg qtshadertools qtmultimedia; do
    compile_module "$module" "${qt_flags[@]}" -DCMAKE_TOOLCHAIN_FILE="$qt/lib/cmake/Qt6/qt.toolchain.cmake"
done
test -f "$qt/plugins/multimedia/libohosmediaplugin.so"
printf 'Qt for HarmonyOS installed in %s\n' "$qt"
