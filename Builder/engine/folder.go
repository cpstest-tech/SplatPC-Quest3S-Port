package engine

import (
	"os/exec"
	"path/filepath"
	"runtime"
)

// OpenFolder shows path in the system file manager.
func OpenFolder(path string) error {
	var cmd *exec.Cmd
	switch runtime.GOOS {
	case "windows":
		cmd = exec.Command("explorer", path)
	case "darwin":
		cmd = exec.Command("open", path)
	default:
		cmd = exec.Command("xdg-open", path)
	}
	return cmd.Start()
}

// PreparedMarker is the file that shows the Quest files were prepared in dir.
func PreparedMarker(dir string) string {
	return filepath.Join(dir, "meta", "meta.xml")
}
