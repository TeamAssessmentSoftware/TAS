#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="${SA_FUZZ_DIR:-$ROOT/build/fuzz}"
SECS="${1:-60}"

log() { printf '\033[1;32m==>\033[0m %s\n' "$*"; }
die() { printf '\033[1;31m[x]\033[0m %s\n' "$*" >&2; exit 1; }

command -v clang++ >/dev/null 2>&1 || die "clang++ is required, with compiler-rt for libFuzzer"
command -v python3 >/dev/null 2>&1 || die "python3 is required"
mkdir -p "$OUT/crashes"

INC=()
for m in tak cot datapkg nmea mavlink meshtastic js; do INC+=(-I"$ROOT/src/core/$m/include"); done
CXX=(clang++ -std=c++20 -O1 -g -fno-omit-frame-pointer "-fsanitize=fuzzer,address,undefined"
     -fno-sanitize-recover=undefined "${INC[@]}")
TAK=("$ROOT/src/core/tak/src/Event.cpp" "$ROOT/src/core/tak/src/Proto.cpp" "$ROOT/src/core/tak/src/Alerts.cpp")
JS=("$ROOT/src/core/js/src/Number.cpp")

build() {
    local name=$1 def=$2
    shift 2
    "${CXX[@]}" -D"$def" "$ROOT/tests/fuzz/fuzz.cpp" "$@" -o "$OUT/fz-$name" > "$OUT/build-$name.log" 2>&1 \
        || die "building the $name fuzzer failed: $OUT/build-$name.log"
}
log "building with $(clang++ --version | head -1)"
build tak_xml T_TAK_XML "${TAK[@]}" -ltinyxml2
build tak_proto T_TAK_PROTO "${TAK[@]}" -ltinyxml2
build cot T_COT "$ROOT/src/core/cot/src/Cot.cpp" "${JS[@]}" -ltinyxml2
build zip T_ZIP "$ROOT/src/core/datapkg/src/Zip.cpp" "$ROOT/src/core/datapkg/src/DataPackage.cpp" "${TAK[@]}" -ltinyxml2 -lz-ng
build nmea T_NMEA "$ROOT/src/core/nmea/src/Nmea.cpp" "$ROOT/src/core/nmea/src/Decoder.cpp" "${JS[@]}"
build mavlink T_MAVLINK "$ROOT/src/core/mavlink/src/Mavlink.cpp" "$ROOT/src/core/mavlink/src/Geometry.cpp"
build mesh T_MESH "$ROOT/src/core/meshtastic/src/Meshtastic.cpp" -lz

[ -d "$OUT/corpus" ] || python3 -I "$ROOT/tests/fuzz/seeds.py" "$ROOT" "$OUT/corpus" > /dev/null

found=0
for name in tak_xml tak_proto cot zip nmea mavlink mesh; do
    max=8192
    [ "$name" = zip ] && max=65536
    mkdir -p "$OUT/corpus/$name"
    rc=0
    ASAN_OPTIONS=detect_leaks=1:allocator_may_return_null=1 UBSAN_OPTIONS=print_stacktrace=1 \
        "$OUT/fz-$name" -max_total_time="$SECS" -rss_limit_mb=2048 -timeout=10 -max_len=$max -print_final_stats=1 \
        -artifact_prefix="$OUT/crashes/$name-" "$OUT/corpus/$name" > "$OUT/run-$name.log" 2>&1 || rc=$?
    runs=$(sed -nE 's/^stat::number_of_executed_units: *([0-9]+).*/\1/p' "$OUT/run-$name.log" | head -1)
    if [ "$rc" -eq 0 ]; then
        log "$name: ${runs:-?} runs, clean"
    else
        found=1
        printf '\033[1;31m[x]\033[0m %s: %s\n' "$name" "$(grep -m1 -E 'ERROR:|runtime error:' "$OUT/run-$name.log" || echo "exit $rc")" >&2
    fi
done
[ "$found" -eq 0 ] || die "fuzzing found problems; inputs in $OUT/crashes, logs in $OUT/run-*.log"
log "no problems in ${SECS} s per parser"
