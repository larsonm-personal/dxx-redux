#!/usr/bin/env bash
#
# run_automation.sh - Push and execute automation test scripts on Android.
#
# Usage:
#   ./android/helpers/run_automation.sh                          # probe the running game
#   ./android/helpers/run_automation.sh script.jsonc [more ...]  # raw engine steps
#   ./android/helpers/run_automation.sh --watch script.json      # run + keep tailing logcat
#
# Use android/run_all_tests.ps1 for game_scripts, including tests that
# need launcher steps, parameter expansion or a multiplayer test owner.
#
# The script runs in an already started game. The result file survives a
# game exit and identifies the run even when the previous result is present.
# Exit code 0 = all tests pass, 1 = at least one test failed.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
GAME_SCRIPTS_DIR="$SCRIPT_DIR/../game_scripts"
TIMEOUT_SEC=120
WATCH=false
SCRIPTS=()

catalog_usage() {
    echo "Use android/run_all_tests.ps1 for catalog tests (-Filter selects a test)." >&2
    echo "This helper sends raw steps to an already running game." >&2
    exit 1
}

for arg in "$@"; do
    case "$arg" in
    --watch | -w) WATCH=true ;;
    --all | -a) catalog_usage ;;
    *)
        # Check the whole batch before sending its first step, including
        # relative paths to tests in the project catalog.
        if [[ ${arg##*/} == test_*.jsonc && $arg -ef "$GAME_SCRIPTS_DIR/${arg##*/}" ]]; then catalog_usage; fi
        SCRIPTS+=("$arg")
        ;;
    esac
done

if [[ ${#SCRIPTS[@]} == 0 ]]; then
    SCRIPTS=("$SCRIPT_DIR/live_game_probe.jsonc")
fi

for script in "${SCRIPTS[@]}"; do
    if [[ ! -f $script || ! -r $script ]]; then
        echo "ERROR: Cannot read script: $script" >&2
        exit 1
    fi
done

source "$SCRIPT_DIR/adb.sh"
python=$(find_python3) || {
    echo "ERROR: Python 3 is needed to check automation result files" >&2
    exit 1
}

# Match Test-AutomationResultComplete in test_helpers.ps1
result_status() {
    "$python" -c '
import json, sys
data = json.load(sys.stdin)
done = data.get("steps_completed")
total = data.get("total_steps")
if data.get("run_id") != sys.argv[1] or data.get("result") == "LAUNCHER_CONTINUE":
    print("WAIT")
elif data.get("result") == "PASS" and type(done) is int and type(total) is int and done == total > 0:
    print("PASS")
else:
    print("FAIL")
' "$1"
}

run_single_test() (
    local script=$1 run_id="shell-$$-$RANDOM-$RANDOM"
    local remote="files/$run_id.jsonc" report status start running
    echo "TEST: ${script##*/}"
    # Use a unique file inside this installation. No intermediate shared copy.
    trap '"$ADB" shell run-as "$PACKAGE" rm -f "$remote" >/dev/null 2>&1 || true' EXIT
    if ! "$ADB" shell -T run-as "$PACKAGE" tee "$remote" <"$script" >/dev/null; then
        echo "ERROR: Could not transfer $script" >&2
        return 1
    fi
    if ! app_broadcast com.dxxredux.AUTOMATE --es script "${remote#files/}" --es run_id "$run_id"; then
        echo "ERROR: Could not start $script" >&2
        return 1
    fi

    start=$SECONDS
    while ((SECONDS - start < TIMEOUT_SEC)); do
        # Read the saved result after checking the process. The game can finish between ADB calls
        running=true
        "$ADB" shell pidof "$PACKAGE:game" >/dev/null 2>&1 || running=false
        report=$(app_file automation_result.json 2>/dev/null) || report=
        if [[ $report == *"$run_id"* ]]; then
            status=$(result_status "$run_id" <<<"$report") || status=FAIL
            case "$status" in
            PASS)
                echo "  RESULT: PASS"
                return 0
                ;;
            FAIL)
                echo "  RESULT: FAIL $report" >&2
                break
                ;;
            esac
        fi
        if ! $running; then
            echo "  Game exited without a matching result" >&2
            break
        fi
        sleep 1
    done
    if ((SECONDS - start >= TIMEOUT_SEC)); then
        echo "  RESULT: TIMEOUT after ${TIMEOUT_SEC}s" >&2
    fi
    app_file automation_log.jsonl 2>/dev/null | tail -n 5 >&2 || true
    return 1
)

echo "=== DXX-Redux Test Runner ==="
failed_names=()
for script in "${SCRIPTS[@]}"; do
    if ! run_single_test "$script"; then
        failed_names+=("${script##*/}")
    fi
done

total=${#SCRIPTS[@]}
failed=${#failed_names[@]}
if ((failed)); then
    echo "TESTS FAILED: $failed of $total"
    printf '  FAIL: %s\n' "${failed_names[@]}"
else
    echo "ALL TESTS PASS ($total/$total)"
fi

if $WATCH; then "$ADB" logcat -s "DXX-Automate:*"; fi
((failed == 0))
