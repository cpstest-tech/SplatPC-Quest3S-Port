package engine

import (
	"context"
	"fmt"
	"io/fs"
	"os"
	"path/filepath"
	"runtime"
	"slices"
	"strings"
	"time"

	"splatpc-builder/prereq"
	"splatpc-builder/proc"
	"splatpc-builder/roms"
	"splatpc-builder/settings"
)

// ReleaseTag is injected at build time via -ldflags="-X splatpc-builder/engine.ReleaseTag=..."
// from the Git release/CI tag so CMake embeds the client version without a VERSION file.
var ReleaseTag string

func versionDefines(releaseTag string) []string {
	tag := strings.TrimSpace(releaseTag)
	if tag != "" {
		return []string{
			fmt.Sprintf("-DRBREW_APP_VERSION=%s", tag),
			fmt.Sprintf("-DRBREW_BUILD_VERSION=%s", tag),
		}
	}
	return []string{
		"-DRBREW_APP_VERSION=",
		"-DRBREW_BUILD_VERSION=dev",
	}
}

type StepInfo struct {
	Index       int
	Total       int
	Title       string
	Description string
	Progress    float64 // 0.0 to 1.0
}

type BuildCallbacks struct {
	OnProgress func(step StepInfo)
	OnLog      func(line string)
	OnDone     func(success bool, err error, elapsed time.Duration)
}

// QuestManifest is the only manifest the Quest supports: Europe, update 288.
const QuestManifest = "Gambit_v288.manifest"

// CheckQuestManifest refuses any dump but the European one with update 288.
func CheckQuestManifest(manifestPath string) error {
	if filepath.Base(manifestPath) != QuestManifest {
		return fmt.Errorf("the Quest needs the European copy of the game with update 288 (found %s)", filepath.Base(manifestPath))
	}
	return nil
}

func RunBuild(ctx context.Context, repoRoot string, cfg settings.Configuration, overlays []roms.RomLayer, cb BuildCallbacks) {
	startTime := time.Now()
	const totalSteps = 6

	buildDir := filepath.Join(repoRoot, "build")
	downloadsDir := filepath.Join(buildDir, "downloads")
	depsDir := filepath.Join(buildDir, "deps")
	manifestDir := filepath.Join(repoRoot, "Manifest")
	recompilerDir := filepath.Join(repoRoot, "recompiler")

	var cleanErr error
	if cfg.CleanBuild {
		cleanErr = cleanBuildDir(buildDir)
	}

	logPath := filepath.Join(buildDir, "build.log")
	buildLog := openBuildLog(logPath, cb.OnLog)
	defer buildLog.close()
	log := buildLog.printf

	if cfg.CleanBuild {
		log("Removed the previous build (--clean); downloaded archives were kept.")
		if cleanErr != nil {
			log("Warning: the previous build could not be fully removed: %v", cleanErr)
		}
	}

	progress := func(stepIdx int, title, desc string, p float64) {
		if cb.OnProgress != nil {
			cb.OnProgress(StepInfo{
				Index:       stepIdx,
				Total:       totalSteps,
				Title:       title,
				Description: desc,
				Progress:    p,
			})
		}
	}

	failDone := func(err error) {
		if ctx.Err() != nil {
			log("Build cancelled by user.")
			err = ctx.Err()
		} else {
			log("ERROR: %v", err)
			err = fmt.Errorf("%w\n\nFull log: %s", err, logPath)
		}
		if cb.OnDone != nil {
			cb.OnDone(false, err, time.Since(startTime))
		}
	}

	_ = os.MkdirAll(downloadsDir, 0755)
	_ = os.MkdirAll(depsDir, 0755)

	cmake := newCMakeProject(cfg.ParallelJobs)
	log("CMake generator: %s, configuration: %s", cmake.generator, buildConfig)
	deps := dependencyBuilder{
		ctx:        ctx,
		cmake:      cmake,
		buildDir:   buildDir,
		downloads:  downloadsDir,
		prefixRoot: depsDir,
		log:        log,
	}
	python, pythonVersion, ok := prereq.FindPython()
	if !ok {
		failDone(fmt.Errorf("Python 3 was not found (python3, python and py -3 were tried)"))
		return
	}
	log("Python: %s (%s)", strings.Join(python, " "), pythonVersion)

	// STEP 1: Process and combine ROMs
	progress(1, "Preparing ROMs", "Validating and merging game dump files", 0.05)
	log("=== Step 1/6: ROM Validation ===")
	gameSourceDump := cfg.BaseDumpPath
	if len(overlays) > 0 {
		stagingROM := filepath.Join(buildDir, "staging-rom")
		log("Overlays/mods detected. Merging into %s...", stagingROM)
		_ = os.RemoveAll(stagingROM)
		if err := roms.CombineROMsContext(ctx, cfg.BaseDumpPath, overlays, stagingROM, log); err != nil {
			failDone(fmt.Errorf("merging ROMs: %w", err))
			return
		}
		gameSourceDump = stagingROM
	}
	if err := ctx.Err(); err != nil {
		failDone(err)
		return
	}

	rpxPath := filepath.Join(gameSourceDump, "code", "Gambit.rpx")
	metaPath := filepath.Join(gameSourceDump, "meta", "meta.xml")
	if _, err := os.Stat(rpxPath); err != nil {
		failDone(fmt.Errorf("missing RPX file: %s", rpxPath))
		return
	}
	if _, err := os.Stat(metaPath); err != nil {
		failDone(fmt.Errorf("missing meta.xml file: %s", metaPath))
		return
	}

	// Select manifest using plt_resolver.py
	log("Selecting manifest for Gambit.rpx...")
	cmdSelect := python.Command(ctx, filepath.Join(recompilerDir, "tools", "plt_resolver.py"),
		"select", "--rpx", rpxPath, "--manifest-dir", manifestDir)
	cmdSelect.Env = prereq.ToolEnv(os.Environ())
	selectOut, err := cmdSelect.Output()
	if err != nil {
		failDone(fmt.Errorf("unsupported game version or manifest selection failed: %w", err))
		return
	}
	selectedManifest := strings.TrimSpace(string(selectOut))
	log("Selected manifest: %s", filepath.Base(selectedManifest))
	if err := CheckQuestManifest(selectedManifest); err != nil {
		failDone(err)
		return
	}

	// Read app_version from manifest
	gameRevision := "16"
	if data, err := os.ReadFile(selectedManifest); err == nil {
		for _, line := range strings.Split(string(data), "\n") {
			line = strings.TrimSpace(line)
			if strings.HasPrefix(line, "app_version") {
				parts := strings.Split(line, "=")
				if len(parts) >= 2 {
					val := strings.TrimSpace(parts[1])
					val = strings.Split(val, "#")[0]
					gameRevision = strings.TrimSpace(val)
					break
				}
			}
		}
	}
	log("Detected game version: %s", gameRevision)

	// STEP 2: Wii U Folders & Resources
	progress(2, "Wii U Resources & Fonts", "Initializing Wii U folders and Cemu replacement fonts", 0.15)
	log("=== Step 2/6: Initializing Wii U Resources ===")
	if err := PrepareWiiUResourcesContext(ctx, cfg.OutputDir, repoRoot, downloadsDir, log); err != nil {
		failDone(fmt.Errorf("preparing resources: %w", err))
		return
	}
	if err := ctx.Err(); err != nil {
		failDone(err)
		return
	}

	// STEP 3: Libraries the recompiler needs
	progress(3, "Recompiler Libraries", "Setting up zlib and the headers RebrewU uses", 0.25)
	log("=== Step 3/6: Recompiler Libraries ===")
	libs, err := prepareRecompilerDependencies(deps, recompilerDir)
	if err != nil {
		failDone(err)
		return
	}
	if err := ctx.Err(); err != nil {
		failDone(err)
		return
	}

	// STEP 4: Build RebrewU recompiler
	progress(4, "RebrewU Recompiler", "Building the RebrewU recompiler executable", 0.40)
	log("=== Step 4/6: RebrewU Recompiler ===")
	rebrewuExe, err := buildRebrewu(ctx, recompilerDir, buildDir, cmake, libs, log)
	if err != nil {
		failDone(err)
		return
	}
	if err := ctx.Err(); err != nil {
		failDone(err)
		return
	}

	// STEP 5: Recompile RPX to C++
	progress(5, "Decompiling Gambit.rpx", "Translating PowerPC code into native C++", 0.55)
	log("=== Step 5/6: RPX to C++ Decompilation ===")
	generatedDir := filepath.Join(buildDir, "generated", "Gambit")
	_ = os.MkdirAll(generatedDir, 0755)

	cmdRecompile := proc.CommandContext(ctx, rebrewuExe, "recompile",
		"--rpx", rpxPath,
		"--output", generatedDir,
		"--manifest", selectedManifest,
	)
	if err := runCmdWithLog(cmdRecompile, log); err != nil {
		failDone(fmt.Errorf("RPX recompilation failed: %w", err))
		return
	}
	if err := ctx.Err(); err != nil {
		failDone(err)
		return
	}
	log("C++ code successfully generated in %s", generatedDir)

	// STEP 6: Quest package staging. Compiling the game library for the
	// headset and installing it come with the Quest target of the installer.
	progress(6, "Preparing Quest Files", "Copying game files and settings", 0.80)
	log("=== Step 6/6: Quest Files ===")
	_ = os.MkdirAll(cfg.OutputDir, 0755)

	// Copy content and meta
	log("Copying game content (content/ and meta/)...")
	if err := copyDirectoryTreeContext(ctx, filepath.Join(gameSourceDump, "content"), filepath.Join(cfg.OutputDir, "content")); err != nil && ctx.Err() != nil {
		failDone(ctx.Err())
		return
	}
	if err := copyDirectoryTreeContext(ctx, filepath.Join(gameSourceDump, "meta"), filepath.Join(cfg.OutputDir, "meta")); err != nil && ctx.Err() != nil {
		failDone(ctx.Err())
		return
	}

	// Write settings.ini (native binary reads online & gameplay settings directly; no wrapper scripts)
	log("Writing custom settings (player nickname: %s)...", cfg.PlayerName)
	if cfg.EnableOnline && strings.TrimSpace(cfg.OnlineServer) != "" {
		log("Online multiplayer configured: server %s (pseudo: '%s')", strings.TrimSpace(cfg.OnlineServer), cfg.PlayerName)
	}
	if err := settings.WriteSettingsIni(cfg, cfg.OutputDir); err != nil {
		log("Warning: Failed to write settings.ini: %v", err)
	}
	// Remove legacy launcher scripts if present from earlier builds
	_ = os.Remove(filepath.Join(cfg.OutputDir, "Splatoon.sh"))
	_ = os.Remove(filepath.Join(cfg.OutputDir, "Launch_Splatoon.bat"))

	if cfg.CleanupDepsAfterBuild {
		log("=== Post-Build Cleanup: Removing dependencies & build cache ===")
		if _, cleanAfterErr := CleanupAfterBuild(repoRoot, cfg.OutputDir, true, log); cleanAfterErr != nil {
			log("Warning: post-build cleanup finished with errors: %v", cleanAfterErr)
		}
	}

	elapsed := time.Since(startTime)
	progress(totalSteps, "Build Complete!", fmt.Sprintf("Files ready in %.1f seconds", elapsed.Seconds()), 1.0)
	log("=== Success! The game files for the Quest are ready in %s ===", cfg.OutputDir)
	log("Generated C++: %s", generatedDir)
	cb.OnDone(true, nil, elapsed)
}

// RunRecompilerBuild builds the libraries RebrewU needs and RebrewU itself,
// without a game dump.
func RunRecompilerBuild(ctx context.Context, repoRoot string, cfg settings.Configuration, sink func(string)) (string, error) {
	buildDir := filepath.Join(repoRoot, "build")
	downloadsDir := filepath.Join(buildDir, "downloads")
	depsDir := filepath.Join(buildDir, "deps")
	recompilerDir := filepath.Join(repoRoot, "recompiler")
	_ = os.MkdirAll(downloadsDir, 0755)
	_ = os.MkdirAll(depsDir, 0755)

	buildLog := openBuildLog(filepath.Join(buildDir, "build.log"), sink)
	defer buildLog.close()
	log := buildLog.printf

	cmake := newCMakeProject(cfg.ParallelJobs)
	log("CMake: %s (%s)", cmake.exe, cmake.generator)
	deps := dependencyBuilder{
		ctx:        ctx,
		cmake:      cmake,
		buildDir:   buildDir,
		downloads:  downloadsDir,
		prefixRoot: depsDir,
		log:        log,
	}
	libs, err := prepareRecompilerDependencies(deps, recompilerDir)
	if err != nil {
		return "", err
	}
	return buildRebrewu(ctx, recompilerDir, buildDir, cmake, libs, log)
}

// prepareRecompilerDependencies builds zlib in userspace when the system has
// none and fetches the headers the recompiler sources include.
func prepareRecompilerDependencies(deps dependencyBuilder, recompilerDir string) (bundledLibraries, error) {
	var libs bundledLibraries
	if runtime.GOOS == "windows" || prereq.UsingUserspaceCompiler() || !prereq.HasSystemZlib() {
		if err := installZlib(deps, &libs); err != nil {
			return bundledLibraries{}, err
		}
	}
	if err := prepareHeaderDependencies(deps, recompilerDir, &libs); err != nil {
		return bundledLibraries{}, err
	}
	return libs, nil
}

func buildRebrewu(ctx context.Context, recompilerDir, buildDir string, cmake cmakeProject, libs bundledLibraries, log logFunc) (string, error) {
	rebrewuBuild := filepath.Join(buildDir, "rebrewu")
	rebrewuDefines := append([]string{"-DREBREWU_BUILD_TESTS=OFF"}, libs.zlibDefines...)
	if cmake.isWindowsMinGW() {
		rebrewuDefines = append(rebrewuDefines, "-DCMAKE_EXE_LINKER_FLAGS=-static")
	}
	cmdRebrewuCfg := proc.CommandContext(ctx, cmake.exe, cmake.configureArgs(recompilerDir, rebrewuBuild, rebrewuDefines...)...)
	if err := runCmdWithLog(cmdRebrewuCfg, log); err != nil {
		return "", fmt.Errorf("CMake configuration of RebrewU failed: %w", err)
	}
	cmdRebrewuBuild := proc.CommandContext(ctx, cmake.exe, cmake.buildArgs(rebrewuBuild, "rebrewu")...)
	if err := runCmdWithLog(cmdRebrewuBuild, log); err != nil {
		return "", fmt.Errorf("compiling RebrewU: %w", err)
	}
	return builtExecutable(filepath.Join(rebrewuBuild, "bin"), "rebrewu")
}

// findConfigDir returns the directory under root holding one of the CMake
// package config files, whatever the lib, lib64 or multiarch install layout.
func findConfigDir(root string, configNames ...string) (string, bool) {
	path, ok := findFile(root, configNames...)
	if !ok {
		return "", false
	}
	return filepath.Dir(path), true
}

// findFile returns the first file under root named one of names.
func findFile(root string, names ...string) (string, bool) {
	var found string
	_ = filepath.WalkDir(root, func(path string, entry fs.DirEntry, err error) error {
		if err != nil || entry.IsDir() {
			return nil
		}
		if slices.Contains(names, entry.Name()) {
			found = path
			return filepath.SkipAll
		}
		return nil
	})
	return found, found != ""
}
