#!/bin/sh

# Writes the generated sources in common/generated: language strings, third-party versions and profile data

set -euf

FRONTEND_DIR=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)

GEN_INSTALL() {
	GEN_TMP=$1
	GEN_OUT=$2

	if [ -f "$GEN_OUT" ] && cmp -s "$GEN_OUT" "$GEN_TMP"; then
		rm -f "$GEN_TMP"
		return 0
	fi

	mv "$GEN_TMP" "$GEN_OUT"
	printf 'Wrote %s\n' "$GEN_OUT"
}

GEN_LOOKUP() {
	GEN_DIR="$FRONTEND_DIR/common/content/lookup"
	GEN_OUT="$FRONTEND_DIR/common/generated/lookup_data.h"
	GEN_TMP="$GEN_OUT.tmp"
	GEN_KEYS="$GEN_OUT.keys"
	mkdir -p "$(dirname "$GEN_OUT")"

	set --
	for GEN_KEY in 0 1 2 3 4 5 6 7 8 9 a b c d e f g h i j k l m n o p q r s t u v w x y z; do
		[ -f "$GEN_DIR/$GEN_KEY.h" ] || {
			printf 'Error: lookup table not found: %s\n' "$GEN_DIR/$GEN_KEY.h" 1>&2
			exit 1
		}
		set -- "$@" "$GEN_DIR/$GEN_KEY.h"
	done

	rm -f "$GEN_KEYS"
	LC_ALL=C awk -v keys="$GEN_KEYS" '
        FNR == 1 { table++; first[table] = total; count[table] = 0; intable = 0; buf = "" }
        /^const lookup_internal_name lookup_[0-9a-z]_table\[\] = \{/ { intable = 1; next }
        intable && /^\};/ { intable = 0; next }
        !intable { next }
        /^[ \t]*$/ && buf == "" { next }
        {
            buf = buf $0
            if (gsub(/"/, "\"", buf) % 2 || buf !~ /\},?[ \t]*$/) next
            if (!entry(buf)) {
                printf "Error: unreadable lookup entry in %s line %d\n", FILENAME, FNR > "/dev/stderr"
                bad = 1
                exit 1
            }
            buf = ""
            name_off[total] = intern(part[1])
            value_off[total] = intern(part[2])
            printf "%d\t%s\t%d\n", table, part[1], count[table] >> keys
            count[table]++
            total++
        }
        function entry(text,    i, c, inq, n, seen) {
            part[1] = ""; part[2] = ""; n = 1; inq = 0; seen[1] = 0; seen[2] = 0
            for (i = 1; i <= length(text); i++) {
                c = substr(text, i, 1)
                if (inq) {
                    if (c == "\"") inq = 0
                    else part[n] = part[n] c
                } else if (c == "\"") {
                    inq = 1
                    seen[n] = 1
                } else if (c == "," && n == 1 && seen[1]) {
                    n = 2
                } else if (c != "{" && c != "}" && c != "," && c != " " && c != "\t") {
                    return 0
                }
            }
            return n == 2 && seen[2] && !inq
        }
        function intern(str) {
            if (str in offset) return offset[str]
            offset[str] = bytes
            literal[nstr++] = str
            bytes += length(str) + 1
            return offset[str]
        }
        END {
            if (bad) exit 1
            print "#pragma once"
            print ""
            print "#include <stdint.h>"
            print ""
            print "#pragma GCC diagnostic ignored \"-Woverlength-strings\""
            print ""
            print "static const char lookup_strings[] ="
            for (i = 0; i < nstr; i++) printf "    \"%s\\0\"%s\n", literal[i], (i + 1 < nstr ? "" : ";")
            print ""
            print "static const uint32_t lookup_entries[][2] = {"
            for (i = 0; i < total; i++) printf "    {%d, %d},\n", name_off[i], value_off[i]
            print "};"
            print ""
            print "static const uint32_t lookup_ranges[][2] = {"
            for (t = 1; t <= table; t++) printf "    {%d, %d},\n", first[t], count[t]
            print "};"
        }
    ' "$@" >"$GEN_TMP" || {
		rm -f "$GEN_TMP" "$GEN_KEYS"
		exit 1
	}

	{
		printf '\nstatic const uint16_t lookup_sorted[] = {\n'
		LC_ALL=C sort -t '	' -k1,1n -k2,2 -k3,3n "$GEN_KEYS" | awk -F '	' '{ printf "    %d,\n", $3 }'
		printf '};\n'
	} >>"$GEN_TMP"
	rm -f "$GEN_KEYS"

	GEN_INSTALL "$GEN_TMP" "$GEN_OUT"
}

GEN_LANGUAGE() {
	GEN_SRC="$FRONTEND_DIR/common/display/language.c"
	GEN_WEB="$FRONTEND_DIR/common/display/language_web.txt"
	GEN_OUT=${LANGUAGE_OUTPUT:-"$FRONTEND_DIR/common/generated/language.json"}
	mkdir -p "$(dirname "$GEN_OUT")"
	GEN_TMP="$GEN_OUT.tmp"

	[ -f "$GEN_SRC" ] || {
		printf 'Error: language source not found: %s\n' "$GEN_SRC" 1>&2
		exit 1
	}

	[ -f "$GEN_WEB" ] || {
		printf 'Error: dashboard language list not found: %s\n' "$GEN_WEB" 1>&2
		exit 1
	}

	awk -v web="$GEN_WEB" '
        FILENAME == web {
            str = $0
            sub(/\r$/, "", str)
            if (str == "") next
            gsub(/\\/, "\\\\", str)
            gsub(/"/, "\\\"", str)
            if (seen["muweb" SUBSEP str]++) next
            keys["muweb"] = keys["muweb"] str "\n"
            if (!("muweb" in modseen)) { modorder[++nmod] = "muweb"; modseen["muweb"] = 1 }
            next
        }
        /^static const lang_field lang_fields\[\] = \{/ { intable = 1; next }
        intable && /^\/\/ clang-format on/ { intable = 0 }
        !intable { next }
        !/^    \{/ { next }
        {
            raw = $0
            split($0, f, "\"")
            module = f[2]
            type = f[3]
            str = f[4]

            start = index(raw, "LANG_OFF(")
            rest = substr(raw, start + 9)
            finish = index(rest, ")")
            member = substr(rest, 1, finish - 1)
            if (!start || !finish || module == "" || member == "" || str == "") {
                printf "Invalid language field: %s\n", raw > "/dev/stderr"
                errors++
                next
            }
            if (member_seen[member]++) {
                printf "Duplicate language destination: %s\n", member > "/dev/stderr"
                errors++
                next
            }

            sub(/^, LANG_OFF\([^)]*\), /, "", type)
            sub(/,[ \t]*$/, "", type)

            if (type == "lang_system") next
            if (seen[module SUBSEP str]++) next

            keys[module] = keys[module] str "\n"
            if (!(module in modseen)) { modorder[++nmod] = module; modseen[module] = 1 }
        }
        END {
            if (errors) exit 1
            for (i = 1; i <= nmod; i++) msort[i] = modorder[i]
            for (i = 2; i <= nmod; i++) {
                v = msort[i]; j = i - 1
                while (j >= 1 && msort[j] > v) { msort[j + 1] = msort[j]; j-- }
                msort[j + 1] = v
            }

            printf "{\n"
            for (i = 1; i <= nmod; i++) {
                m = msort[i]

                delete sortk
                nk = split(keys[m], arr, "\n")
                realn = 0
                for (k = 1; k <= nk; k++) if (arr[k] != "") sortk[++realn] = arr[k]
                for (a = 2; a <= realn; a++) {
                    v = sortk[a]; b = a - 1
                    while (b >= 1 && sortk[b] > v) { sortk[b + 1] = sortk[b]; b-- }
                    sortk[b + 1] = v
                }

                printf "  \"%s\": {\n", m
                for (k = 1; k <= realn; k++) {
                    printf "    \"%s\": \"%s\"%s\n", sortk[k], sortk[k], (k < realn ? "," : "")
                }
                printf "  }%s\n", (i < nmod ? "," : "")

                delete arr
            }
            printf "}\n"
        }
    ' "$GEN_WEB" "$GEN_SRC" >"$GEN_TMP"

	GEN_INSTALL "$GEN_TMP" "$GEN_OUT"
	GEN_CHECK_WEB
}

GEN_CHECK_WEB() {
	GEN_WEB_DIR=${INTERNAL_WEB_DIR:-"$FRONTEND_DIR/../internal/share/web"}
	[ -d "$GEN_WEB_DIR/js" ] || return 0

	find "$GEN_WEB_DIR/js" -name '*.js' -exec grep -ohE '(^|[^A-Za-z0-9_$.])t\("[^"]*"' {} + | sed 's/^.*t("//; s/"$//' | sort -u | while IFS= read -r GEN_STRING; do
		grep -qxF -- "$GEN_STRING" "$GEN_WEB" ||
			printf 'Warning: dashboard string missing from %s: %s\n' "$GEN_WEB" "$GEN_STRING" 1>&2
	done

	[ -f "$GEN_WEB_DIR/index.html" ] || return 0

	command -v python3 >/dev/null 2>&1 || {
		printf '%s\n' "Warning: python3 is required to check dashboard page strings" 1>&2
		return 0
	}

	set +f
	set -- "$GEN_WEB_DIR"/*.html "$GEN_WEB_DIR"/js/*.js "$FRONTEND_DIR/module/muweb.c"
	set -f

	python3 -I "$FRONTEND_DIR/tooling/web_strings.py" "$@" | while IFS= read -r GEN_STRING; do
		grep -qxF -- "$GEN_STRING" "$GEN_WEB" ||
			printf 'Warning: dashboard page string missing from %s: %s\n' "$GEN_WEB" "$GEN_STRING" 1>&2
	done
}

GEN_EXTERNAL_VERSION() {
	sed -n 's/^VERSION="\([^"]*\)".*/\1/p' "$FRONTEND_DIR/external/$1.sh" | head -1
}

GEN_MACRO_VERSION() {
	GEN_FILE=$1
	shift
	GEN_VERSION=""

	for GEN_MACRO in "$@"; do
		GEN_PART=$(sed -n "s/^#define[[:space:]]*${GEN_MACRO}[[:space:]]*\([0-9][0-9]*\).*/\1/p" "$GEN_FILE" | head -1)
		[ -n "$GEN_PART" ] || return 0
		GEN_VERSION="${GEN_VERSION:+$GEN_VERSION.}$GEN_PART"
	done

	printf '%s' "$GEN_VERSION"
}

GEN_STRING_VERSION() {
	sed -n "s/^#define[[:space:]]*$2[[:space:]]*\"\([^\"]*\)\".*/\1/p" "$1" | head -1
}

GEN_THIRDPARTY() {
	GEN_OUT=${THIRDPARTY_OUTPUT:-"$FRONTEND_DIR/common/generated/thirdparty.h"}
	mkdir -p "$(dirname "$GEN_OUT")"
	GEN_TMP="$GEN_OUT.tmp"

	GEN_ROWS=$(
		printf '%s\t%s\n' "Android Debug Bridge" "$(GEN_EXTERNAL_VERSION muadb)"
		printf '%s\t%s\n' "FFmpeg" "$(GEN_EXTERNAL_VERSION ffmpeg)"
		printf '%s\t%s\n' "JSON.c" "1.1.8"
		printf '%s\t%s\n' "LibArchive" "$(GEN_EXTERNAL_VERSION libarchive)"
		printf '%s\t%s\n' "LibCHDR" "$(GEN_EXTERNAL_VERSION libchdr)"
		printf '%s\t%s\n' "Libretro" "76f431e4"
		printf '%s\t%s\n' "LVGL" "$(GEN_MACRO_VERSION "$FRONTEND_DIR/vendor/lvgl/lvgl.h" LVGL_VERSION_MAJOR LVGL_VERSION_MINOR LVGL_VERSION_PATCH)"
		printf '%s\t%s\n' "mDNS" "a569c475"
		printf '%s\t%s\n' "MiniC" "6229658b"
		printf '%s\t%s\n' "Miniz" "$(GEN_STRING_VERSION "$FRONTEND_DIR/vendor/miniz/miniz.h" MZ_VERSION)"
		printf '%s\t%s\n' "Mojibake" "$(GEN_EXTERNAL_VERSION mojibake)"
		printf '%s\t%s\n' "MuPDF" "$(GEN_EXTERNAL_VERSION mupdf)"
		printf '%s\t%s\n' "OpenSSL" "$(GEN_EXTERNAL_VERSION openssl)"
		printf '%s\t%s\n' "Pluto SVG" "$(GEN_MACRO_VERSION "$FRONTEND_DIR/vendor/plutosvg/source/plutosvg.h" PLUTOSVG_VERSION_MAJOR PLUTOSVG_VERSION_MINOR PLUTOSVG_VERSION_MICRO)"
		printf '%s\t%s\n' "Pluto Vector Graphics" "$(GEN_MACRO_VERSION "$FRONTEND_DIR/vendor/plutosvg/plutovg/include/plutovg.h" PLUTOVG_VERSION_MAJOR PLUTOVG_VERSION_MINOR PLUTOVG_VERSION_MICRO)"
		printf '%s\t%s\n' "RetroAchievements Client" "$(GEN_EXTERNAL_VERSION rcheevos)"
		printf '%s\t%s\n' "STB Image Write" "1.16"
		printf '%s\t%s\n' "STB Rect Pack" "1.01"
		printf '%s\t%s\n' "STB TrueType" "1.26"
		printf '%s\t%s\n' "uMTP Responder" "$(GEN_EXTERNAL_VERSION umtprd)"
		printf '%s\t%s\n' "xxHash" "$(GEN_MACRO_VERSION "$FRONTEND_DIR/vendor/xxhash/xxhash.h" XXH_VERSION_MAJOR XXH_VERSION_MINOR XXH_VERSION_RELEASE)"
	)

	{
		echo "#pragma once"
		echo
		echo "// Generated by tooling/generate.sh - do not edit"
		echo
		echo "struct third_party_lib {"
		echo "    const char *name;"
		echo "    const char *version;"
		echo "};"
		echo
		echo "static const struct third_party_lib third_party_libs[] = {"

		printf '%s\n' "$GEN_ROWS" | LC_ALL=C sort -f | while IFS="$(printf '\t')" read -r GEN_NAME GEN_VERSION; do
			[ -n "$GEN_NAME" ] || continue
			[ -n "$GEN_VERSION" ] || GEN_VERSION="-"
			printf '    {"%s", "%s"},\n' "$GEN_NAME" "$GEN_VERSION"
		done

		echo "};"
	} >"$GEN_TMP"

	GEN_INSTALL "$GEN_TMP" "$GEN_OUT"
}

GEN_PROFILE() {
	GEN_INTERNAL_ROOT=${INTERNAL_ROOT:-"$FRONTEND_DIR/../internal"}
	GEN_OUT=${PROFILE_SCHEMA_OUTPUT:-"$FRONTEND_DIR/common/generated/profile_schema.json"}

	if [ ! -d "$GEN_INTERNAL_ROOT/config" ]; then
		printf 'Skipping profile data; internal repository not found at %s\n' "$GEN_INTERNAL_ROOT"
		return 0
	fi

	command -v python3 >/dev/null 2>&1 || {
		printf '%s\n' "Error: python3 is required to generate profile data" 1>&2
		exit 1
	}

	python3 "$FRONTEND_DIR/tooling/profile_generate.py" --frontend "$FRONTEND_DIR" \
		--internal "$GEN_INTERNAL_ROOT" --schema "$GEN_OUT" || exit 1
}

GEN_LANGUAGE
GEN_THIRDPARTY
GEN_LOOKUP
GEN_PROFILE
