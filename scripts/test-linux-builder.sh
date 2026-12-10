#!/usr/bin/env bash
set -euo pipefail

if [[ ${1:-} != --inside-x11 ]]; then
    work=$(mktemp -d)
    trap 'rm -rf -- "$work"' EXIT
    xvfb-run -a -s '-screen 0 1280x800x24' bash "$0" --inside-x11 "$work"
    exit
fi

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
work=$2
export XDG_CONFIG_HOME=$work/config XDG_DATA_HOME=$work/data XDG_CACHE_HOME=$work/cache
mkdir -p "$XDG_CONFIG_HOME" "$XDG_DATA_HOME" "$XDG_CACHE_HOME"
export XDG_SESSION_TYPE=x11 LIBGL_ALWAYS_SOFTWARE=1 APPIMAGE_EXTRACT_AND_RUN=1 TMPDIR=$work
unset WAYLAND_DISPLAY WAYLAND_SOCKET FYNE_PLATFORM

setsid "$repo/SplatQuest-Builder-x86_64.AppImage" > "$work/builder.log" 2>&1 &
builder=$!
# Stop the whole process group and wait for every member: the AppImage runtime's children
# still clean up their extraction inside $work after the leader exits.
stop_builder() {
    kill -- "-$builder" 2> /dev/null || true
    wait "$builder" 2> /dev/null || true
    for ((i = 0; i < 100; i++)); do
        kill -0 -- "-$builder" 2> /dev/null || return 0
        sleep 0.1
    done
    kill -KILL -- "-$builder" 2> /dev/null || true
    sleep 0.5
}
trap stop_builder EXIT
if ! timeout 45s xdotool search --sync --onlyvisible --name '^SplatQuest - Quest Installer( - .+)?$' > /dev/null; then
    cat "$work/builder.log" >&2
    exit 1
fi
echo 'Opened the AppImage installer on X11.'
