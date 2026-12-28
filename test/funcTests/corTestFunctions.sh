# SPDX-License-Identifier: Apache-2.0
#
# corTestFunctions.sh - the verbs this repo's tests use; corTest sources it into every section
#
# A test starts a broker that loads THIS build of the plugin (by path - nothing is installed), on a port of its own, with
# ramDB as its store unless V2_DATABASE says otherwise (no database server needed) and fixtures/context.jsonld as its
# default user @context - the one @context an NGSIv2 request is expanded and compacted with. Entities are created
# through NGSI-LD (with that @context) and read through NGSIv2.
#
#   V2_BROKER     the broker binary (default: coraine on PATH)
#   V2_PORT       its port (default 19126 - clear of a broker on 1026 and of coraine's own test ports)
#   V2_PLUGIN     the plugin under test (default: ngsiv2.so in this repo)
#   V2_TEST_DIR   scratch directory: the pid and the broker's log
#   V2_CP_PORT    the port of a second broker, a Context Source for the first (default V2_PORT + 1)
#   V2_RCV_PORT   the port of the notification receiver, corTestClient (default V2_PORT + 2)
#   V2_RECEIVER   the receiver binary (default: corTestClient on PATH, else the cor libs' bin)
#   V2_API_PLUGINS  brokerStart's --apiPlugins (default: V2_PLUGIN alone) - a test that needs another one, admin's /metrics
#   V2_DATABASE   the broker's store: ramDB (default), corDB (in V2_TEST_DIR/db, emptied at each start) or mongoc
#                 (database v2test on V2_MONGO_HOST:V2_MONGO_PORT, default localhost:27017; v2test* dropped at each start)
#
V2_REPO="${REPO_ROOT:-$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)}"
V2_BROKER="${V2_BROKER:-coraine}"
V2_PORT="${V2_PORT:-19126}"
V2_PLUGIN="${V2_PLUGIN:-$V2_REPO/ngsiv2.so}"
V2_TEST_DIR="${V2_TEST_DIR:-/tmp/ngsiv2-plugin-test}"
V2_CONTEXT="$V2_REPO/test/funcTests/fixtures/context.jsonld"
V2_CP_PORT="${V2_CP_PORT:-$((V2_PORT + 1))}"
V2_RCV_PORT="${V2_RCV_PORT:-$((V2_PORT + 2))}"
V2_RECEIVER="${V2_RECEIVER:-$(command -v corTestClient || echo "$V2_REPO/../corLibs/bin/corTestClient")}"
V2_DATABASE="${V2_DATABASE:-ramDB}"
V2_MONGO_HOST="${V2_MONGO_HOST:-localhost}"
V2_MONGO_PORT="${V2_MONGO_PORT:-27017}"
V2_MONGO_DROP="${V2_MONGO_DROP:-$(command -v corMongoDrop || echo "$V2_REPO/../corLibs/bin/corMongoDrop")}"


# -----------------------------------------------------------------------------
#
# v2StoreArgs - the broker's store options (V2_DATABASE), the store emptied
#
v2StoreArgs() {
  case "$V2_DATABASE" in
    corDB)
      \rm -rf "$V2_TEST_DIR/db"
      echo "--database corDB --dbDir $V2_TEST_DIR/db"
      ;;
    mongoc)
      "$V2_MONGO_DROP" --host "$V2_MONGO_HOST" --port "$V2_MONGO_PORT" --prefix v2test > /dev/null 2>&1   # the tenants' too
      echo "--database mongoc --dbName v2test --dbHost $V2_MONGO_HOST --dbPort $V2_MONGO_PORT"
      ;;
    *)
      echo "--database ramDB"
      ;;
  esac
}


# -----------------------------------------------------------------------------
#
# pidAlive <pid> - is the process still running? A zombie has exited, though `kill -0` on it succeeds
#
# The broker is an orphan by the time a test stops it (corTest runs each section in its own bash). In a GitHub
# Actions job container PID 1 is `tail -f /dev/null`, which never reaps: an exited broker stays a zombie, and a
# `kill -0` wait ran to its full 5 seconds on every test (as coraine's corPidAlive explains). The state is field 3
# of /proc/<pid>/stat.
#
pidAlive() {
  local _p _c state

  [ -r "/proc/$1/stat" ] || return 1
  read -r _p _c state _ 2>/dev/null < "/proc/$1/stat" || return 1
  [ "$state" != "Z" ]
}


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
    pidAlive "$pid" || break
    sleep 0.1
  done
  kill -9 "$pid" 2>/dev/null
  rm -f "$1"
}


# -----------------------------------------------------------------------------
#
# portWait <port> <pid file> <log> - returns once the broker on the port answers
#
portWait() {
  local i
  for ((i = 0; i < 100; i++)); do
    curl -s -o /dev/null "localhost:$1/ngsi-ld/v1/types" && return 0
    if ! pidAlive "$(cat "$2")"; then
      echo "the broker on port $1 died - $3:" >&2
      tail -20 "$3" >&2
      return 1
    fi
    sleep 0.1
  done

  echo "no answer on port $1 after 10s" >&2
  return 1
}


# -----------------------------------------------------------------------------
#
# brokerStart [broker options...] - start the broker with the plugin; returns once the port answers. V2_CONTEXT= before it:
#                                   with no default user @context
#
brokerStart() {
  brokerStop
  mkdir -p "$V2_TEST_DIR"

  # shellcheck disable=SC2046
  "$V2_BROKER" --port "$V2_PORT" $(v2StoreArgs) --apiPlugins "${V2_API_PLUGINS:-$V2_PLUGIN}" ${V2_CONTEXT:+--defaultUserContext "$V2_CONTEXT"} "$@" \
               > "$V2_TEST_DIR/broker.log" 2>&1 &
  echo $! > "$V2_TEST_DIR/broker.pid"

  portWait "$V2_PORT" "$V2_TEST_DIR/broker.pid" "$V2_TEST_DIR/broker.log"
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
# cpStart [broker options] - a second broker, on V2_CP_PORT, ramDB, the same default user @context, no plugin unless the
#                            options load it: a Context Source, or a broker keeping a copy (POST /v2/op/notify)
#
cpStart() {
  cpStop
  mkdir -p "$V2_TEST_DIR"

  "$V2_BROKER" --port "$V2_CP_PORT" --database ramDB --defaultUserContext "$V2_CONTEXT" "$@" > "$V2_TEST_DIR/cp.log" 2>&1 &
  echo $! > "$V2_TEST_DIR/cp.pid"

  portWait "$V2_CP_PORT" "$V2_TEST_DIR/cp.pid" "$V2_TEST_DIR/cp.log"
}


# -----------------------------------------------------------------------------
#
# cpStop - stop the broker cpStart started
#
cpStop() {
  pidStop "$V2_TEST_DIR/cp.pid"
}


# -----------------------------------------------------------------------------
#
# ldCreate <entity JSON> [tenant] - create an entity through NGSI-LD (names expanded with the default user
#                                   @context), on the tenant if one is given; prints the status code
#
ldCreate() {
  ldPost entities "$@"
}


# -----------------------------------------------------------------------------
#
# ldPost <path> <JSON> [tenant] [port] - an NGSI-LD POST (path under /ngsi-ld/v1), on the tenant if one is given, to
#                                        the port if one is given (default V2_PORT); prints the status code
#
ldPost() {
  curl -s -o /dev/null -w '%{http_code}\n' -X POST "localhost:${4:-$V2_PORT}/ngsi-ld/v1/$1" -H 'Content-Type: application/json' \
       ${3:+-H "NGSILD-Tenant: $3"} -d "$2"
}


# -----------------------------------------------------------------------------
#
# v2Post <path and query> <JSON> [header...] - an NGSIv2 POST, with the request headers given: printed as v2Get prints, and
#                                             its Location
#
v2Post() {
  local hdr="$V2_TEST_DIR/v2Post.headers" body="$V2_TEST_DIR/v2Post.body" code path="$1" payload="$2" h
  local -a hV=()

  shift 2
  for h in "$@"; do hV+=(-H "$h"); done

  code=$(curl -s -o "$body" -D "$hdr" -w '%{http_code}' -X POST -H 'Content-Type: application/json' "${hV[@]}" -d "$payload" "localhost:$V2_PORT/v2/$path")
  echo "$code"
  tr -d '\r' < "$hdr" | command grep -i '^Content-Type:\|^Fiware-Total-Count:\|^NGSILD-Results-Count:\|^Location:' | sort
  python3 -c 'import sys, json
print(json.dumps(json.load(open(sys.argv[1])), indent=2, sort_keys=True))' "$body" 2>/dev/null || cat "$body"
}


# -----------------------------------------------------------------------------
#
# v2Delete <path and query> [header...] - an NGSIv2 DELETE, with the request headers given: printed as v2Get prints
#
v2Delete() {
  local hdr="$V2_TEST_DIR/v2Delete.headers" body="$V2_TEST_DIR/v2Delete.body" code path="$1" h
  local -a hV=()

  shift
  for h in "$@"; do hV+=(-H "$h"); done

  code=$(curl -s -o "$body" -D "$hdr" -w '%{http_code}' -X DELETE "${hV[@]}" "localhost:$V2_PORT/v2/$path")
  echo "$code"
  tr -d '\r' < "$hdr" | command grep -i '^Content-Type:' | sort
  python3 -c 'import sys, json
print(json.dumps(json.load(open(sys.argv[1])), indent=2, sort_keys=True))' "$body" 2>/dev/null || cat "$body"
}



# -----------------------------------------------------------------------------
#
# v2Send <verb> <path and query> <payload> [header...] - an NGSIv2 POST, PATCH or PUT with a body, printed as v2Get
#                                                       prints: the body is JSON unless a Content-Type header is given
#
v2Send() {
  local hdr="$V2_TEST_DIR/v2Send.headers" body="$V2_TEST_DIR/v2Send.body" code verb="$1" path="$2" payload="$3" h
  local -a hV=()
  local ct='Content-Type: application/json'

  shift 3
  for h in "$@"; do
    case "${h,,}" in content-type:*) ct="$h";; *) hV+=(-H "$h");; esac
  done

  code=$(curl -s -o "$body" -D "$hdr" -w '%{http_code}' -X "$verb" -H "$ct" "${hV[@]}" --data-binary "$payload" "localhost:$V2_PORT/v2/$path")
  echo "$code"
  tr -d '\r' < "$hdr" | command grep -i '^Content-Type:' | sort
  python3 -c 'import sys, json
print(json.dumps(json.load(open(sys.argv[1])), indent=2, sort_keys=True))' "$body" 2>/dev/null || cat "$body"
}



# -----------------------------------------------------------------------------
#
# v2Line <verb> <path and query> [payload] [header...] - an NGSIv2 request, its answer in one line: the status code, then an
#                                                      error as "<error>: <description>" and any other body as JSON with
#                                                      sorted members. No payload (or an empty one): no body is sent
#
v2Line() {
  local body="$V2_TEST_DIR/v2Line.body" code verb="$1" path="$2" payload="$3" h
  local -a aV=()
  local ct='Content-Type: application/json'

  shift $(($# < 3 ? $# : 3))
  for h in "$@"; do
    case "${h,,}" in content-type:*) ct="$h";; *) aV+=(-H "$h");; esac
  done
  [ -n "$payload" ] && aV+=(-H "$ct" --data-binary "$payload")

  : > "$body"
  code=$(curl -s -g -o "$body" -w '%{http_code}' -X "$verb" "${aV[@]}" "localhost:$V2_PORT/v2/$path")
  python3 -c 'import sys, json
text = open(sys.argv[2]).read()
try:
  body = json.loads(text)
  if isinstance(body, dict) and sorted(body) == [ "description", "error" ]:
    text = body["error"] + ": " + body["description"]
  else:
    text = json.dumps(body, sort_keys=True)
except ValueError:
  pass
print((sys.argv[1] + " " + text).rstrip())' "$code" "$body"
}


# -----------------------------------------------------------------------------
#
# v2Step <title> - a step's title, underlined, an empty line above it
#
v2Step() {
  echo
  echo "$1"
  printf '%*s\n' "${#1}" '' | tr ' ' '='
}



# -----------------------------------------------------------------------------
#
# ldGet <path and query> [tenant] - an NGSI-LD GET (no Link: the default user @context), its body printed as v2Get
#                                   prints it
#
ldGet() {
  local body="$V2_TEST_DIR/ldGet.body"

  curl -s -o "$body" -w '%{http_code}\n' "localhost:$V2_PORT/ngsi-ld/v1/$1" ${2:+-H "NGSILD-Tenant: $2"}
  python3 -c 'import sys, json
print(json.dumps(json.load(open(sys.argv[1])), indent=2, sort_keys=True))' "$body" 2>/dev/null || cat "$body"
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


# -----------------------------------------------------------------------------
#
# receiverStart [corTestClient options] - the notification receiver (corTestClient) on V2_RCV_PORT: it keeps every
#                                         request it is sent; with --mqttPort <port> --mqttTopic <topic> also every
#                                         message published to the topic (verb MQTT, url = the topic)
#
# With --mqttPort it returns once the subscription is acknowledged (/mqttReady answers 1): a message published to a
# topic with no subscriber yet is discarded, not queued.
#
receiverStart() {
  receiverStop
  mkdir -p "$V2_TEST_DIR"

  "$V2_RECEIVER" --port "$V2_RCV_PORT" "$@" > "$V2_TEST_DIR/receiver.log" 2>&1 &
  echo $! > "$V2_TEST_DIR/receiver.pid"

  local i
  for ((i = 0; i < 50; i++)); do
    curl -s -o /dev/null "localhost:$V2_RCV_PORT/count" && break
    sleep 0.1
  done

  if ((i == 50)); then
    echo "no notification receiver on port $V2_RCV_PORT - $V2_TEST_DIR/receiver.log:" >&2
    head -5 "$V2_TEST_DIR/receiver.log" >&2
    return 1
  fi

  case " $* " in
    *" --mqttPort "*)
      #
      # 8 s: longer than corTestClient's own 5 s connect deadline, so its reason is what shows
      #
      for ((i = 0; i < 80; i++)); do
        [ "$(curl -s "localhost:$V2_RCV_PORT/mqttReady")" == "1" ] && return 0
        sleep 0.1
      done
      echo "the notification receiver has no MQTT subscription - $V2_TEST_DIR/receiver.log:" >&2
      head -5 "$V2_TEST_DIR/receiver.log" >&2
      return 1
      ;;
  esac

  return 0
}


# -----------------------------------------------------------------------------
#
# receiverStop - stop the receiver receiverStart started
#
receiverStop() {
  pidStop "$V2_TEST_DIR/receiver.pid"
}


# -----------------------------------------------------------------------------
#
# receiverWait <n> - returns once the receiver has n requests (5 seconds at most)
#
receiverWait() {
  local i
  for ((i = 0; i < 50; i++)); do
    [ "$(curl -s "localhost:$V2_RCV_PORT/count")" -ge "$1" ] 2>/dev/null && return 0
    sleep 0.1
  done
  return 0
}


# -----------------------------------------------------------------------------
#
# receiverDump - the requests the receiver has (a dump empties it): for each, its verb, path and query, the headers a
#                notification is told by (Content-Type, NGSIv2's and NGSI-LD's, any X-...), and the body: JSON with sorted
#                members, a text as it is
#
receiverDump() {
  curl -s "localhost:$V2_RCV_PORT/dump" > "$V2_TEST_DIR/receiver.dump"

  python3 -c 'import sys, json
shown = ("content-type", "ngsiv2-attrsformat", "fiware-service", "fiware-servicepath", "link", "ngsild-tenant", "ngsild-attribute-format")
for request in json.load(open(sys.argv[1])):
  params = request.get("params", {})
  print(request["verb"], request["url"] + (("?" + "&".join(k + "=" + v for k, v in params.items())) if params else ""))
  for name in sorted(request["headers"], key=str.lower):
    if (name.lower() in shown) or name.lower().startswith("x-"):
      print(name + ": " + request["headers"][name])
  if "body" not in request:
    print("(no body)")
  elif isinstance(request["body"], str):
    print(request["body"])
  else:
    print(json.dumps(request["body"], indent=2, sort_keys=True))' "$V2_TEST_DIR/receiver.dump"
}
