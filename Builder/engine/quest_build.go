package engine

import (
	"context"
	"crypto/ed25519"
	"crypto/sha256"
	"crypto/x509"
	"encoding/base64"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"sync"
	"time"

	"splatpc-builder/prereq"
	"splatpc-builder/proc"
)

const questRepository = "https://github.com/cpstest-tech/SplatPC-Quest3S-Port"

type questCompatibility struct {
	ABI      string `json:"abi"`
	Codegen  string `json:"codegen_id"`
	Region   string `json:"region"`
	Revision int    `json:"revision"`
}

type questArtifact struct {
	URL    string `json:"url"`
	SHA256 string `json:"sha256"`
}

type questRelease struct {
	Channel     string `json:"channel"`
	Version     string `json:"version"`
	VersionCode int    `json:"version_code"`
	MinLauncher int    `json:"min_launcher_version_code"`
	Runtime     struct {
		questArtifact
		ABI        string   `json:"abi"`
		CodegenIDs []string `json:"codegen_ids"`
		Signature  string   `json:"sig"`
	} `json:"runtime"`
	Launcher questArtifact `json:"launcher"`
	SDK      questArtifact `json:"sdk"`
}

type questDistribution struct {
	apk string
	sdk string
}

func hexHash(value string) bool {
	if len(value) != 64 || strings.ToLower(value) != value {
		return false
	}
	_, err := hex.DecodeString(value)
	return err == nil
}

func httpsURL(value string) bool {
	parsed, err := url.Parse(value)
	return err == nil && parsed.Scheme == "https" && parsed.Host != "" && parsed.User == nil
}

func resolveQuestDistribution(ctx context.Context, cache, repoRoot string, log logFunc) (questDistribution, error) {
	if dist := os.Getenv("SPLATPC_QUEST_DIST_DIR"); dist != "" {
		files, err := filepath.Glob(filepath.Join(dist, "splatpc-runtime-android-*.zip"))
		if err != nil || len(files) != 1 {
			return questDistribution{}, fmt.Errorf("the local Quest distribution needs one runtime SDK zip")
		}
		hash, err := fileHash(files[0])
		if err != nil {
			return questDistribution{}, err
		}
		dir, err := unpackQuestSDK(files[0], cache, hash)
		return questDistribution{apk: filepath.Join(dist, "SplatPC-Quest-Launcher.apk"), sdk: dir}, err
	}
	feed := os.Getenv("SPLATPC_QUEST_UPDATE_URL")
	if feed == "" {
		feed = questRepository + "/releases/latest/download/update.json"
		if ReleaseTag != "" {
			feed = questRepository + "/releases/download/" + url.PathEscape(ReleaseTag) + "/update.json"
		}
	}
	if !httpsURL(feed) {
		return questDistribution{}, fmt.Errorf("the Quest release feed requires an HTTPS URL")
	}
	req, err := http.NewRequestWithContext(ctx, http.MethodGet, feed, nil)
	if err != nil {
		return questDistribution{}, err
	}
	client := &http.Client{Timeout: 15 * time.Second, CheckRedirect: func(req *http.Request, via []*http.Request) error {
		if len(via) >= 5 || !httpsURL(req.URL.String()) {
			return fmt.Errorf("invalid update feed redirect")
		}
		return nil
	}}
	response, err := client.Do(req)
	if err != nil {
		return questDistribution{}, err
	}
	defer response.Body.Close()
	if response.StatusCode != http.StatusOK {
		return questDistribution{}, fmt.Errorf("Quest release feed returned %s", response.Status)
	}
	var release questRelease
	if err := json.NewDecoder(io.LimitReader(response.Body, 65536)).Decode(&release); err != nil {
		return questDistribution{}, fmt.Errorf("reading Quest release: %w", err)
	}
	key, err := os.ReadFile(filepath.Join(repoRoot, "host-tools", "quest-update-key.der"))
	if err != nil {
		return questDistribution{}, fmt.Errorf("the Builder has no project release key. Use a signed Builder release or select the local CI distribution")
	}
	if err := release.verify(key); err != nil {
		return questDistribution{}, err
	}
	log("Getting the signed launcher and runtime SDK")
	apk, err := cacheQuestAsset(ctx, cache, "launcher.apk", release.Launcher)
	if err != nil {
		return questDistribution{}, err
	}
	archive, err := cacheQuestAsset(ctx, cache, "runtime.zip", release.SDK)
	if err != nil {
		return questDistribution{}, err
	}
	dir, err := unpackQuestSDK(archive, cache, release.SDK.SHA256)
	return questDistribution{apk: apk, sdk: dir}, err
}

func (release questRelease) signedRecord() string {
	return strings.Join([]string{
		"SplatPC-Quest-release-v1", release.Channel, release.Version, strconv.Itoa(release.VersionCode),
		strconv.Itoa(release.MinLauncher), release.Runtime.ABI, release.Runtime.SHA256,
		strings.Join(release.Runtime.CodegenIDs, ","), release.Launcher.SHA256, release.SDK.SHA256, "",
	}, "\n")
}

func (release questRelease) verify(der []byte) error {
	key, err := x509.ParsePKIXPublicKey(der)
	if err != nil {
		return fmt.Errorf("invalid project release key: %w", err)
	}
	public, ok := key.(ed25519.PublicKey)
	signature, decodeErr := base64.StdEncoding.DecodeString(release.Runtime.Signature)
	if !ok || decodeErr != nil || release.Channel != "stable" ||
		releaseVersion(release.Version) != release.VersionCode ||
		release.MinLauncher <= 0 || release.VersionCode < release.MinLauncher ||
		!hexHash(release.Runtime.ABI) || !hexHash(release.Runtime.SHA256) ||
		!hexHash(release.Launcher.SHA256) || !hexHash(release.SDK.SHA256) ||
		len(release.Runtime.CodegenIDs) == 0 || len(release.Runtime.CodegenIDs) > 32 {
		return fmt.Errorf("invalid Quest release identity")
	}
	for _, id := range release.Runtime.CodegenIDs {
		if !hexHash(id) {
			return fmt.Errorf("invalid Quest release codegen identity")
		}
	}
	if !ed25519.Verify(public, []byte(release.signedRecord()), signature) {
		return fmt.Errorf("the Quest release signature is invalid")
	}
	return nil
}

func cacheQuestAsset(ctx context.Context, cache, name string, asset questArtifact) (string, error) {
	if !httpsURL(asset.URL) || !hexHash(asset.SHA256) {
		return "", fmt.Errorf("invalid Quest release asset %s", name)
	}
	target := filepath.Join(cache, asset.SHA256+"-"+name)
	if hash, err := fileHash(target); err == nil && hash == asset.SHA256 {
		return target, nil
	}
	return target, prereq.FetchQuestAsset(ctx, asset.URL, target, asset.SHA256)
}

func unpackQuestSDK(archive, cache, digest string) (string, error) {
	dir := filepath.Join(cache, "sdk-"+digest)
	if _, err := os.Stat(filepath.Join(dir, "quest-compat.json")); err == nil {
		return dir, nil
	}
	stage, err := os.MkdirTemp(cache, ".quest-sdk-*")
	if err != nil {
		return "", err
	}
	defer os.RemoveAll(stage)
	if err := prereq.ExtractQuestArchive(archive, stage); err != nil {
		return "", err
	}
	if err := os.Rename(stage, dir); err != nil {
		return "", err
	}
	return dir, nil
}

func readQuestCompatibility(sdk string) (questCompatibility, error) {
	data, err := os.ReadFile(filepath.Join(sdk, "quest-compat.json"))
	var compat questCompatibility
	if err != nil {
		return compat, err
	}
	if err := json.Unmarshal(data, &compat); err != nil {
		return compat, err
	}
	if compat.Revision != 288 || compat.Region != "EUR" || !hexHash(compat.ABI) || !hexHash(compat.Codegen) {
		return compat, fmt.Errorf("the Quest SDK has an invalid compatibility record")
	}
	return compat, nil
}

func buildQuestGame(ctx context.Context, recompiler, manifest, generated, sdk, output string, jobs int, log logFunc) error {
	compat, err := readQuestCompatibility(sdk)
	if err != nil {
		return err
	}
	fingerprint := proc.CommandContext(ctx, recompiler, "fingerprint", "--manifest", manifest)
	fingerprint.Env = append(os.Environ(), "NO_COLOR=1")
	text, err := fingerprint.CombinedOutput()
	words := strings.Fields(string(text))
	if err != nil || len(words) == 0 || words[len(words)-1] != compat.Codegen {
		return fmt.Errorf("the Builder and Quest runtime come from different versions. Download the matching SplatPC Builder")
	}
	clang, err := prereq.EnsureQuestCompiler(ctx, log)
	if err != nil {
		return err
	}
	generated, err = filepath.Abs(generated)
	if err != nil {
		return err
	}
	sdk, err = filepath.Abs(sdk)
	if err != nil {
		return err
	}
	sources, err := filepath.Glob(filepath.Join(generated, "Gambit_part*.cpp"))
	if err != nil || len(sources) == 0 {
		return fmt.Errorf("no recompiled game sources were produced")
	}
	sources = append(sources, filepath.Join(generated, "Gambit_data.cpp"),
		filepath.Join(generated, "Gambit_register.cpp"), filepath.Join(sdk, "game_info.cpp"))
	target := filepath.Join(sdk, "libsplatpc_runtime.so")
	headerHashes, err := questHeaderDigest(generated)
	if err != nil {
		return err
	}
	objectDir := filepath.Join(filepath.Dir(generated), "quest-objects")
	if err := os.MkdirAll(objectDir, 0755); err != nil {
		return err
	}
	targetFlags := []string{"--target=aarch64-linux-android29", "-march=armv8.2-a+rcpc+dotprod", "-mtune=cortex-a78"}
	compileFlags := append(append([]string{}, targetFlags...), "-std=c++20", "-O3", "-fPIC",
		"-fno-exceptions", "-fno-rtti", "-fno-stack-protector", "-fvisibility=hidden", "-Wno-parentheses-equality",
		"-DRBREW_DISABLE_LOGGING", "-DRBREW_HYPER_OPTIMIZE=1", "-DRBREW_GAME_REVISION=288",
		"-DRBREW_QUEST_ABI=\""+compat.ABI+"\"", "-DRBREW_QUEST_CODEGEN=\""+compat.Codegen+"\"",
		"-I"+generated, "-I"+filepath.Join(sdk, "include"), "-I"+filepath.Join(sdk, "runtime"))
	objects := make([]string, len(sources))
	for i, source := range sources {
		objects[i] = filepath.Join(objectDir, filepath.Base(source)+".o")
	}
	hint := strings.Join(compileFlags, "\n") + "\n" + clang + "\n" + headerHashes
	if err := compileQuestObjects(ctx, clang, compileFlags, sources, objects, hint, jobs, log); err != nil {
		return err
	}
	if err := os.MkdirAll(output, 0755); err != nil {
		return err
	}
	response, err := os.CreateTemp(objectDir, ".link-*.rsp")
	if err != nil {
		return err
	}
	defer os.Remove(response.Name())
	for _, path := range objects {
		if _, err := fmt.Fprintln(response, strconv.Quote(filepath.ToSlash(path))); err != nil {
			response.Close()
			return err
		}
	}
	if err := response.Close(); err != nil {
		return err
	}
	lib := filepath.Join(output, "libGambit.so")
	staged := lib + ".next"
	defer os.Remove(staged)
	linkFlags := append(targetFlags, "-shared", "-Wl,--no-undefined", "-Wl,-soname,libGambit.so",
		"-Wl,-Bsymbolic-functions", "-Wl,--strip-debug", "@"+response.Name(), target, "-o", staged)
	if err := runCmdWithLog(proc.CommandContext(ctx, clang, linkFlags...), log); err != nil {
		return err
	}
	if err := os.Rename(staged, lib); err != nil {
		return err
	}
	digest, err := fileHash(lib)
	if err != nil {
		return err
	}
	descriptor := struct {
		questCompatibility
		Digest string `json:"sha256"`
	}{compat, digest}
	data, err := json.Marshal(descriptor)
	if err != nil {
		return err
	}
	return os.WriteFile(filepath.Join(output, "game.json"), data, 0600)
}

func questHeaderDigest(dir string) (string, error) {
	files, err := filepath.Glob(filepath.Join(dir, "*.h"))
	if err != nil {
		return "", err
	}
	var result strings.Builder
	for _, file := range files {
		digest, err := fileHash(file)
		if err != nil {
			return "", err
		}
		fmt.Fprintln(&result, filepath.Base(file), digest)
	}
	return result.String(), nil
}

func compileQuestObjects(ctx context.Context, clang string, flags, sources, objects []string, hint string, jobs int, log logFunc) error {
	ctx, cancel := context.WithCancel(ctx)
	defer cancel()
	work := make(chan int)
	var workers sync.WaitGroup
	var firstError error
	var fail sync.Once
	for i := 0; i < min(max(1, jobs), len(sources)); i++ {
		workers.Add(1)
		go func() {
			defer workers.Done()
			for index := range work {
				if err := compileQuestObject(ctx, clang, flags, sources[index], objects[index], hint, log); err != nil {
					fail.Do(func() { firstError = err; cancel() })
				}
			}
		}()
	}
send:
	for index := range sources {
		select {
		case work <- index:
		case <-ctx.Done():
			break send
		}
	}
	close(work)
	workers.Wait()
	if firstError != nil {
		return firstError
	}
	return ctx.Err()
}

func compileQuestObject(ctx context.Context, clang string, flags []string, source, object, hint string, log logFunc) error {
	digest, err := fileHash(source)
	if err != nil {
		return err
	}
	stamp := fmt.Sprintf("%x", sha256.Sum256([]byte(digest+"\n"+hint)))
	old, _ := os.ReadFile(object + ".sha256")
	if string(old) == stamp {
		if _, err := os.Stat(object); err == nil {
			return nil
		}
	}
	staged := object + ".next"
	defer os.Remove(staged)
	args := append(append([]string{}, flags...), "-c", source, "-o", staged)
	if err := runCmdWithLog(proc.CommandContext(ctx, clang, args...), log); err != nil {
		return err
	}
	if err := os.Rename(staged, object); err != nil {
		return err
	}
	return os.WriteFile(object+".sha256", []byte(stamp), 0600)
}
