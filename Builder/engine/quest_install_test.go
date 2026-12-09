package engine

import (
	"archive/tar"
	"bytes"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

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
