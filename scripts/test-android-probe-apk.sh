#!/usr/bin/env bash
set -euo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
sdk=${ANDROID_SDK_ROOT:-${ANDROID_HOME:-$HOME/Android/Sdk}}
adb=${ADB:-$sdk/platform-tools/adb}
out=${1:-$repo/build/quest}
apk=$out/runtime-probe.apk
component=com.cpstest.splatquest.probe/.RuntimeProbeActivity

if [[ ! -f $apk ]]; then
    echo "Missing $apk. Run scripts/build-android-probe-apk.sh first." >&2
    exit 1
fi

"$adb" install -r "$apk"
stamp=$("$adb" shell "date '+%m-%d %H:%M:%S.%3N'" | tr -d '\r')
timeout 20 "$adb" shell am start -S -n "$component"

log=$out/quest-3s-apk.log
for ((attempt = 0; attempt < 20; ++attempt)); do
    "$adb" logcat -d -T "$stamp" -v brief 'RebrewURuntimeProbe:V' 'SDL:V' 'AndroidRuntime:E' '*:S' > "$log"
    result=$(< "$log")
    if [[ $result == *'Native PowerPC recompilation and dispatch passed'* &&
          $result == *'Vulkan swapchain, presented pixel readback and overlay passed'* ]]; then
        cat "$log"
        exit 0
    fi
    if [[ $result == *'Vulkan present test failed'* || $result == *'Android probe failed'* ]]; then
        cat "$log" >&2
        exit 1
    fi
    sleep 1
done

cat "$log" >&2
echo 'No test result. Check that the headset is awake and its system dialogs are closed.' >&2
exit 1
