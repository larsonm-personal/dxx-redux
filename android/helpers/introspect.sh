#!/usr/bin/env bash
# introspect.sh - grab game/setup state from a running DXX-Redux Android emulator
# Usage:
#   ./android/helpers/introspect.sh            # pretty-print full game state
#   ./android/helpers/introspect.sh raw        # raw JSON (no formatting)
#   ./android/helpers/introspect.sh menu       # show only the menu section
#   ./android/helpers/introspect.sh player     # show only the player section
#   ./android/helpers/introspect.sh position   # show only the position section
#   ./android/helpers/introspect.sh console    # show recent con_printf output (ring buffer)
#   ./android/helpers/introspect.sh setup      # dump SetupActivity state (files, readiness, downloads)
#   ./android/helpers/introspect.sh setup raw  # raw JSON from SetupActivity
#   ./android/helpers/introspect.sh autolog    # dump automation step log (automation_log.jsonl)
#   ./android/helpers/introspect.sh autoresult # dump automation result (automation_result.json)
#   ./android/helpers/introspect.sh autoresult raw # print the stored result without formatting

set -euo pipefail

source "$(cd "$(dirname "$0")" && pwd)/adb.sh"

mode=${1:-}
case "$mode" in
autolog) file=automation_log.jsonl ;;
autoresult) file=automation_result.json ;;
setup)
    file=setup_introspect.json
    app_broadcast com.dxxredux.SETUP_INTROSPECT
    sleep 1
    ;;
*)
    file=introspect.json
    app_broadcast com.dxxredux.INTROSPECT
    sleep 1
    ;;
esac
json=$(app_file "$file") || {
    echo "ERROR: Could not read $file for $PACKAGE" >&2
    exit 1
}

case "$mode" in
autolog | raw) printf '%s\n' "$json" ;;
framebuffer)
    echo "center: $(grep -om1 '"framebuffer_sample":"[^"]*"' <<<"$json")"
    echo "avg:    $(grep -om1 '"framebuffer_avg":"[^"]*"' <<<"$json")"
    ;;
menu | player | position | console)
    if python=$(find_python3); then
        "$python" -c '
import json, sys
value = json.load(sys.stdin).get(sys.argv[1])
print("(not present in current state)" if value is None else json.dumps(value, indent=2))
' "$mode" <<<"$json"
    elif command -v jq &>/dev/null; then
        jq --arg key "$mode" '.[$key] | if . == null then "(not present in current state)" else . end' <<<"$json"
    else
        echo "(install python3 or jq to extract fields)" >&2
        printf '%s\n' "$json"
    fi
    ;;
*)
    if [[ ${2:-} == raw ]]; then
        printf '%s\n' "$json"
    elif python=$(find_python3); then
        "$python" -m json.tool <<<"$json"
    elif command -v jq &>/dev/null; then
        jq . <<<"$json"
    else
        printf '%s\n' "$json"
    fi
    ;;
esac

if [[ -t 0 && -t 1 && ${CALLED_FROM_SCRIPT:-0} != 1 ]]; then
    printf '\nPress any key to exit...\n'
    read -r -n1 -s
fi
