#!/usr/bin/env bash
# Build the OpenSSL 3 libraries that Qt Network and Qt's FFmpeg load on Android.
set -euo pipefail
: "${ANDROID_NDK_ROOT:?Set ANDROID_NDK_ROOT to NDK 30.0.16248370}"
abi=${1:?Supply arm64-v8a, armeabi-v7a, x86 or x86_64}
case "$abi" in
    arm64-v8a) arch=arm64 ;;
    armeabi-v7a) arch=arm ;;
    x86|x86_64) arch=$abi ;;
    *) exit 2 ;;
esac
work=$(realpath -m "${2:-build-android-tls}")
mkdir -p "$work/$abi"
cd "$work"
archive=openssl-3.5.10.tar.gz
if [[ ! -e "$archive" ]]; then
    curl -fsSL --proto '=https' --retry 3 "https://github.com/openssl/openssl/releases/download/openssl-3.5.10/$archive" -o "$archive.part"
    mv "$archive.part" "$archive"
fi
printf '%s  %s\n' 809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03 "$archive" | sha256sum -c -
export PATH="$ANDROID_NDK_ROOT/toolchains/llvm/prebuilt/linux-x86_64/bin:$PATH"
mkdir -p "$abi/src"
tar xf "$archive" --strip-components=1 -C "$abi/src"
cd "$abi/src"
# Keep the standard symbol versions while using Qt's Android SONAME suffix.
sed -i '/shared_extension.*"\.so"/a\        shlib_variant => "_3",' Configurations/15-android.conf
# The literal Perl template variable is part of the pattern.
# shellcheck disable=SC2016
sed -i 's/OPENSSL${SO_VARIANT}_/OPENSSL_/g' util/mkdef.pl
./Configure "android-$arch" shared no-apps no-tests no-module -D__ANDROID_API__=28 \
    -Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384 \
    "-ffile-prefix-map=$work=." "-ffile-prefix-map=$ANDROID_NDK_ROOT=."
# The default version banner includes all compiler flags, including SDK paths.
perl util/mkbuildinf.pl "Android NDK clang" "android-$arch" > crypto/buildinf.h
make -j"${CMAKE_BUILD_PARALLEL_LEVEL:-4}" build_libs
for lib in libcrypto_3.so libssl_3.so; do
    llvm-strip --strip-all "$lib" -o "../$lib"
done
cp LICENSE.txt ../OpenSSL-LICENSE.txt
