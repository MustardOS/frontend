#!/bin/sh

. "$(dirname -- "$0")/common.sh"

VERSION="3.8.11"
SHA256="a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2"
TARBALL="libarchive-$VERSION.tar.xz"
URL="https://github.com/libarchive/libarchive/releases/download/v$VERSION/$TARBALL"
PATCH_FILE="$EXT_ROOT/patch/libarchive-utf8.patch"
PATCH_SHA=$(sha256sum "$PATCH_FILE" | cut -d' ' -f1)

CODEC_ARGS=""
CODEC_LIBS=""

for CODEC in zlib:z:zlib.h bz2lib:bz2:bzlib.h lzma:lzma:lzma.h zstd:zstd:zstd.h; do
	OPT=${CODEC%%:*}
	REST=${CODEC#*:}
	LIB=${REST%%:*}
	HEADER=${REST##*:}

	# shellcheck disable=SC2086
	if printf '#include <%s>\nint main(void){return 0;}\n' "$HEADER" |
		"$EXT_CC" $EXT_SYSROOT_CFLAGS -x c - -l"$LIB" -o /dev/null >/dev/null 2>&1; then
		CODEC_ARGS="$CODEC_ARGS --with-$OPT"
		CODEC_LIBS="$CODEC_LIBS -l$LIB"
	else
		CODEC_ARGS="$CODEC_ARGS --without-$OPT"
	fi
done

printf 'libarchive codecs:%s\n' "${CODEC_LIBS:- none}"

ID="$VERSION|$PATCH_SHA|$EXT_ARCH_FLAGS|$CODEC_ARGS"
mkdir -p "$EXT_PREFIX"
printf 'LIBARCHIVE_SYSLIBS :=%s\n' "$CODEC_LIBS" >"$EXT_PREFIX/libarchive.mk"
EXT_UP_TO_DATE libarchive lib/libarchive.a "$ID" && exit 0

EXT_FETCH "$URL" "$TARBALL" "$SHA256"
EXT_EXTRACT "$TARBALL" "libarchive-$VERSION"
EXT_RESET_WORK libarchive

SOURCE="$EXT_WORK/libarchive/source"
cp -a "$EXT_SRC/libarchive-$VERSION" "$SOURCE"
patch -d "$SOURCE" -p1 <"$PATCH_FILE"

HOST_ARG=""
[ -n "$EXT_HOST" ] && HOST_ARG="--host=$EXT_HOST"

printf 'Configuring libarchive %s for %s\n' "$VERSION" "$DEVICE"

cd "$EXT_WORK/libarchive" || exit 1

# shellcheck disable=SC2086
env -u CPPFLAGS -u CXXFLAGS -u LDFLAGS \
	CC="$EXT_CC" AR="$EXT_AR" RANLIB="$EXT_RANLIB" CFLAGS="$EXT_CFLAGS" \
	"$SOURCE/configure" \
	--prefix="$EXT_PREFIX" \
	--libdir="$EXT_PREFIX/lib" \
	--includedir="$EXT_PREFIX/include/libarchive" \
	$HOST_ARG \
	--enable-static \
	--disable-shared \
	--disable-bsdtar \
	--disable-bsdcpio \
	--disable-bsdcat \
	--disable-bsdunzip \
	--disable-acl \
	--disable-xattr \
	--disable-rpath \
	--without-xml2 \
	--without-expat \
	--without-openssl \
	--without-nettle \
	--without-mbedtls \
	--without-libb2 \
	--without-iconv \
	--without-lz4 \
	--without-lzo2 \
	--without-cng \
	$CODEC_ARGS

printf 'Building libarchive %s for %s\n' "$VERSION" "$DEVICE"

make -j"$EXT_JOBS"
make DESTDIR= install

EXT_STAMP libarchive "$ID"

printf 'libarchive %s installed\n' "$VERSION"
