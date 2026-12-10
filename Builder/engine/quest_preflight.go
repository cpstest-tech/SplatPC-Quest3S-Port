package engine

import (
	"context"
	"fmt"
	"io/fs"
	"os"
	"path/filepath"
	"strconv"
	"strings"

	"splatquest-builder/prereq"
	"splatquest-builder/settings"
)

const (
	gib = uint64(1) << 30
	// The PC needs room for the merged dump, the generated C++, its objects and the Android tools.
	questPCSpace = 25 * gib
	// Headroom on the headset for the library, settings, backups and the launcher itself.
	questHeadroom = gib
	// Horizon OS is Android 12 (API 32); the launcher needs at least Android 10.
	questMinimumAPI = 29
)

type questPreflightResult struct {
	device QuestDevice
	dist   questDistribution
}

// preflightQuest runs every check that can fail before the long conversion starts, in the order a
// person can fix them: free disk space, the signed launcher and runtime, the headset, its Android
// version and free storage, then the Android compiler.
func preflightQuest(ctx context.Context, cfg settings.Configuration, overlayDirs []string, buildDir, downloadsDir, repoRoot string,
	needCompiler bool, progress func(title, description string), log logFunc) (questPreflightResult, error) {
	var result questPreflightResult

	if err := os.MkdirAll(buildDir, 0o755); err != nil {
		return result, fmt.Errorf("cannot create the build folder %s: %w", buildDir, err)
	}
	if err := os.MkdirAll(cfg.OutputDir, 0o755); err != nil {
		return result, fmt.Errorf("cannot create the output folder %s: %w", cfg.OutputDir, err)
	}
	if needCompiler {
		progress("Checking your computer", "Looking for free disk space")
		if err := checkFreeSpace(buildDir, questPCSpace, "the build files"); err != nil {
			return result, err
		}
		if err := checkFreeSpace(cfg.OutputDir, 8*gib, "the game files"); err != nil {
			return result, err
		}
	}

	progress("Checking the Quest runtime", "Getting the signed launcher and runtime")
	dist, err := prepareQuestDistribution(ctx, downloadsDir, repoRoot, log)
	if err != nil {
		return result, err
	}
	if _, err := readQuestCompatibility(dist.sdk); err != nil {
		return result, err
	}
	result.dist = dist

	progress("Checking the Quest", "Looking for your headset")
	device, err := checkQuestConnection(ctx, cfg.QuestSerial, log)
	if err != nil {
		return result, err
	}
	result.device = device
	log("Quest found: %s (%s)", device.Model, device.Serial)
	if err := device.checkAndroidVersion(ctx); err != nil {
		return result, err
	}
	need := questNeededSpace(cfg, overlayDirs)
	if err := device.checkFreeSpace(ctx, need); err != nil {
		return result, err
	}

	if needCompiler {
		progress("Checking the Android tools", "Getting the compiler for the Quest (first time only)")
		if _, err := prereq.EnsureQuestCompiler(ctx, log); err != nil {
			return result, fmt.Errorf("could not get the Android compiler: %w", err)
		}
	}
	return result, nil
}

func checkFreeSpace(dir string, need uint64, what string) error {
	free, err := freeDiskSpace(dir)
	if err != nil {
		return nil // an unreadable value must not block the install
	}
	if free < need {
		return fmt.Errorf("not enough free disk space for %s on %s: %s free, %s needed. Free some space or choose another folder",
			what, dir, formatGiB(free), formatGiB(need))
	}
	return nil
}

func formatGiB(bytes uint64) string {
	return fmt.Sprintf("%.1f GB", float64(bytes)/float64(gib))
}

// questNeededSpace estimates what the headset must hold: the game files unless a previous install already
// stored them (they are then only compared and replaced), plus headroom.
func questNeededSpace(cfg settings.Configuration, overlayDirs []string) uint64 {
	total := questHeadroom
	for _, root := range append([]string{cfg.BaseDumpPath}, overlayDirs...) {
		for _, name := range []string{"content", "meta"} {
			total += directorySize(filepath.Join(root, name))
		}
	}
	return total
}

func directorySize(root string) uint64 {
	var size uint64
	_ = filepath.WalkDir(root, func(_ string, entry fs.DirEntry, err error) error {
		if err == nil && entry.Type().IsRegular() {
			if info, err := entry.Info(); err == nil {
				size += uint64(info.Size())
			}
		}
		return nil
	})
	return size
}

func (d QuestDevice) checkAndroidVersion(ctx context.Context) error {
	out, err := d.run(ctx, "shell", "getprop ro.build.version.sdk")
	if err != nil {
		return fmt.Errorf("could not read the Quest's system version: %s", strings.TrimSpace(string(out)))
	}
	api, err := strconv.Atoi(strings.TrimSpace(string(out)))
	if err != nil {
		return nil // unknown format: let the install itself decide
	}
	if api < questMinimumAPI {
		return fmt.Errorf("the Quest system software is too old (Android API %d, %d needed). Update the headset in Settings > System > Software Update", api, questMinimumAPI)
	}
	return nil
}

// checkFreeSpace compares the headset's free storage with what the install needs. When a previous install
// holds the game already, only the headroom is required.
func (d QuestDevice) checkFreeSpace(ctx context.Context, need uint64) error {
	if d.shell(ctx, "test -f "+shellQuote(questStaging+"/content.json")) == nil {
		need = questHeadroom
	}
	return d.checkAvailableQuestSpace(ctx, need)
}

func (d QuestDevice) checkAvailableQuestSpace(ctx context.Context, need uint64) error {
	out, err := d.run(ctx, "shell", "df -k /sdcard")
	if err != nil {
		return nil
	}
	free, ok := parseDfAvailableKB(string(out))
	if !ok {
		return nil
	}
	free *= 1024
	if free < need {
		return fmt.Errorf("not enough free storage on the Quest: %s free, %s needed. Free some space on the headset (Settings > Storage) and try again",
			formatGiB(free), formatGiB(need))
	}
	return nil
}

// parseDfAvailableKB reads the "Available" column of `df -k` output.
func parseDfAvailableKB(output string) (uint64, bool) {
	lines := strings.Split(strings.TrimSpace(output), "\n")
	if len(lines) < 2 {
		return 0, false
	}
	fields := strings.Fields(lines[len(lines)-1])
	if len(fields) < 5 {
		return 0, false
	}
	value, err := strconv.ParseUint(fields[len(fields)-3], 10, 64)
	return value, err == nil
}
