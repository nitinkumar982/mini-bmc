#!/usr/bin/env bash
# End-to-end check: start the daemon on the simulated bus, hit both interfaces.
# Usage: scripts/smoke_test.sh [build-dir]
set -euo pipefail

BUILD="${1:-build}"
SOCK="$(mktemp -u /tmp/minibmc-smoke.XXXXXX.sock)"
PORT="${PORT:-18000}"
URL="http://127.0.0.1:${PORT}"

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
"$BUILD/minibmcd" --sim --sock "$SOCK" --port "$PORT" --interval 100 --config "$SCRIPT_DIR/smoke.conf" &
PID=$!
cleanup() { kill "$PID" 2>/dev/null || true; wait "$PID" 2>/dev/null || true; rm -f "$SOCK"; }
trap cleanup EXIT

for _ in $(seq 1 50); do
  curl -sf "$URL/redfish/v1/" >/dev/null 2>&1 && break
  sleep 0.1
done
sleep 0.5 # let the poller complete a few cycles

fail() { echo "FAIL: $1" >&2; exit 1; }
check() { # check <description> <grep -E pattern> <text>
  grep -Eq "$2" <<<"$3" || fail "$1 (pattern: $2)"
  echo "ok  - $1"
}

check "service root"        '"#ServiceRoot' "$(curl -sf "$URL/redfish/v1/")"
check "thermal reading"     '"ReadingCelsius":[0-9]+\.[0-9]+' "$(curl -sf "$URL/redfish/v1/Chassis/1/Thermal")"
check "power reading"       '"PowerConsumedWatts":[0-9]+\.[0-9]+' "$(curl -sf "$URL/redfish/v1/Chassis/1/Power")"
check "health Critical (temperature.hi=20 from smoke.conf)" '"Health":"Critical"' "$(curl -sf "$URL/redfish/v1/Systems/1")"
check "SEL lists an entry"  '"Members@odata.count":1' "$(curl -sf "$URL/redfish/v1/Managers/1/LogServices/SEL/Entries")"
check "SEL entry detail"    'upper critical threshold asserted' "$(curl -sf "$URL/redfish/v1/Managers/1/LogServices/SEL/Entries/1")"
check "404 is Redfish error" 'ResourceMissingAtURI' "$(curl -s "$URL/redfish/v1/Nope")"
[ "$(curl -s -o /dev/null -w '%{http_code}' -X POST "$URL/redfish/v1/")" = 405 ] || fail "POST should be 405"
echo "ok  - POST rejected with 405"

check "ipmi device-id"      'Device ID: 0x20' "$("$BUILD/bmc-cli" -s "$SOCK" device-id)"
SENSORS="$("$BUILD/bmc-cli" -s "$SOCK" sensors)"
check "ipmi sensors (6)"    'Supply Power' "$SENSORS"
[ "$(wc -l <<<"$SENSORS")" -eq 6 ] || fail "expected 6 sensor lines"
check "ipmi sel"            'SEL entries: 1' "$("$BUILD/bmc-cli" -s "$SOCK" sel)"

echo "$SENSORS"
echo "smoke test passed"
