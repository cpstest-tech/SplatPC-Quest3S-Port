package engine

import (
	"archive/zip"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"time"

	"splatquest-builder/roms"
)

const questBundleDescriptor = "game.json"
const questBundleLibrary = "libGambit.so"
const maxQuestDescriptorSize = 64 << 10

var questBundleItems = []string{"content", "meta", questBundleLibrary, questBundleDescriptor}

type questGameDescriptor struct {
	questCompatibility
	Digest string `json:"sha256"`
}

func decodeQuestGameDescriptor(data []byte) (questGameDescriptor, error) {
	var game questGameDescriptor
	if err := json.Unmarshal(data, &game); err != nil {
		return game, fmt.Errorf("invalid Quest game descriptor: %w", err)
	}
	if game.Region != "EUR" || game.Revision != 288 || !hexHash(game.ABI) || !hexHash(game.Codegen) || !hexHash(game.Digest) {
		return game, fmt.Errorf("invalid Quest game descriptor")
	}
	return game, nil
}

func validQuestBundlePath(name string) bool {
	if !fs.ValidPath(name) || !filepath.IsLocal(filepath.FromSlash(name)) ||
		strings.ContainsAny(name, "\\:\x00\r\n") || !questBundlePathAllowed(name) {
		return false
	}
	for _, part := range strings.Split(name, "/") {
		if strings.TrimRight(part, ". ") != part {
			return false
		}
	}
	return true
}

func questBundlePathAllowed(name string) bool {
	top, relative, nested := strings.Cut(name, "/")
	switch top {
	case "content", "meta":
		return nested && relative != ""
	case questBundleDescriptor, questBundleLibrary:
		return !nested
	default:
		return false
	}
}

// CheckQuestBundle checks that a ZIP contains a compiled Quest game.
func CheckQuestBundle(filename string) error {
	archive, err := zip.OpenReader(filename)
	if err != nil {
		return err
	}
	defer archive.Close()
	_, err = readQuestBundle(&archive.Reader)
	return err
}

func readQuestBundle(archive *zip.Reader) (questGameDescriptor, error) {
	var descriptor *zip.File
	seen := make(map[string]bool, len(archive.File))
	hasContent, hasMeta := false, false
	for _, file := range archive.File {
		name := file.Name
		if !validQuestBundlePath(name) || !file.Mode().IsRegular() {
			return questGameDescriptor{}, fmt.Errorf("unexpected file in Quest ZIP: %q", name)
		}
		canonical := strings.ToLower(name)
		if seen[canonical] {
			return questGameDescriptor{}, fmt.Errorf("duplicate file in Quest ZIP: %q", name)
		}
		seen[canonical] = true
		hasContent = hasContent || strings.HasPrefix(name, "content/")
		hasMeta = hasMeta || name == "meta/meta.xml"
		if name == questBundleDescriptor {
			descriptor = file
		}
	}
	if descriptor == nil || !hasMeta || !seen[strings.ToLower(questBundleLibrary)] || !hasContent {
		return questGameDescriptor{}, fmt.Errorf("Quest ZIP needs the compiled library, game descriptor, content and metadata")
	}
	if descriptor.UncompressedSize64 > maxQuestDescriptorSize {
		return questGameDescriptor{}, fmt.Errorf("Quest ZIP game descriptor is too large")
	}
	input, err := descriptor.Open()
	if err != nil {
		return questGameDescriptor{}, err
	}
	defer input.Close()
	data, err := io.ReadAll(io.LimitReader(input, maxQuestDescriptorSize+1))
	if err != nil {
		return questGameDescriptor{}, err
	}
	if len(data) > maxQuestDescriptorSize {
		return questGameDescriptor{}, fmt.Errorf("Quest ZIP game descriptor is too large")
	}
	return decodeQuestGameDescriptor(data)
}

func verifyQuestBundleFiles(dir string, game questGameDescriptor) error {
	if version := roms.ReadMetaVersion(dir); version != "288" && !strings.EqualFold(version, "0x120") {
		return fmt.Errorf("Quest ZIP needs the European update 288")
	}
	digest, err := fileHash(filepath.Join(dir, questBundleLibrary))
	if err != nil {
		return err
	}
	if digest != game.Digest {
		return fmt.Errorf("the compiled library does not match the Quest game descriptor")
	}
	return nil
}

// ExportQuestBundle writes a personal game backup to the chosen folder.
func ExportQuestBundle(ctx context.Context, source, destination string) (string, error) {
	raw, err := os.ReadFile(filepath.Join(source, questBundleDescriptor))
	if err != nil {
		return "", err
	}
	game, err := decodeQuestGameDescriptor(raw)
	if err != nil {
		return "", err
	}
	if err := verifyQuestBundleFiles(source, game); err != nil {
		return "", err
	}

	output, err := os.CreateTemp(destination, "SplatQuest-*.zip.part")
	if err != nil {
		return "", err
	}
	defer os.Remove(output.Name())
	defer output.Close()
	archive := zip.NewWriter(output)
	seen := make(map[string]bool)
	for _, item := range questBundleItems {
		err := filepath.WalkDir(filepath.Join(source, item), func(file string, entry fs.DirEntry, err error) error {
			if err != nil || entry.IsDir() {
				return err
			}
			if !entry.Type().IsRegular() {
				return fmt.Errorf("unsupported file in Quest build: %s", file)
			}
			relative, err := filepath.Rel(source, file)
			if err != nil {
				return err
			}
			name := filepath.ToSlash(relative)
			canonical := strings.ToLower(name)
			if !validQuestBundlePath(name) || seen[canonical] {
				return fmt.Errorf("unsupported or duplicate file path in Quest build: %s", name)
			}
			seen[canonical] = true
			method := uint16(zip.Store)
			if item == questBundleLibrary {
				method = zip.Deflate
			}
			writer, err := archive.CreateHeader(&zip.FileHeader{Name: name, Method: method})
			if err != nil {
				return err
			}
			input, err := os.Open(file)
			if err != nil {
				return err
			}
			defer input.Close()
			_, err = io.Copy(writer, questBundleReader{ctx, input})
			return err
		})
		if err != nil {
			return "", err
		}
	}
	if err := archive.Close(); err != nil {
		return "", err
	}
	if err := output.Close(); err != nil {
		return "", err
	}
	filename := strings.TrimSuffix(output.Name(), ".part")
	if err := os.Rename(output.Name(), filename); err != nil {
		return "", err
	}
	return filename, nil
}

type questBundleReader struct {
	ctx context.Context
	io.Reader
}

func (r questBundleReader) Read(buffer []byte) (int, error) {
	if err := r.ctx.Err(); err != nil {
		return 0, err
	}
	return r.Reader.Read(buffer)
}

func importQuestBundle(ctx context.Context, filename, destination string, compat questCompatibility) error {
	archive, err := zip.OpenReader(filename)
	if err != nil {
		return err
	}
	defer archive.Close()
	game, err := readQuestBundle(&archive.Reader)
	if err != nil {
		return err
	}
	if game.questCompatibility != compat {
		return fmt.Errorf("this ZIP uses a different Quest runtime. Use the same SplatQuest Builder version as the person who exported it")
	}
	if err := os.MkdirAll(destination, 0755); err != nil {
		return err
	}
	staging, err := os.MkdirTemp(destination, ".quest-zip-*")
	if err != nil {
		return err
	}
	defer os.RemoveAll(staging)
	for _, file := range archive.File {
		if err := extractQuestBundleFile(ctx, file, staging); err != nil {
			return err
		}
	}
	if err := verifyQuestBundleFiles(staging, game); err != nil {
		return err
	}
	if err := ctx.Err(); err != nil {
		return err
	}
	return replaceQuestBundleFiles(staging, destination)
}

func extractQuestBundleFile(ctx context.Context, file *zip.File, staging string) error {
	input, err := file.Open()
	if err != nil {
		return err
	}
	defer input.Close()
	target := filepath.Join(staging, filepath.FromSlash(file.Name))
	if err := os.MkdirAll(filepath.Dir(target), 0755); err != nil {
		return err
	}
	output, err := os.OpenFile(target, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0644)
	if err != nil {
		return err
	}
	_, copyErr := io.Copy(output, questBundleReader{ctx, input})
	return errors.Join(copyErr, output.Close())
}

func renameQuestBundleItem(source, destination string) error {
	err := os.Rename(source, destination)
	if runtime.GOOS == "windows" {
		for attempt := 0; err != nil && !os.IsNotExist(err) && attempt < 10; attempt++ {
			time.Sleep(100 * time.Millisecond)
			err = os.Rename(source, destination)
		}
	}
	return err
}

func promoteQuestBundleItem(source, destination string, rename func(string, string) error) error {
	info, err := os.Stat(source)
	if err != nil {
		return fmt.Errorf("reading extracted Quest item %s: %w", source, err)
	}
	if !info.IsDir() {
		if err := rename(source, destination); err != nil {
			return fmt.Errorf("installing Quest file %s: %w", destination, err)
		}
		return nil
	}
	// Copy directories directly: Windows may deny moving freshly extracted trees.
	if mkdirErr := os.Mkdir(destination, 0755); mkdirErr != nil {
		return fmt.Errorf("creating Quest directory %s: %w", destination, mkdirErr)
	}
	if copyErr := copyDirectoryTreeContext(context.Background(), source, destination); copyErr != nil {
		return fmt.Errorf("copying Quest directory %s: %w", destination, errors.Join(copyErr, os.RemoveAll(destination)))
	}
	return nil
}

func replaceQuestBundleFiles(staging, destination string) error {
	return replaceQuestBundleFilesWithRename(staging, destination, renameQuestBundleItem)
}

func replaceQuestBundleFilesWithRename(staging, destination string, rename func(string, string) error) (err error) {
	previous, err := os.MkdirTemp(destination, ".quest-previous-*")
	if err != nil {
		return err
	}
	var saved, moved []string
	defer func() {
		var rollback error
		if err != nil {
			for _, name := range moved {
				rollback = errors.Join(rollback, os.RemoveAll(filepath.Join(destination, name)))
			}
			for _, name := range saved {
				rollback = errors.Join(rollback, rename(filepath.Join(previous, name), filepath.Join(destination, name)))
			}
		}
		if rollback == nil {
			_ = os.RemoveAll(previous)
		} else {
			err = errors.Join(err, fmt.Errorf("previous Quest files are in %s: %w", previous, rollback))
		}
	}()
	for _, name := range questBundleItems {
		target := filepath.Join(destination, name)
		if _, err := os.Lstat(target); err == nil {
			if err := rename(target, filepath.Join(previous, name)); err != nil {
				return err
			}
			saved = append(saved, name)
		} else if !os.IsNotExist(err) {
			return err
		}
		if err := promoteQuestBundleItem(filepath.Join(staging, name), target, rename); err != nil {
			return err
		}
		moved = append(moved, name)
	}
	return nil
}
