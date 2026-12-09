package engine

import (
	"context"
	"crypto/ed25519"
	"crypto/rand"
	"crypto/x509"
	"encoding/base64"
	"encoding/json"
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
	dist, err := resolveQuestDistribution(context.Background(), cache, "", t.Logf)
	if err != nil {
		t.Fatal(err)
	}
	data, err := os.ReadFile(filepath.Join(build, "distribution", "update.json"))
	if err != nil {
		t.Fatal(err)
	}
	var release questRelease
	if err := json.Unmarshal(data, &release); err != nil {
		t.Fatal(err)
	}
	publicKey, err := os.ReadFile(filepath.Join(build, "test-release-key.der"))
	if err != nil {
		t.Fatal(err)
	}
	if err := release.verify(publicKey); err != nil {
		t.Fatal(err)
	}
	manifest, err := filepath.Abs(filepath.Join("..", "..", "Manifest", QuestManifest))
	if err != nil {
		t.Fatal(err)
	}
	output := t.TempDir()
	if err := buildQuestGame(context.Background(), filepath.Join(build, "host-recompiler", "bin", "rebrewu"),
		manifest, filepath.Join(build, "split-fixture"), dist.sdk, output, 2, func(string, string, *WorkProgress) {}, t.Logf); err != nil {
		t.Fatal(err)
	}
	for _, file := range []string{"libGambit.so", "game.json"} {
		if info, err := os.Stat(filepath.Join(output, file)); err != nil || info.Size() == 0 {
			t.Fatalf("missing output %s: %v", file, err)
		}
	}
}

func TestQuestReleaseSignatureCoversBuilderArtifacts(t *testing.T) {
	public, private, err := ed25519.GenerateKey(rand.Reader)
	if err != nil {
		t.Fatal(err)
	}
	der, err := x509.MarshalPKIXPublicKey(public)
	if err != nil {
		t.Fatal(err)
	}
	hash := strings.Repeat("a", 64)
	release := questRelease{Version: "1.2.3", VersionCode: 10203, MinLauncher: 1, Channel: "stable"}
	release.Runtime.ABI, release.Runtime.SHA256, release.SDK.SHA256, release.Launcher.SHA256 = hash, hash, hash, hash
	release.Runtime.CodegenIDs = []string{hash}
	release.Runtime.Signature = base64.StdEncoding.EncodeToString(ed25519.Sign(private, []byte(release.signedRecord())))
	if err := release.verify(der); err != nil {
		t.Fatal(err)
	}
	release.SDK.SHA256 = strings.Repeat("b", 64)
	if release.verify(der) == nil {
		t.Fatal("accepted a modified SDK digest")
	}
}
