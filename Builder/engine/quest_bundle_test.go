package engine

import (
	"archive/zip"
	"context"
	"encoding/json"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func writeBundleFixture(t *testing.T, dir, name, content string) {
	t.Helper()
	path := filepath.Join(dir, filepath.FromSlash(name))
	if err := os.MkdirAll(filepath.Dir(path), 0755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(path, []byte(content), 0600); err != nil {
		t.Fatal(err)
	}
}

func TestQuestBundleRoundTrip(t *testing.T) {
	ctx := context.Background()
	source := t.TempDir()
	writeBundleFixture(t, source, "meta/meta.xml", "<menu><title_version>288</title_version></menu>")
	writeBundleFixture(t, source, "content/Pack/Static.pack", "fixture game data")
	writeBundleFixture(t, source, questBundleLibrary, "fixture game library")
	writeBundleFixture(t, source, "save/save.dat", "private save")
	writeBundleFixture(t, source, "settings.ini", "private settings")
	writeBundleFixture(t, source, "code/Gambit.rpx", "original executable")
	hash, err := fileHash(filepath.Join(source, questBundleLibrary))
	if err != nil {
		t.Fatal(err)
	}
	compat := questCompatibility{ABI: strings.Repeat("a", 64), Codegen: strings.Repeat("b", 64), Region: "EUR", Revision: 288}
	descriptor, err := json.Marshal(questGameDescriptor{compat, hash})
	if err != nil {
		t.Fatal(err)
	}
	writeBundleFixture(t, source, questBundleDescriptor, string(descriptor))

	bundle, err := ExportQuestBundle(ctx, source, t.TempDir())
	if err != nil {
		t.Fatal(err)
	}
	if err := CheckQuestBundle(bundle); err != nil {
		t.Fatal(err)
	}
	archive, err := zip.OpenReader(bundle)
	if err != nil {
		t.Fatal(err)
	}
	defer archive.Close()
	if len(archive.File) != 4 {
		t.Fatalf("ZIP includes %d files, want the four game payload files", len(archive.File))
	}

	destination := t.TempDir()
	writeBundleFixture(t, destination, "content/old.pack", "old game data")
	writeBundleFixture(t, destination, "save/save.dat", "recipient save")
	otherRuntime := compat
	otherRuntime.ABI = strings.Repeat("c", 64)
	if err := importQuestBundle(ctx, bundle, destination, otherRuntime); err == nil {
		t.Fatal("an incompatible runtime should reject the ZIP")
	}
	if _, err := os.Stat(filepath.Join(destination, "content", "old.pack")); err != nil {
		t.Fatalf("incompatible import changed existing files: %v", err)
	}
	if err := importQuestBundle(ctx, bundle, destination, compat); err != nil {
		t.Fatal(err)
	}
	if _, err := os.Stat(filepath.Join(destination, "content", "old.pack")); !os.IsNotExist(err) {
		t.Fatalf("stale game data remains: %v", err)
	}
	for name, want := range map[string]string{
		"content/Pack/Static.pack": "fixture game data",
		questBundleLibrary:         "fixture game library",
		"save/save.dat":            "recipient save",
	} {
		got, err := os.ReadFile(filepath.Join(destination, filepath.FromSlash(name)))
		if err != nil || string(got) != want {
			t.Errorf("%s = %q, %v; want %q", name, got, err, want)
		}
	}
}

func TestQuestBundleRejectsUnsafePaths(t *testing.T) {
	for _, path := range []string{"../game.json", "content/../file", "content/.. /file", "meta/file:stream", "content\\file", "save/save.dat"} {
		if validQuestBundlePath(path) {
			t.Errorf("accepted unexpected path %q", path)
		}
	}
}

func TestQuestBundleDirectoryRenameDenied(t *testing.T) {
	for _, failLater := range []bool{false, true} {
		t.Run(map[bool]string{false: "copy fallback", true: "rollback"}[failLater], func(t *testing.T) {
			staging, destination := t.TempDir(), t.TempDir()
			for _, name := range []string{"content/new.pack", "meta/meta.xml", questBundleLibrary, questBundleDescriptor} {
				writeBundleFixture(t, staging, name, "new")
			}
			writeBundleFixture(t, destination, "content/old.pack", "old")
			writeBundleFixture(t, destination, "save/save.dat", "save")
			denied := 0
			err := replaceQuestBundleFilesWithRename(staging, destination, func(src, dst string) error {
				if filepath.Dir(src) == staging {
					if info, err := os.Stat(src); err == nil && info.IsDir() {
						denied++
						return &os.PathError{Op: "rename", Path: src, Err: os.ErrPermission}
					}
					if failLater && filepath.Base(src) == questBundleLibrary {
						return os.ErrPermission
					}
				}
				return os.Rename(src, dst)
			})
			if (err != nil) != failLater || denied != 0 {
				t.Fatalf("error=%v, denied directory renames=%d", err, denied)
			}
			wantFile := "content/new.pack"
			if failLater {
				wantFile = "content/old.pack"
			}
			if _, err := os.Stat(filepath.Join(destination, wantFile)); err != nil {
				t.Fatal(err)
			}
			if data, err := os.ReadFile(filepath.Join(destination, "save/save.dat")); err != nil || string(data) != "save" {
				t.Fatalf("save changed: %q, %v", data, err)
			}
		})
	}
}

func TestValidQuestInstallReceipt(t *testing.T) {
	digest := strings.Repeat("a", 64)
	game := `{"sha256":"` + digest + `"}`
	for _, test := range []struct {
		name, output string
		want         bool
	}{
		{"verified import", digest + "\n" + game, true},
		{"launcher only", "", false},
		{"missing receipt", game, false},
		{"stale receipt", strings.Repeat("b", 64) + "\n" + game, false},
	} {
		t.Run(test.name, func(t *testing.T) {
			if got := validQuestInstallReceipt(test.output); got != test.want {
				t.Fatalf("validQuestInstallReceipt = %t, want %t", got, test.want)
			}
		})
	}
}
