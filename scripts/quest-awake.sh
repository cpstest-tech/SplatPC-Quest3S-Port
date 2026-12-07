#!/usr/bin/env bash
# Keeps the Quest awake on the desk: screen always on, no screen timeout, proximity sensor
# overridden (the headset behaves as if worn), low brightness. Run once: the settings persist,
# and the proximity override lasts until a reboot or `scripts/quest-awake.sh off`.
#
#   scripts/quest-awake.sh        # keep awake
#   scripts/quest-awake.sh off    # give the proximity sensor back to the headset
set -euo pipefail

serial=${QUEST_SERIAL:-340YC10G8B09ZC}
adb=(adb -s "$serial")

if [[ ${1:-} == off ]]; then
    "${adb[@]}" shell am broadcast -a com.oculus.vrpowermanager.automation_disable > /dev/null
    echo "quest-awake: proximity sensor released"
    exit 0
fi

"${adb[@]}" wait-for-device
"${adb[@]}" shell svc power stayon true
"${adb[@]}" shell settings put system screen_off_timeout 2147483647
"${adb[@]}" shell settings put system screen_brightness "${BRIGHTNESS:-30}"
"${adb[@]}" shell am broadcast -a com.oculus.vrpowermanager.prox_close > /dev/null
echo "quest-awake: $serial stays awake until reboot"
