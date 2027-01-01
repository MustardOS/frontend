#!/bin/sh
# The checks Roux runs before each frontend build: permissions, generated sources, the language
# file in the sibling language repository, formatting of changed sources and shellcheck of
# changed internal scripts. SKIP_CHECKS=1 skips everything but the permissions.

set -euf

FRONTEND_DIR=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
FORMAT_LIBRARY=1
. "$FRONTEND_DIR/tooling/format.sh"

OWN_FILES() {
	find "$FRONTEND_DIR" \( -path "$FRONTEND_DIR/external/src" -o -path "$FRONTEND_DIR/external/work" \) -prune -o ! -type l "$@"
}

FIX_PERMISSIONS() {
	FP_OWNER="$(id -un):"

	if OWN_FILES ! -perm 755 -exec chmod 755 {} +; then
		printf 'Permissions set to 755\n'
	else
		printf 'Warning: could not set every permission to 755\n' 1>&2
	fi

	if OWN_FILES \( ! -user "$(id -u)" -o ! -group "$(id -g)" \) -exec chown "$FP_OWNER" {} + 2>/dev/null; then
		printf 'Ownership set to %s\n' "$FP_OWNER"
	else
		printf 'Warning: could not change some files to %s, they may belong to root\n' "$FP_OWNER" 1>&2
	fi
}

CHANGED_FILES() {
	CF_REPO=$1
	shift

	{
		git -C "$CF_REPO" diff --name-only --diff-filter=ACMR HEAD -- "$@" 2>/dev/null
		git -C "$CF_REPO" ls-files --others --exclude-standard -- "$@" 2>/dev/null
	} | sort -u
}

PRE_BUILD_LANGUAGE() {
	PB_SOURCE=${LANGUAGE_OUTPUT:-"$FRONTEND_DIR/common/generated/language.json"}
	PB_TARGET=${LANGUAGE_REPO_FILE:-"$FRONTEND_DIR/../language/mux/en.json"}

	[ -f "$PB_SOURCE" ] && [ -d "$(dirname "$PB_TARGET")" ] || return 0
	cmp -s "$PB_SOURCE" "$PB_TARGET" && return 0

	cp "$PB_SOURCE" "$PB_TARGET"
	printf 'Wrote %s\n' "$PB_TARGET"
}

PRE_BUILD_FORMAT() {
	PB_CHANGED=$(CHANGED_FILES "$FRONTEND_DIR" '*.c' '*.h')
	[ -n "$PB_CHANGED" ] || return 0

	FIND_CLANG_FORMAT

	printf '%s\n' "$PB_CHANGED" | while IFS= read -r PB_FILE; do
		[ -f "$FRONTEND_DIR/$PB_FILE" ] || continue
		(cd "$FRONTEND_DIR" && "$FORMAT_BIN" --dry-run -Werror "$PB_FILE" >/dev/null 2>&1) && continue

		# Rewriting in place drops the executable bit the sources are tracked with
		PB_EXEC=0
		[ ! -x "$FRONTEND_DIR/$PB_FILE" ] || PB_EXEC=1

		if (cd "$FRONTEND_DIR" && "$FORMAT_BIN" -i "$PB_FILE"); then
			[ "$PB_EXEC" -eq 0 ] || chmod +x "$FRONTEND_DIR/$PB_FILE"
			printf 'Formatted %s\n' "$PB_FILE"
		else
			printf 'Warning: could not format %s\n' "$PB_FILE" 1>&2
		fi
	done
}

PRE_BUILD_SHELL() {
	PB_INTERNAL=${INTERNAL_ROOT:-"$FRONTEND_DIR/../internal"}
	[ -d "$PB_INTERNAL/.git" ] || return 0

	if ! command -v shellcheck >/dev/null 2>&1; then
		printf 'Warning: shellcheck not found, skipping internal script checks\n' 1>&2
		return 0
	fi

	CHANGED_FILES "$PB_INTERNAL" '*.sh' | while IFS= read -r PB_FILE; do
		[ -f "$PB_INTERNAL/$PB_FILE" ] || continue
		if ! shellcheck -s sh -S warning "$PB_INTERNAL/$PB_FILE" >/dev/null 2>&1; then
			printf 'Warning: shellcheck found problems in internal/%s\n' "$PB_FILE" 1>&2
		fi
	done
}

FIX_PERMISSIONS
[ "${SKIP_CHECKS:-0}" -eq 1 ] && exit 0

sh "$FRONTEND_DIR/tooling/generate.sh"
chmod -R 755 "$FRONTEND_DIR/common/generated"
PRE_BUILD_LANGUAGE
PRE_BUILD_FORMAT
PRE_BUILD_SHELL
