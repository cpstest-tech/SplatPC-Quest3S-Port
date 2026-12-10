// Package datadir locates the Builder's per-user cache folder.
package datadir

import (
	"os"
	"path/filepath"
	"runtime"
)

// Root returns the folder for the Builder's tools and build files: %LOCALAPPDATA%\SplatQuest on Windows,
// $XDG_CACHE_HOME/splatquest (default ~/.cache/splatquest) elsewhere.
func Root() (string, error) {
	if runtime.GOOS == "windows" {
		base := os.Getenv("LOCALAPPDATA")
		if base == "" {
			home := os.Getenv("USERPROFILE")
			if home == "" {
				var err error
				if home, err = os.UserHomeDir(); err != nil {
					return "", err
				}
			}
			base = filepath.Join(home, "AppData", "Local")
		}
		return filepath.Join(base, "SplatQuest"), nil
	}
	base := os.Getenv("XDG_CACHE_HOME")
	if base == "" {
		home := os.Getenv("HOME")
		if home == "" {
			var err error
			if home, err = os.UserHomeDir(); err != nil {
				return "", err
			}
		}
		base = filepath.Join(home, ".cache")
	}
	return filepath.Join(base, "splatquest"), nil
}
