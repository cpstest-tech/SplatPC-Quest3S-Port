package prereq

import (
	"context"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"sync"
)

const ndkVersion = "28.2.13676358"
const platformToolsVersion = "37.0.4"

type androidHost struct {
	ndkOS, ndkChecksum string
	adbOS, adbChecksum string
	toolchain, suffix  string
}

func questHost() (androidHost, error) {
	switch {
	case runtime.GOOS == "linux" && runtime.GOARCH == "amd64":
		return androidHost{"linux", "a7b54a5de87fecd125a17d54f73c446199e72a64",
			"linux", "dc3b78d8707b2163a510bc6a4715315e7735df71282d5112544fceeb96ad9ec8", "linux-x86_64", ""}, nil
	case runtime.GOOS == "windows" && runtime.GOARCH == "amd64":
		return androidHost{"windows", "086bba43ff2f5eb0e387b15c8278bb4e0d89ba1d",
			"win", "03970b47fa3fa4115287c1ed1a47226bbee4d7af467abf42b31ddcdbac02722a", "windows-x86_64", ".exe"}, nil
	case runtime.GOOS == "darwin" && (runtime.GOARCH == "arm64" || runtime.GOARCH == "amd64"):
		return androidHost{"darwin", "fc20a6bf15a30fb3428c9b60a7308793a362dc6d",
			"darwin", "afc79bd65189cd57bbd55ee86cecbf5ceac7df986eb44c089fe20b2797112045", "darwin-x86_64", ""}, nil
	default:
		return androidHost{}, fmt.Errorf("the Quest tools do not support %s/%s", runtime.GOOS, runtime.GOARCH)
	}
}

func EnsureQuestADB(ctx context.Context, log func(string, ...interface{})) (string, error) {
	host, err := questHost()
	if err != nil {
		return "", err
	}
	if adb, err := exec.LookPath("adb"); err == nil {
		return adb, nil
	}
	name := "platform-tools_r" + platformToolsVersion + "-" + host.adbOS + ".zip"
	return installQuestTool(ctx, "android-platform-tools-"+platformToolsVersion, name, host.adbChecksum,
		"adb"+host.suffix, downloadVerified, log)
}

func EnsureQuestCompiler(ctx context.Context, log func(string, ...interface{})) (string, error) {
	host, err := questHost()
	if err != nil {
		return "", err
	}
	clang := filepath.Join("toolchains", "llvm", "prebuilt", host.toolchain, "bin", "clang++"+host.suffix)
	roots := []string{os.Getenv("ANDROID_NDK_ROOT")}
	if sdk := os.Getenv("ANDROID_SDK_ROOT"); sdk != "" {
		roots = append(roots, filepath.Join(sdk, "ndk", ndkVersion))
	}
	for _, root := range roots {
		if root != "" {
			candidate := filepath.Join(root, clang)
			if info, err := os.Stat(candidate); err == nil && info.Mode().IsRegular() {
				return candidate, nil
			}
		}
	}
	name := "android-ndk-r28c-" + host.ndkOS + ".zip"
	return installQuestTool(ctx, "android-ndk-"+ndkVersion, name, host.ndkChecksum, clang, downloadAndroidNDK, log)
}

var questToolInstall sync.Mutex

func installQuestTool(ctx context.Context, name, archive, hash, binary string,
	download func(context.Context, string, string, string) error, log func(string, ...interface{})) (string, error) {
	questToolInstall.Lock()
	defer questToolInstall.Unlock()

	root := UserToolsDir()
	target := filepath.Join(root, name)
	executable := filepath.Join(target, binary)
	if info, err := os.Stat(executable); err == nil && info.Mode().IsRegular() {
		return executable, nil
	}
	if err := os.MkdirAll(root, 0755); err != nil {
		return "", err
	}
	stage, err := os.MkdirTemp(root, ".quest-tool-*")
	if err != nil {
		return "", err
	}
	defer os.RemoveAll(stage)
	// Outside the stage, so an interrupted download resumes on the next run.
	zipPath := filepath.Join(root, ".downloads", archive)
	log("Downloading %s from the Android SDK repository", name)
	if err := download(ctx, "https://dl.google.com/android/repository/"+archive, zipPath, hash); err != nil {
		return "", err
	}
	log("Extracting %s", name)
	extracted := filepath.Join(stage, "tool")
	if err := extractZip(zipPath, extracted, true); err != nil {
		return "", err
	}
	if info, err := os.Stat(filepath.Join(extracted, binary)); err != nil || !info.Mode().IsRegular() {
		return "", fmt.Errorf("%s is missing from %s", binary, archive)
	}
	if err := os.Rename(extracted, target); err != nil {
		if info, statErr := os.Stat(executable); statErr != nil || !info.Mode().IsRegular() {
			return "", err
		}
	}
	_ = os.Remove(zipPath)
	return executable, nil
}
