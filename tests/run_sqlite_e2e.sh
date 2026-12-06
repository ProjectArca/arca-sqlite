#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
PROJECT_ROOT="$(cd "$ROOT_DIR/../.." && pwd)"
ARCA_CLI="${ARCA_CLI:-$PROJECT_ROOT/arca/target/debug/arca-cli}"
APP_DIR="$ROOT_DIR/tests/e2e_app"
BUILD_TMP="/tmp/arca_sqlite_e2e_build"
DB_FILE="/tmp/arca_sqlite_e2e_test.db"

rm -rf "$BUILD_TMP" "$DB_FILE" "${DB_FILE}-wal" "${DB_FILE}-shm"

echo "=== 1. Verifying 0 extern fn in user app & checking types ==="
ext_count=$(grep -c "extern fn" "$APP_DIR/src/main.arca" || true)
test "$ext_count" = "0"
"$ARCA_CLI" check "$APP_DIR/src/main.arca"

echo "=== 2. Building & running arca-sqlite E2E app ==="
(cd "$PROJECT_ROOT/arca" && ARCA_BUILD_DIR="$BUILD_TMP" "$ARCA_CLI" build "$APP_DIR/src/main.arca")
SQLITE_E2E_DB="$DB_FILE" "$BUILD_TMP/output"

echo "=== 3. Verifying SQLite DB state via sqlite3 CLI ==="
WAL_MODE=$(sqlite3 "$DB_FILE" "PRAGMA journal_mode;")
test "$WAL_MODE" = "wal"
MIG_CNT=$(sqlite3 "$DB_FILE" "SELECT count(*) FROM _arca_migrations;")
test "$MIG_CNT" = "2"
USR_CNT=$(sqlite3 "$DB_FILE" "SELECT count(*) FROM users;")
test "$USR_CNT" = "2"
RB_CNT=$(sqlite3 "$DB_FILE" "SELECT count(*) FROM users WHERE name='rolled_back_user';")
test "$RB_CNT" = "0"

rm -rf "$BUILD_TMP" "$DB_FILE" "${DB_FILE}-wal" "${DB_FILE}-shm"
echo "PASS: All libs/arca-sqlite E2E tests verified via sqlite3 CLI (0 extern fn)!"
