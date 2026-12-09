package engine

import (
	"context"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"testing"
)

func TestHasInstalledGameUsesTheSelectedQuest(t *testing.T) {
	if runtime.GOOS == "windows" {
		t.Skip("test uses a POSIX ADB stub")
	}
	digest := strings.Repeat("a", 64)
	adb := filepath.Join(t.TempDir(), "adb")
	script := `#!/bin/sh
[ "$1" = "-s" ] && [ "$3" = "shell" ] || exit 1
case "$2:$4" in
    first:dumpsys*|second:dumpsys*|busy:dumpsys*)
        printf '.HubActivity\nversionCode=1\n'
        ;;
    first:if*)
        printf '%s\n%s\n' '` + digest + `' '{"sha256":"` + digest + `"}'
        ;;
    second:if*|busy:if*)
        ;;
    missing:dumpsys*)
        printf 'Unable to find package\n'
        ;;
    *)
        exit 1
        ;;
esac
`
	if err := os.WriteFile(adb, []byte(script), 0755); err != nil {
		t.Fatal(err)
	}
	for serial, want := range map[string]bool{"first": true, "second": false, "busy": false, "missing": false} {
		device := QuestDevice{ADB: adb, Serial: serial, Model: "Quest 3S"}
		got, err := device.HasInstalledGame(context.Background())
		if err != nil || got != want {
			t.Errorf("%s installed = %t, %v; want %t", serial, got, err, want)
		}
	}
}
