#!/bin/sh
# Writes compile_commands.json by capturing every compiler call of a clean build. Run it with the
# same make variables as the build, as ./roux frontend database does.

set -euf

FRONTEND_DIR=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
BUILD=${BUILD:-test}

COMPILE_DATABASE() {
	DB_CC=$1
	shift

	DB_CAPTURE_DIR=/tmp/mustardos/compile-database
	DB_OUTPUT="$FRONTEND_DIR/compile_commands.json"
	DB_CAPTURE="$FRONTEND_DIR/tooling/compdb"

	rm -rf "$DB_CAPTURE_DIR"
	mkdir -p "$DB_CAPTURE_DIR"
	export MUOS_COMPDB_DIR="$DB_CAPTURE_DIR"
	export MUOS_COMPDB_ROOT="$FRONTEND_DIR"

	DB_JOBS=$(nproc 2>/dev/null || printf "4")

	make BUILD="$BUILD" clean
	make -j"$DB_JOBS" BUILD="$BUILD" CC="$DB_CAPTURE ccache $DB_CC" "$@"
	"$DB_CAPTURE" --merge "$DB_OUTPUT" "$DB_CAPTURE_DIR"

	printf 'Wrote %s\n' "$DB_OUTPUT"
}

cd "$FRONTEND_DIR"
COMPILE_DATABASE "${CROSS_COMPILE:-}gcc" "$@"
