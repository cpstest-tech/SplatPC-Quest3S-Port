package main

import (
	"context"
	"errors"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"time"

	"splatpc-builder/engine"
	"splatpc-builder/prereq"
	"splatpc-builder/roms"
	"splatpc-builder/settings"
)

// Exit codes of the headless modes.
const (
	exitSetupFailed    = 1
	exitMissingTools   = 2
	exitUnsupportedROM = 3
)

// runPrepare prepares the Quest files without a window: it prints progress
// lines as it goes and returns the exit code.
func runPrepare(repoRoot string, standalone bool, gamePath string) int {
	return runPrepareWithOptions(repoRoot, standalone, gamePath, false, false)
}

func runPrepareWithOptions(repoRoot string, standalone bool, gamePath string, autoDeps, cleanupDeps bool) int {
	fmt.Println("progress 0.00 Checking your copy of the game")
	if gamePath == "" {
		fmt.Fprintln(os.Stderr, "No game folder given; pass --game <path>.")
		return exitUnsupportedROM
	}
	info := roms.ValidateDump(gamePath)
	if info.ErrorMessage != "" {
		fmt.Fprintln(os.Stderr, info.ErrorMessage)
		return exitUnsupportedROM
	}
	// The build matches code/Gambit.rpx against the sealed manifests too; do
	// it here so a wrong copy fails the setup with a clear exit code instead
	// of hours into the build.
	out, err := selectManifest(repoRoot, gamePath)
	if err != nil && !errors.Is(err, exec.ErrNotFound) {
		fmt.Fprintf(os.Stderr, "Unsupported game version:\n%s\n", out)
		return exitUnsupportedROM
	}
	if err == nil {
		if err := engine.CheckQuestManifest(strings.TrimSpace(string(out))); err != nil {
			fmt.Fprintln(os.Stderr, err)
			return exitUnsupportedROM
		}
	}

	report := prereq.RunChecks()
	if !report.AllRequiredMet && autoDeps && len(report.MissingDownloadable) > 0 {
		fmt.Println("progress 0.02 Downloading missing dependencies in userspace")
		if err := prereq.InstallUserspaceTools(context.Background(), report.MissingDownloadable, func(format string, args ...interface{}) {
			fmt.Printf(format+"\n", args...)
		}); err != nil {
			fmt.Fprintf(os.Stderr, "Installing userspace dependencies failed: %v\n", err)
			return exitMissingTools
		}
		report = prereq.RunChecks()
	}
	if !report.AllRequiredMet {
		fmt.Fprintln(os.Stderr, "Missing build tools:")
		for _, item := range report.Items {
			if item.Required && !item.Found {
				fmt.Fprintf(os.Stderr, "  %s: %s\n", item.Name, item.ErrorMsg)
			}
		}
		fmt.Fprintln(os.Stderr, report.InstallScript)
		return exitMissingTools
	}

	cfg := settings.DefaultConfiguration(repoRoot)
	cfg.OutputDir = settings.OutputDirFor(repoRoot, standalone)
	cfg.BaseDumpPath = gamePath
	cfg.CleanupDepsAfterBuild = cleanupDeps
	// A rebuild keeps what the player set before: settings.ini is rewritten
	// from the configuration below, so start from the current file.
	_ = settings.LoadSettingsIni(filepath.Join(cfg.OutputDir, "settings.ini"), &cfg)

	exit := exitSetupFailed
	engine.RunBuild(context.Background(), repoRoot, cfg, nil, engine.BuildCallbacks{
		OnProgress: func(step engine.StepInfo) {
			fmt.Printf("progress %.2f %s - %s\n", step.Progress, step.Title, step.Description)
		},
		OnLog: func(line string) {
			fmt.Println(line)
		},
		OnDone: func(success bool, err error, _ time.Duration) {
			if success {
				settings.RemoveOldBuild(repoRoot, cfg.OutputDir, func(format string, args ...interface{}) {
					fmt.Printf(format+"\n", args...)
				})
				exit = 0
				return
			}
			fmt.Fprintln(os.Stderr, err)
			exit = exitSetupFailed
		},
	})
	return exit
}

func runBuildRecompiler(repoRoot string, standalone, autoDeps, cleanupDeps bool) int {
	report := prereq.RunChecks()
	if !report.AllRequiredMet && autoDeps && len(report.MissingDownloadable) > 0 {
		if err := prereq.InstallUserspaceTools(context.Background(), report.MissingDownloadable, func(format string, args ...interface{}) {
			fmt.Printf(format+"\n", args...)
		}); err != nil {
			fmt.Fprintf(os.Stderr, "Installing userspace dependencies failed: %v\n", err)
			return exitMissingTools
		}
		report = prereq.RunChecks()
	}
	if !report.AllRequiredMet {
		fmt.Fprintln(os.Stderr, "Missing build tools:")
		for _, item := range report.Items {
			if item.Required && !item.Found {
				fmt.Fprintf(os.Stderr, "  %s: %s\n", item.Name, item.ErrorMsg)
			}
		}
		return exitMissingTools
	}
	cfg := settings.DefaultConfiguration(repoRoot)
	cfg.OutputDir = settings.OutputDirFor(repoRoot, standalone)
	exe, err := engine.RunRecompilerBuild(context.Background(), repoRoot, cfg, func(line string) {
		fmt.Println(line)
	})
	if err != nil {
		fmt.Fprintf(os.Stderr, "Recompiler build failed: %v\n", err)
		return exitSetupFailed
	}
	fmt.Printf("RebrewU ready: %s\n", exe)
	if cleanupDeps {
		if _, err := engine.CleanupAfterBuild(repoRoot, cfg.OutputDir, true, func(format string, args ...interface{}) {
			fmt.Printf(format+"\n", args...)
		}); err != nil {
			fmt.Fprintf(os.Stderr, "Cleanup failed: %v\n", err)
			return exitSetupFailed
		}
	}
	return 0
}

func runInstallDeps() int {
	report := prereq.RunChecks()
	if len(report.MissingDownloadable) == 0 {
		fmt.Println("All downloadable build dependencies are already available.")
		return 0
	}
	err := prereq.InstallUserspaceTools(context.Background(), report.MissingDownloadable, func(format string, args ...interface{}) {
		fmt.Printf(format+"\n", args...)
	})
	if err != nil {
		fmt.Fprintf(os.Stderr, "Failed to install userspace dependencies: %v\n", err)
		return exitSetupFailed
	}
	return 0
}

func runCleanupDeps(repoRoot string, standalone bool) int {
	outDir := settings.OutputDirFor(repoRoot, standalone)
	freed, err := engine.CleanupAfterBuild(repoRoot, outDir, true, func(format string, args ...interface{}) {
		fmt.Printf(format+"\n", args...)
	})
	if err != nil {
		fmt.Fprintf(os.Stderr, "Cleanup finished with errors: %v\n", err)
		return exitSetupFailed
	}
	fmt.Printf("Freed %s.\n", engine.FormatBytes(freed))
	return 0
}

// selectManifest asks plt_resolver.py which manifest describes the dump's
// code/Gambit.rpx, the same call the build makes in its first step.
func selectManifest(repoRoot, gamePath string) ([]byte, error) {
	python, _, ok := prereq.FindPython()
	if !ok {
		return nil, exec.ErrNotFound
	}
	cmd := python.Command(context.Background(), filepath.Join(repoRoot, "recompiler", "tools", "plt_resolver.py"),
		"select", "--rpx", filepath.Join(gamePath, "code", "Gambit.rpx"),
		"--manifest-dir", filepath.Join(repoRoot, "Manifest"))
	return cmd.CombinedOutput()
}
