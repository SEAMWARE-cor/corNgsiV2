# SPDX-License-Identifier: Apache-2.0
#
# corTestFunctions.sh - the verbs this repo's tests use; corTest sources it into every section
#
# A test starts a broker that loads THIS build of the plugin (by path - nothing is installed), on a port of
# its own, with ramDB as its store (no database server needed) and fixtures/context.jsonld as its default
# user @context - the one @context an NGSIv2 request is expanded and compacted with. Entities are created
# through NGSI-LD (with that @context) and read through NGSIv2.
#
#   V2_BROKER     the broker binary (default: coraine on PATH)
#   V2_PORT       its port (default 19126 - clear of a broker on 1026 and of coraine's own test ports)
#   V2_PLUGIN     the plugin under test (default: ngsiv2.so in this repo)
#   V2_TEST_DIR   scratch directory: the pid and the broker's log
#
V2_REPO="${REPO_ROOT:-$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)}"
V2_BROKER="${V2_BROKER:-coraine}"
V2_PORT="${V2_PORT:-19126}"
V2_PLUGIN="${V2_PLUGIN:-$V2_REPO/ngsiv2.so}"
V2_TEST_DIR="${V2_TEST_DIR:-/tmp/ngsiv2-plugin-test}"
V2_CONTEXT="$V2_REPO/test/funcTests/fixtures/context.jsonld"


# -----------------------------------------------------------------------------
#
# pidStop <pid file> - stop what the pid file names (never by name), and wait for it to go
#
pidStop() {
  [ -f "$1" ] || return 0

  local pid i
  pid=$(cat "$1")
  kill "$pid" 2>/dev/null
  for ((i = 0; i < 50; i++)); do
    kill -0 "$pid" 2>/dev/null || break
    sleep 0.1
  done
  kill -9 "$pid" 2>/dev/null
  rm -f "$1"
}


# -----------------------------------------------------------------------------
#
# brokerStart [broker options...] - start the broker with the plugin; returns once the port answers
#
brokerStart() {
  brokerStop
  mkdir -p "$V2_TEST_DIR"

  "$V2_BROKER" --port "$V2_PORT" --database ramDB --apiPlugins "$V2_PLUGIN" --defaultUserContext "$V2_CONTEXT" "$@" \
               > "$V2_TEST_DIR/broker.log" 2>&1 &
  echo $! > "$V2_TEST_DIR/broker.pid"

  local i
  for ((i = 0; i < 100; i++)); do
    curl -s -o /dev/null "localhost:$V2_PORT/ngsi-ld/v1/types" && return 0
    if ! kill -0 "$(cat "$V2_TEST_DIR/broker.pid")" 2>/dev/null; then
      echo "brokerStart: the broker died - $V2_TEST_DIR/broker.log:" >&2
      tail -20 "$V2_TEST_DIR/broker.log" >&2
      return 1
    fi
    sleep 0.1
  done

  echo "brokerStart: no answer on port $V2_PORT after 10s" >&2
  return 1
}


# -----------------------------------------------------------------------------
#
# brokerStop - stop the broker brokerStart started
#
brokerStop() {
  pidStop "$V2_TEST_DIR/broker.pid"
}


# -----------------------------------------------------------------------------
#
# ldCreate <entity JSON> [tenant] - create an entity through NGSI-LD (names expanded with the default user
#                                   @context), on the tenant if one is given; prints the status code
#
ldCreate() {
  curl -s -o /dev/null -w '%{http_code}\n' -X POST "localhost:$V2_PORT/ngsi-ld/v1/entities" -H 'Content-Type: application/json' \
       ${2:+-H "NGSILD-Tenant: $2"} -d "$1"
}


# -----------------------------------------------------------------------------
#
# v2Get <path and query> [header...] - an NGSIv2 GET, with the request headers given ("Fiware-Service: acme"):
#                                      the status code, Content-Type and Fiware-Total-Count (when sent), then the
#                                      body as JSON with sorted members
#
v2Get() {
  local hdr="$V2_TEST_DIR/v2Get.headers" body="$V2_TEST_DIR/v2Get.body" code path="$1" h
  local -a hV=()

  shift
  for h in "$@"; do hV+=(-H "$h"); done

  code=$(curl -s -o "$body" -D "$hdr" -w '%{http_code}' "${hV[@]}" "localhost:$V2_PORT/v2/$path")
  echo "$code"
  tr -d '\r' < "$hdr" | command grep -i '^Content-Type:\|^Fiware-Total-Count:\|^NGSILD-Results-Count:' | sort
  python3 -c 'import sys, json
print(json.dumps(json.load(open(sys.argv[1])), indent=2, sort_keys=True))' "$body" 2>/dev/null || cat "$body"
}
