package engine

import (
	"archive/tar"
	"compress/gzip"
	"context"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"strings"

	"splatquest-builder/prereq"
	"splatquest-builder/proc"
)

// sourceDependency is a library the Builder downloads, builds with CMake and
// installs under build/deps/<name>.
type sourceDependency struct {
	name    string
	url     string
	sha256  string
	archive string
	options []string
	// installed are file names, one of which is in the prefix once installed.
	installed []string
}

type dependencyBuilder struct {
	ctx        context.Context
	cmake      cmakeProject
	buildDir   string
	downloads  string
	prefixRoot string
	log        logFunc
}

// installStamp marks a prefix the Builder installed with buildConfig, so a
// library left over from a Debug build is built again instead of reused.
const installStamp = ".splatquest-build-config"

func (b dependencyBuilder) context() context.Context {
	if b.ctx != nil {
		return b.ctx
	}
	return context.Background()
}

func (b dependencyBuilder) cmakeExe() string {
	if b.cmake.exe != "" {
		return b.cmake.exe
	}
	return "cmake"
}

func (b dependencyBuilder) prefix(dep sourceDependency) string {
	return filepath.Join(b.prefixRoot, dep.name)
}

// installedDir returns the directory holding the dependency's installed
// file, if the Builder already installed it with buildConfig.
func (b dependencyBuilder) installedDir(dep sourceDependency) (string, bool) {
	stamp, err := os.ReadFile(filepath.Join(b.prefix(dep), installStamp))
	if err != nil || strings.TrimSpace(string(stamp)) != buildConfig {
		return "", false
	}
	return findConfigDir(b.prefix(dep), dep.installed...)
}

// install builds and installs the dependency unless it already is, and
// returns the directory holding its installed file.
func (b dependencyBuilder) install(dep sourceDependency) (string, error) {
	if err := b.context().Err(); err != nil {
		return "", err
	}
	if dir, ok := b.installedDir(dep); ok {
		return dir, nil
	}
	archive := filepath.Join(b.downloads, dep.archive)
	if err := ensureVerifiedDownload(b.context(), archive, dep.url, dep.sha256, dep.name, b.log); err != nil {
		return "", err
	}
	source := filepath.Join(b.buildDir, dep.name+"-source")
	if _, err := os.Stat(filepath.Join(source, "CMakeLists.txt")); err != nil {
		_ = os.RemoveAll(source)
		if err := os.MkdirAll(source, 0755); err != nil {
			return "", err
		}
		if err := extractTarGzStrip1(archive, source); err != nil {
			return "", fmt.Errorf("extracting %s: %w", dep.name, err)
		}
	}

	prefix := b.prefix(dep)
	_ = os.RemoveAll(prefix)
	build := filepath.Join(b.buildDir, dep.name+"-build")
	defines := append([]string{
		"-DCMAKE_INSTALL_PREFIX=" + prefix,
		// Lets CMake 4 configure projects that still declare a pre-3.5 minimum.
		"-DCMAKE_POLICY_VERSION_MINIMUM=3.5",
	}, dep.options...)
	configure := proc.CommandContext(b.ctx, b.cmakeExe(), b.cmake.configureArgs(source, build, defines...)...)
	if err := runCmdWithLog(configure, b.log); err != nil {
		return "", fmt.Errorf("configuring %s: %w", dep.name, err)
	}
	buildCmd := proc.CommandContext(b.ctx, b.cmakeExe(), b.cmake.buildArgs(build, "install")...)
	if err := runCmdWithLog(buildCmd, b.log); err != nil {
		return "", fmt.Errorf("building %s: %w", dep.name, err)
	}
	if err := os.WriteFile(filepath.Join(prefix, installStamp), []byte(buildConfig), 0644); err != nil {
		return "", err
	}
	dir, ok := findConfigDir(prefix, dep.installed...)
	if !ok {
		return "", fmt.Errorf("%s was installed to %s but %s is missing", dep.name, prefix, strings.Join(dep.installed, " / "))
	}
	return dir, nil
}

// Libraries built from official upstream sources in userspace as static
// Release libraries, so rebrewu needs no system dev packages or extra DLLs.
var (
	zlibDependency = sourceDependency{
		name:      "zlib",
		url:       "https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.gz",
		sha256:    "9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23",
		archive:   "zlib-1.3.1.tar.gz",
		options:   []string{"-DZLIB_BUILD_EXAMPLES=OFF", "-DCMAKE_POSITION_INDEPENDENT_CODE=ON"},
		installed: []string{"zlib.h"},
	}
)

// zlibStaticNames are the static library names zlib's CMake build installs.
var zlibStaticNames = []string{"zlibstatic.lib", "zs.lib", "libzlibstatic.a", "libz.a"}

// bundledLibraries holds the CMake definitions pointing rebrewu at the
// libraries the Builder built.
type bundledLibraries struct {
	zlibDefines []string
	gameDefines []string
	prefixes    []string
}

func installZlib(b dependencyBuilder, libs *bundledLibraries) error {
	zlibInclude, err := b.install(zlibDependency)
	if err != nil {
		return err
	}
	zlibLib, ok := findFile(b.prefix(zlibDependency), zlibStaticNames...)
	if !ok {
		return fmt.Errorf("zlib has no static library (%s) in %s", strings.Join(zlibStaticNames, ", "), b.prefix(zlibDependency))
	}
	libs.zlibDefines = zlibDefines(zlibInclude, zlibLib)
	libs.gameDefines = append(libs.gameDefines, libs.zlibDefines...)
	libs.prefixes = append(libs.prefixes, b.prefix(zlibDependency))
	return nil
}

// zlibDefines points FindZLIB at one library. ZLIB_LIBRARY_RELEASE is set
// too: FindZLIB links a cached ZLIB_LIBRARY_RELEASE before ZLIB_LIBRARY, so a
// build folder that once found another zlib would keep linking its DLL.
func zlibDefines(include, library string) []string {
	return []string{"-DZLIB_INCLUDE_DIR=" + include, "-DZLIB_LIBRARY=" + library, "-DZLIB_LIBRARY_RELEASE=" + library}
}

const (
	// The docking branch at the commit the Quest runtime is built with.
	imguiCommit     = "5635ee045a44345c42ab906d341018a3123568a6"
	imguiURL        = "https://github.com/ocornut/imgui/archive/" + imguiCommit + ".tar.gz"
	imguiSHA256     = "9864066ec9f07d75e779a6f75ce4237ce27d4f4df195b553b3731bd07d36c1db"
	miniaudioURL    = "https://raw.githubusercontent.com/mackron/miniaudio/0.11.25/miniaudio.h"
	miniaudioSHA256 = "ac7af4de748b7e26b777f37e01cee313a308a7296a3eb080e2906b320cc55c89"
	nlohmannURL     = "https://github.com/nlohmann/json/releases/download/v3.11.3/json.hpp"
	nlohmannSHA256  = "9bea4c8066ef4a1c206b2be5a36302f8926f7fdc6087af5d20b417d0cf103ea6"
)

// prepareHeaderDependencies downloads imgui, miniaudio, and nlohmann/json
// from official upstream URLs so CMake never needs git at configure time.
func prepareHeaderDependencies(b dependencyBuilder, recompilerDir string, libs *bundledLibraries) error {
	if err := b.context().Err(); err != nil {
		return err
	}
	// 1. nlohmann/json.hpp
	jsonTarget := filepath.Join(recompilerDir, "third_party", "nlohmann", "json.hpp")
	if _, err := os.Stat(jsonTarget); err != nil {
		jsonArchive := filepath.Join(b.downloads, "nlohmann-json-3.11.3.hpp")
		if err := ensureVerifiedDownload(b.context(), jsonArchive, nlohmannURL, nlohmannSHA256, "nlohmann/json", b.log); err != nil {
			return err
		}
		if err := copySingleFile(jsonArchive, jsonTarget); err != nil {
			return err
		}
	}

	// 2. miniaudio.h
	miniaudioTarget := filepath.Join(recompilerDir, "third_party", "miniaudio.h")
	if _, err := os.Stat(miniaudioTarget); err != nil {
		miniaudioCache := filepath.Join(b.downloads, "miniaudio-0.11.25.h")
		if err := ensureVerifiedDownload(b.context(), miniaudioCache, miniaudioURL, miniaudioSHA256, "miniaudio", b.log); err != nil {
			return err
		}
		if err := copySingleFile(miniaudioCache, miniaudioTarget); err != nil {
			return err
		}
	}

	// 3. Dear ImGui (docking)
	imguiArchive := filepath.Join(b.downloads, "imgui-"+imguiCommit[:7]+".tar.gz")
	if err := ensureVerifiedDownload(b.context(), imguiArchive, imguiURL, imguiSHA256, "Dear ImGui", b.log); err != nil {
		return err
	}
	imguiSource := filepath.Join(b.buildDir, "imgui-source")
	stamp := filepath.Join(imguiSource, ".commit")
	if current, err := os.ReadFile(stamp); err != nil || strings.TrimSpace(string(current)) != imguiCommit {
		_ = os.RemoveAll(imguiSource)
		if err := os.MkdirAll(imguiSource, 0755); err != nil {
			return err
		}
		if err := extractTarGzStrip1(imguiArchive, imguiSource); err != nil {
			return fmt.Errorf("extracting imgui: %w", err)
		}
		if err := os.WriteFile(stamp, []byte(imguiCommit+"\n"), 0644); err != nil {
			return err
		}
	}
	libs.gameDefines = append(libs.gameDefines, "-DFETCHCONTENT_SOURCE_DIR_IMGUI="+imguiSource)
	return nil
}

func ensureVerifiedDownload(ctx context.Context, dest, url, expectedHash, label string, log logFunc) error {
	if ctx == nil {
		ctx = context.Background()
	}
	if err := ctx.Err(); err != nil {
		return err
	}
	if _, err := os.Stat(dest); err == nil {
		if h, hErr := fileHash(dest); hErr == nil && (expectedHash == "" || strings.EqualFold(h, expectedHash)) {
			return nil
		}
		_ = os.Remove(dest)
	}
	log("Downloading %s...", label)
	if err := prereq.Download(ctx, url, dest, expectedHash, nil); err != nil {
		return fmt.Errorf("downloading %s: %w", label, err)
	}
	return nil
}

// extractTarGzStrip1 extracts a .tar.gz archive into destDir, stripping the
// top-level directory component without relying on an external tar binary.
func extractTarGzStrip1(archivePath, destDir string) error {
	f, err := os.Open(archivePath)
	if err != nil {
		return err
	}
	defer f.Close()
	gz, err := gzip.NewReader(f)
	if err != nil {
		return err
	}
	defer gz.Close()

	absDest, err := filepath.Abs(destDir)
	if err != nil {
		return err
	}
	tr := tar.NewReader(gz)
	for {
		hdr, err := tr.Next()
		if err == io.EOF {
			break
		}
		if err != nil {
			return err
		}
		clean := filepath.ToSlash(filepath.Clean(hdr.Name))
		clean = strings.TrimPrefix(clean, "./")
		idx := strings.IndexByte(clean, '/')
		if idx < 0 {
			continue
		}
		rel := clean[idx+1:]
		if rel == "" || rel == "." || strings.HasPrefix(rel, "../") || rel == ".." || filepath.IsAbs(rel) {
			continue
		}
		target := filepath.Join(absDest, filepath.FromSlash(rel))
		if !strings.HasPrefix(target, absDest+string(filepath.Separator)) && target != absDest {
			continue
		}

		switch hdr.Typeflag {
		case tar.TypeDir:
			if err := os.MkdirAll(target, 0755); err != nil {
				return err
			}
		case tar.TypeSymlink:
			if filepath.IsAbs(hdr.Linkname) {
				continue
			}
			linkTarget := filepath.Clean(filepath.Join(filepath.Dir(target), hdr.Linkname))
			if !strings.HasPrefix(linkTarget, absDest+string(filepath.Separator)) {
				continue
			}
			if err := os.MkdirAll(filepath.Dir(target), 0755); err != nil {
				return err
			}
			_ = os.Remove(target)
			if err := os.Symlink(hdr.Linkname, target); err != nil {
				return err
			}
		case tar.TypeReg, tar.TypeRegA:
			if err := os.MkdirAll(filepath.Dir(target), 0755); err != nil {
				return err
			}
			mode := os.FileMode(hdr.Mode) & os.ModePerm
			if mode == 0 {
				mode = 0644
			}
			out, err := os.OpenFile(target, os.O_CREATE|os.O_WRONLY|os.O_TRUNC, mode)
			if err != nil {
				return err
			}
			if _, err := io.Copy(out, tr); err != nil {
				out.Close()
				return err
			}
			if err := out.Close(); err != nil {
				return err
			}
		}
	}
	return nil
}
