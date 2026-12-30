#!/usr/bin/env bash
# Shared by the shell tools for a running game or launcher. ADB honors ANDROID_SERIAL.
PACKAGE=${DXX_TEST_PACKAGE:-com.dxxredux.app}

if [[ -z ${ADB:-} ]]; then
    if command -v adb &>/dev/null; then
        ADB=adb
    else
        for sdk in "${ANDROID_HOME:-}" "${ANDROID_SDK_ROOT:-}" /mnt/c/local/android-sdk /c/local/android-sdk "${LOCALAPPDATA:-}/Android/Sdk"; do
            [[ -n $sdk ]] || continue
            for exe in adb adb.exe; do
                if [[ -x $sdk/platform-tools/$exe ]]; then
                    ADB=$sdk/platform-tools/$exe
                    break 2
                fi
            done
        done
    fi
fi
if [[ -z ${ADB:-} ]]; then
    echo "ERROR: adb not found. Set ADB or add it to PATH" >&2
    exit 1
fi

app_broadcast() {
    "$ADB" shell am broadcast -p "$PACKAGE" -a "$@" >/dev/null
}

app_file() {
    "$ADB" shell run-as "$PACKAGE" cat "files/$1"
}

# Git Bash may find the Windows Store launcher before an installed Python 3
find_python3() {
    local name
    for name in python3 python; do
        case "$(command -v "$name")" in
        "" | */Microsoft/WindowsApps/*) continue ;;
        esac
        if "$name" -c 'import sys; sys.exit(sys.version_info.major != 3)' &>/dev/null; then
            echo "$name"
            return
        fi
    done
    return 1
}
