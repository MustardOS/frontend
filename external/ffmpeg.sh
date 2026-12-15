#!/bin/sh

. "$(dirname -- "$0")/common.sh"

VERSION="9.1"
SHA256="1a4d394ae63d190a526cd052eb4415c156b5c5e2df37efab41a7de0b8fde2433"
TARBALL="ffmpeg-$VERSION.tar.xz"
URL="https://ffmpeg.org/releases/$TARBALL"

SMALL="${FFMPEG_SMALL:-1}"

COMPONENTS="
	--enable-protocol=file
	--enable-demuxer=mov,gif,apng
	--enable-decoder=h264,hevc,mpeg4,gif,png,apng,aac,mp3,pcm_s16le,pcm_s16be,pcm_u8
	--enable-parser=h264,hevc,mpeg4video,gif,png,aac,mpegaudio
"

ASM_ARG=""

case "$EXT_ARCH" in
	x86_64 | i?86)
		if ! command -v nasm >/dev/null 2>&1 && ! command -v yasm >/dev/null 2>&1; then
			ASM_ARG="--disable-x86asm"
			printf 'Warning: nasm and yasm are both missing, building ffmpeg without x86 assembly\n' 1>&2
			printf '         Decoding will be noticeably slower - install nasm to avoid this\n' 1>&2
		fi
		;;
	mips*)
		MIPS_CPU=$(printf '%s' "$EXT_ARCH_FLAGS" | sed -n 's/.*-march=\([^ ]*\).*/\1/p')
		ASM_ARG="--cpu=$MIPS_CPU"
		case "$MIPS_CPU" in
			mips32r5 | mips32r6 | mips64r5 | mips64r6 | p5600 | i6400 | i6500) ;;
			*) ASM_ARG="$ASM_ARG --disable-msa" ;;
		esac
		case "$MIPS_CPU" in
			loongson*) ;;
			*) ASM_ARG="$ASM_ARG --disable-mmi" ;;
		esac
		;;
esac

ID="$VERSION|$SMALL|$EXT_ARCH_FLAGS|$ASM_ARG|$(printf '%s' "$COMPONENTS" | tr -s '[:space:]' ' ')"
EXT_UP_TO_DATE ffmpeg lib/libavcodec.a "$ID" && exit 0

EXT_FETCH "$URL" "$TARBALL" "$SHA256"
EXT_EXTRACT "$TARBALL" "ffmpeg-$VERSION"
EXT_RESET_WORK ffmpeg

SMALL_ARG=""
[ "$SMALL" = "1" ] && SMALL_ARG="--enable-small"

CROSS=""
if [ "$DEVICE" != "NATIVE" ]; then
	CROSS="--enable-cross-compile --cross-prefix=$CROSS_COMPILE --target-os=linux --arch=$EXT_ARCH"
	[ -n "${SYSROOT-}" ] && CROSS="$CROSS --sysroot=$SYSROOT"
fi

printf 'Configuring ffmpeg %s for %s\n' "$VERSION" "$DEVICE"

cd "$EXT_WORK/ffmpeg" || exit 1

# shellcheck disable=SC2086
env -u CC -u CFLAGS -u CPPFLAGS -u CXXFLAGS -u LDFLAGS \
	"$EXT_SRC/ffmpeg-$VERSION/configure" \
	--prefix="$EXT_PREFIX" \
	--libdir="$EXT_PREFIX/lib" \
	--incdir="$EXT_PREFIX/include" \
	$CROSS \
	--enable-static \
	--disable-shared \
	--enable-pic \
	--enable-pthreads \
	--disable-autodetect \
	--disable-everything \
	--disable-programs \
	--disable-doc \
	--disable-network \
	--disable-avdevice \
	--disable-avfilter \
	--disable-debug \
	--enable-zlib \
	--disable-bzlib \
	--disable-lzma \
	--disable-iconv \
	$SMALL_ARG \
	$ASM_ARG \
	$COMPONENTS \
	--extra-cflags="$EXT_ARCH_FLAGS -ffunction-sections -fdata-sections"

printf 'Building ffmpeg %s for %s\n' "$VERSION" "$DEVICE"

make -j"$EXT_JOBS"
make DESTDIR= install-libs install-headers

EXT_STAMP ffmpeg "$ID"

printf 'ffmpeg %s installed\n' "$VERSION"
