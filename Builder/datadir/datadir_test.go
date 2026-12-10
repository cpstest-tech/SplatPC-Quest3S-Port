package datadir

import (
	"path/filepath"
	"runtime"
	"testing"
)

func TestRootIsInTheUserCache(t *testing.T) {
	base := t.TempDir()
	t.Setenv("LOCALAPPDATA", base)
	t.Setenv("XDG_CACHE_HOME", base)
	want := filepath.Join(base, "splatquest")
	if runtime.GOOS == "windows" {
		want = filepath.Join(base, "SplatQuest")
	}
	if root, err := Root(); err != nil || root != want {
		t.Fatalf("got %q, %v; want %q", root, err, want)
	}
}
