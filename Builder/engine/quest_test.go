package engine

import (
	"context"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestPickQuestDevice(t *testing.T) {
	model := func(serial string) string {
		if serial == "quest" {
			return "Quest 3S"
		}
		return "Android Phone"
	}
	device, err := pickQuestDevice("adb", "phone device\nquest device\n", "", model)
	if err != nil || device.Serial != "quest" {
		t.Fatalf("got %+v, %v", device, err)
	}
	if _, err := pickQuestDevice("adb", "quest unauthorized\n", "", model); err == nil || !strings.Contains(err.Error(), "USB debugging") {
		t.Fatalf("wanted authorization instructions, got %v", err)
	}
	if _, err := pickQuestDevice("adb", "phone device\n", "", model); err == nil {
		t.Fatal("selected a phone in place of a Quest")
	}
}

func TestQuestSDKLinksAuthoredGame(t *testing.T) {
	build := os.Getenv("SPLATPC_CI_QUEST_BUILD")
	if build == "" {
		t.Skip("requires the Android CI fixture and runtime SDK")
	}
	cache := t.TempDir()
	t.Setenv("SPLATPC_QUEST_DIST_DIR", filepath.Join(build, "distribution"))
	dist, err := resolveQuestDistribution(context.Background(), cache, t.Logf)
	if err != nil {
		t.Fatal(err)
	}
	manifest, err := filepath.Abs(filepath.Join("..", "..", "Manifest", QuestManifest))
	if err != nil {
		t.Fatal(err)
	}
	output := t.TempDir()
	if err := buildQuestGame(context.Background(), filepath.Join(build, "host-recompiler", "bin", "rebrewu"),
		manifest, filepath.Join(build, "split-fixture"), dist.sdk, output, 2, t.Logf); err != nil {
		t.Fatal(err)
	}
	for _, file := range []string{"libGambit.so", "game.json"} {
		if info, err := os.Stat(filepath.Join(output, file)); err != nil || info.Size() == 0 {
			t.Fatalf("missing output %s: %v", file, err)
		}
	}
}
