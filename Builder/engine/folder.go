package engine

import (
	"context"
	"os"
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

// copyDirectoryTreeContext copies the tree at src into dst.
func copyDirectoryTreeContext(ctx context.Context, src, dst string) error {
	if ctx == nil {
		ctx = context.Background()
	}
	return filepath.Walk(src, func(path string, info os.FileInfo, err error) error {
		if err != nil {
			return err
		}
		if err := ctx.Err(); err != nil {
			return err
		}
		rel, err := filepath.Rel(src, path)
		if err != nil {
			return err
		}
		if rel == "." {
			return nil
		}
		target := filepath.Join(dst, rel)
		if info.IsDir() {
			return os.MkdirAll(target, 0755)
		}
		return copySingleFile(path, target)
	})
}
