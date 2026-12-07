#!/usr/bin/env bash
# Keeps the Quest awake on the desk: screen always on, no screen timeout, proximity sensor
# overridden (the headset behaves as if worn), low brightness, and the CPU held at level 8
# (2.36 GHz on the game's three cores; 10 minutes in the plaza stayed at thermal status 0).
# Run once: the settings persist, the proximity override and the CPU level last until a reboot
# or `scripts/quest-awake.sh off`.
#
#   scripts/quest-awake.sh              # keep awake, CPU level 8
#   CPU_LEVEL= scripts/quest-awake.sh   # keep awake, Meta's CPU levels
#   scripts/quest-awake.sh off          # give the proximity sensor and the CPU level back
set -euo pipefail

serial=${QUEST_SERIAL:-340YC10G8B09ZC}
adb=(adb -s "$serial")

if [[ ${1:-} == off ]]; then
    "${adb[@]}" shell am broadcast -a com.oculus.vrpowermanager.automation_disable > /dev/null
    "${adb[@]}" shell "setprop debug.oculus.cpuLevel ''"
    echo "quest-awake: proximity sensor and CPU level released"
    exit 0
fi

"${adb[@]}" wait-for-device
"${adb[@]}" shell svc power stayon true
"${adb[@]}" shell settings put system screen_off_timeout 2147483647
"${adb[@]}" shell settings put system screen_brightness "${BRIGHTNESS:-30}"
"${adb[@]}" shell am broadcast -a com.oculus.vrpowermanager.prox_close > /dev/null
cpu_level=${CPU_LEVEL-8}
"${adb[@]}" shell "setprop debug.oculus.cpuLevel '$cpu_level'"
echo "quest-awake: $serial stays awake until reboot${cpu_level:+, CPU level $cpu_level}"
