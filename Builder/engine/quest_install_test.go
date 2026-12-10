package engine

import (
	"archive/tar"
	"bytes"
	"context"
	"fmt"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"testing"
)

func TestQuestContentTransferRepairsAndResumes(t *testing.T) {
	if runtime.GOOS != "linux" {
		t.Skip("the fake ADB uses Linux filesystem tools")
	}
	root, source, backup := t.TempDir(), t.TempDir(), t.TempDir()
	for _, file := range []struct{ base, path, text string }{
		{source, "content/keep.bin", "unchanged"},
		{source, "content/repair.bin", "complete"},
		{source, "content/retry.bin", "staged"},
		{source, "meta/meta.xml", "metadata"},
		{root, "content/keep.bin", "unchanged"},
		{root, "content/repair.bin", "damaged!"},
		{root, ".install/next/content/retry.bin", "staged"},
		{root, "meta/meta.xml", "metadata"},
		{root, "save/slot", "progress"},
	} {
		name := filepath.Join(file.base, file.path)
		if err := os.MkdirAll(filepath.Dir(name), 0755); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(name, []byte(file.text), 0600); err != nil {
			t.Fatal(err)
		}
	}
	adb := filepath.Join(t.TempDir(), "adb")
	logFile := filepath.Join(t.TempDir(), "pushes.txt")
	t.Setenv("TEST_QUEST_ROOT", root)
	t.Setenv("TEST_QUEST_REMOTE", questRoot)
	t.Setenv("TEST_QUEST_PUSHES", logFile)
	script := `#!/bin/bash
set -eu
shift 2
case "$1" in
  shell)
    if [[ $2 = 'df -k /sdcard' ]]; then
        printf 'Filesystem 1K-blocks Used Available Use%% Mounted on\n/dev/test 30000000 0 30000000 0%% /sdcard\n'
    else
        if [[ $2 = 'sh '* ]]; then
            remote=${2#sh }
            remote=${remote#\'}
            remote=${remote%\'}
            remote=${remote//"$TEST_QUEST_REMOTE"/$TEST_QUEST_ROOT}
            sed "s|$TEST_QUEST_REMOTE|$TEST_QUEST_ROOT|g" "$remote" | bash
        else
            bash -c "${2//"$TEST_QUEST_REMOTE"/$TEST_QUEST_ROOT}"
        fi
    fi ;;
  push)
    shift
    target=${!#}
    for source in "${@:1:$#-1}"; do
        destination=$target
        [[ $destination = */ ]] && destination=$destination$(basename -- "$source")
        printf '%s\n' "$destination" >> "$TEST_QUEST_PUSHES"
        cp -- "$source" "${destination//"$TEST_QUEST_REMOTE"/$TEST_QUEST_ROOT}"
    done ;;
esac
`
	if err := os.WriteFile(adb, []byte(script), 0755); err != nil {
		t.Fatal(err)
	}
	device := QuestDevice{ADB: adb, Serial: "test"}
	ctx := context.Background()
	transfer, err := stageQuestContent(ctx, device, source, func(string, string, *WorkProgress) {})
	if err != nil {
		t.Fatal(err)
	}
	read := func(relative string) string {
		t.Helper()
		data, err := os.ReadFile(filepath.Join(root, relative))
		if err != nil {
			t.Fatal(err)
		}
		return string(data)
	}
	if got := read("content/repair.bin"); got != "damaged!" {
		t.Errorf("staging changed the live copy: %q", got)
	}
	if pushes, err := os.ReadFile(logFile); err != nil || string(pushes) != questTransfer+"/content/repair.bin\n" {
		t.Fatalf("expected only the damaged file to be sent again, got %q (%v)", pushes, err)
	}
	if err := transfer.apply(ctx, device, backup); err != nil {
		t.Fatal(err)
	}
	for file, want := range map[string]string{
		"content/repair.bin": "complete", "content/retry.bin": "staged", "save/slot": "progress",
	} {
		if got := read(file); got != want {
			t.Errorf("%s is %q, want %q", file, got, want)
		}
	}
}

func TestParseQuestVersionCode(t *testing.T) {
	cases := map[string]int{
		"Packages:\n    versionCode=10200 minSdk=29 targetSdk=34": 10200,
		"versionCode=7":                    7,
		"no version here":                  0,
		"versionCode=99999999999999999999": 0,
	}
	for input, want := range cases {
		if got := parseQuestVersionCode([]byte(input)); got != want {
			t.Errorf("%q: got %d, want %d", input, got, want)
		}
	}
}

func writeQuestTar(t *testing.T, path string, entries map[string]string) {
	t.Helper()
	var buffer bytes.Buffer
	writer := tar.NewWriter(&buffer)
	for name, body := range entries {
		if err := writer.WriteHeader(&tar.Header{Name: name, Mode: 0600, Size: int64(len(body)), Typeflag: tar.TypeReg}); err != nil {
			t.Fatal(err)
		}
		if _, err := writer.Write([]byte(body)); err != nil {
			t.Fatal(err)
		}
	}
	if err := writer.Close(); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(path, buffer.Bytes(), 0600); err != nil {
		t.Fatal(err)
	}
}

func TestUnpackQuestSaves(t *testing.T) {
	dir := t.TempDir()
	archive := filepath.Join(dir, "a.tar")
	writeQuestTar(t, archive, map[string]string{"online_identity.ini": "id", "save/slot0": "data"})
	if err := unpackQuestSaves(archive, dir); err != nil {
		t.Fatal(err)
	}
	if data, err := os.ReadFile(filepath.Join(dir, "development", "online_identity.ini")); err != nil || string(data) != "id" {
		t.Fatalf("credentials not unpacked: %q, %v", data, err)
	}
}

func TestUnpackQuestSavesRejectsEscapes(t *testing.T) {
	for _, name := range []string{"../evil", "other/file", "/abs/save"} {
		dir := t.TempDir()
		archive := filepath.Join(dir, "a.tar")
		writeQuestTar(t, archive, map[string]string{name: "x"})
		if err := unpackQuestSaves(archive, dir); err == nil {
			t.Errorf("accepted entry %q", name)
		}
	}
}

func TestParseDfAvailableKB(t *testing.T) {
	cases := []struct {
		name, output string
		want         uint64
		ok           bool
	}{
		{"normal", "Filesystem 1K-blocks Used Available Use% Mounted on\n/dev/fuse 230000000 100000000 129999000 44% /storage/emulated\n", 129999000, true},
		{"wrapped name", "Filesystem 1K-blocks Used Available Use% Mounted on\n/dev/very/long/name\n 230000000 100000000 129999000 44% /storage\n", 129999000, true},
		{"empty", "", 0, false},
		{"header only", "Filesystem 1K-blocks Used Available Use% Mounted on\n", 0, false},
		{"garbage", "df: /sdcard: No such file\nfoo\n", 0, false},
	}
	for _, c := range cases {
		got, ok := parseDfAvailableKB(c.output)
		if ok != c.ok || got != c.want {
			t.Errorf("%s: got %d, %v; want %d, %v", c.name, got, ok, c.want, c.ok)
		}
	}
}

func TestPickQuestDeviceStates(t *testing.T) {
	model := func(string) string { return "Quest 3S" }
	for line, want := range map[string]string{
		"abc offline":                          "not responding",
		"abc no permissions (user in plugdev)": "udev",
		"abc unauthorized":                     "USB debugging",
		"":                                     "connect an awake Quest",
	} {
		if _, err := pickQuestDevice("adb", line+"\n", "", model); err == nil || !strings.Contains(err.Error(), want) {
			t.Errorf("%q: got %v, want mention of %q", line, err, want)
		}
	}
	two := "a device\nb device\n"
	if _, err := pickQuestDevice("adb", two, "", model); err == nil || !strings.Contains(err.Error(), "more than one") {
		t.Errorf("two headsets: %v", err)
	}
	if d, err := pickQuestDevice("adb", two, "b", model); err != nil || d.Serial != "b" {
		t.Errorf("serial selection: %+v %v", d, err)
	}
}

func TestPushTreeSendsBatches(t *testing.T) {
	if runtime.GOOS != "linux" {
		t.Skip("the fake ADB uses Linux filesystem tools")
	}
	local, remote := t.TempDir(), t.TempDir()
	var files []transferFile
	for i := 0; i < 70; i++ {
		dir := "content/a"
		if i%2 == 1 {
			dir = "content/b c"
		}
		name := fmt.Sprintf("%s/file%02d.bin", dir, i)
		if err := os.MkdirAll(filepath.Join(local, filepath.FromSlash(dir)), 0755); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(filepath.Join(local, filepath.FromSlash(name)), []byte(name), 0600); err != nil {
			t.Fatal(err)
		}
		size := int64(len(name))
		if i == 0 {
			size = questPushBytes // reported size: this file fills a batch alone
		}
		files = append(files, transferFile{name, size})
	}
	adb := filepath.Join(t.TempDir(), "adb")
	calls := filepath.Join(t.TempDir(), "calls.txt")
	t.Setenv("TEST_CALLS", calls)
	script := `#!/bin/bash
set -eu
shift 2
case "$1" in
  shell) echo shell >> "$TEST_CALLS"; bash -c "$2" ;;
  push)
    shift
    echo "push $(($# - 1))" >> "$TEST_CALLS"
    target=${!#}
    for source in "${@:1:$#-1}"; do cp -- "$source" "$target"; done ;;
esac
`
	if err := os.WriteFile(adb, []byte(script), 0755); err != nil {
		t.Fatal(err)
	}
	device := QuestDevice{ADB: adb, Serial: "test"}
	sent := 0
	if err := device.pushTree(context.Background(), local, remote, files, func(transferFile) { sent++ }); err != nil {
		t.Fatal(err)
	}
	if sent != len(files) {
		t.Fatalf("reported %d of %d files", sent, len(files))
	}
	for _, file := range files {
		data, err := os.ReadFile(filepath.Join(remote, filepath.FromSlash(file.path)))
		if err != nil || string(data) != file.path {
			t.Fatalf("%s did not arrive: %q %v", file.path, data, err)
		}
	}
	log, err := os.ReadFile(calls)
	if err != nil {
		t.Fatal(err)
	}
	// One mkdir; folder a: the big file alone, then 32 + 2; folder "b c": 32 + 3.
	if got, want := strings.TrimSpace(string(log)), "shell\npush 1\npush 32\npush 2\npush 32\npush 3"; got != want {
		t.Fatalf("adb calls:\n%s\nwant:\n%s", got, want)
	}
}

func TestPruneQuestBackupsKeepsTheNewest(t *testing.T) {
	base := t.TempDir()
	var names []string
	for day := 1; day <= 13; day++ {
		name := fmt.Sprintf("2026-12-%02d-120000-%d", day, day)
		names = append(names, name)
		if err := os.Mkdir(filepath.Join(base, name), 0700); err != nil {
			t.Fatal(err)
		}
	}
	if err := os.Mkdir(filepath.Join(base, "my backup"), 0700); err != nil {
		t.Fatal(err)
	}
	pruneQuestBackups(base, filepath.Join(base, names[12]), t.Logf)
	for i, name := range names {
		_, err := os.Stat(filepath.Join(base, name))
		if kept := err == nil; kept != (i >= 13-questBackupsKept) {
			t.Errorf("%s kept=%v", name, kept)
		}
	}
	if _, err := os.Stat(filepath.Join(base, "my backup")); err != nil {
		t.Errorf("a folder the Builder did not make was deleted: %v", err)
	}
}
