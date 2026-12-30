#!/usr/bin/env bash
# Exercise the two shell entry points without an Android SDK or a device
set -euo pipefail
helpers="$(cd "$(dirname "$0")/../helpers" && pwd)"
state=$(mktemp)
trap 'rm -f -- "$state"' EXIT
export state
export ADB=fixture_adb DXX_TEST_PACKAGE=com.dxxredux.app.ci

fixture_adb() {
    local package=$DXX_TEST_PACKAGE
    case "$*" in
    "shell run-as $package cat files/automation_log.jsonl") echo '{"step":1}' ;;
    "shell run-as $package cat files/automation_result.json")
        if [[ ! -s $state ]]; then
            echo '{"result":"PASS"}'
        else
            local run exited
            read -r run exited <"$state"
            if [[ ${EXIT_ON_RESULT:-} && ! $exited ]]; then run=previous; fi
            if [[ ${STALE_RESULT:-} ]]; then run=previous; fi
            echo "{\"run_id\":\"$run\",\"result\":\"PASS\",\"steps_completed\":${STEPS:-2},\"total_steps\":2}"
        fi
        ;;
    "shell am broadcast -p $package -a com.dxxredux.INTROSPECT") ;;
    "shell run-as $package cat files/introspect.json") echo '{"menu":false}' ;;
    "shell am broadcast -p $package -a com.dxxredux.SETUP_INTROSPECT") ;;
    "shell run-as $package cat files/setup_introspect.json") echo '{"ready":true}' ;;
    "shell -T run-as $package tee files/"*)
        if [[ ${FAIL_UPLOAD:-} ]]; then return 1; fi
        local script
        script=$(cat)
        [[ $script == *'"introspect"'* && $script != *'"_info"'* ]] || return 1
        ;;
    "shell am broadcast -p $package -a com.dxxredux.AUTOMATE "*)
        if [[ ${FAIL_BROADCAST:-} ]]; then return 1; fi
        echo "${!#}" >"$state"
        ;;
    "shell run-as $package rm -f files/"*) ;;
    "shell pidof $package:game")
        if [[ ${STALE_RESULT:-} ]]; then return 1; fi
        if [[ ${EXIT_ON_RESULT:-} ]]; then
            # The game publishes its final result and exits between two ADB calls
            printf '%s exited\n' "$(cat "$state")" >"$state"
            return 1
        fi
        echo 42
        ;;
    "logcat -d"*) echo 'SCRIPT_RESULT: PASS' ;;
    *)
        echo "Unexpected ADB request: $*" >&2
        return 1
        ;;
    esac
}
export -f fixture_adb

# Reading a saved file must also work after the game exits, without a broadcast
[[ $(bash "$helpers/introspect.sh" autolog </dev/null) == '{"step":1}' ]]
[[ $(bash "$helpers/introspect.sh" autoresult raw </dev/null) == '{"result":"PASS"}' ]]
[[ $(bash "$helpers/introspect.sh" setup raw </dev/null) == '{"ready":true}' ]]

[[ $(bash "$helpers/introspect.sh" menu </dev/null) == false ]]

batch() {
    local script="$helpers/live_game_probe.jsonc"
    bash "$helpers/run_automation.sh" "$script" "$script"
}

# A live broadcast cannot provision the game or expand catalog variables.
for request in --all -a "$helpers/../game_scripts/test_launch_to_automap.jsonc" "$helpers/../game_scripts/test_coop_host_migration_leave.jsonc"; do
    if report=$(bash "$helpers/run_automation.sh" "$request" 2>&1); then
        echo "Sent a catalog request to a live game: $request" >&2
        exit 1
    fi
    [[ $report == *"run_all_tests.ps1"* && ! -s $state ]]
done
if report=$(bash "$helpers/run_automation.sh" "$helpers/live_game_probe.jsonc" "$state.missing" 2>&1) || [[ -s $state ]]; then
    echo "Started a batch with a missing script" >&2
    exit 1
fi
report=$(bash "$helpers/run_automation.sh")
[[ $report == *"live_game_probe.jsonc"* && $report == *"ALL TESTS PASS (1/1)"* ]]
report=$(EXIT_ON_RESULT=1 bash "$helpers/run_automation.sh")
[[ $report == *"ALL TESTS PASS (1/1)"* ]]
report=$(batch)
[[ $report == *"ALL TESTS PASS (2/2)"* ]]
for error in STEPS=1 STEPS=true STALE_RESULT=1 FAIL_UPLOAD=1 FAIL_BROADCAST=1; do
    export "${error?}"
    if report=$(batch 2>&1); then
        echo "Incorrectly accepted $error" >&2
        exit 1
    fi
    [[ $report == *"TESTS FAILED: 2 of 2"* ]]
    unset "${error%=*}"
done
echo "PASS: stored logs, scoped broadcasts and shell automation batch results"
