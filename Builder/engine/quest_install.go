package engine

import (
	"archive/tar"
	"archive/zip"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"io/fs"
	"os"
	"path"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
	"time"

	"splatpc-builder/prereq"
	"splatpc-builder/proc"
	"splatpc-builder/settings"
)

const questPackage = "org.rebrewu.splatoon"
const questRoot = "/sdcard/Android/data/" + questPackage + "/files"
const questStaging = questRoot + "/.install"

var versionCodePattern = regexp.MustCompile(`(?m)^\s*versionCode=([0-9]+)\b`)

type QuestDevice struct {
	ADB    string
	Serial string
	Model  string
}

func CheckQuestConnection(ctx context.Context, log func(string, ...interface{})) (QuestDevice, error) {
	adb, err := prereq.EnsureQuestADB(ctx, log)
	if err != nil {
		return QuestDevice{}, err
	}
	data, err := proc.CommandContext(ctx, adb, "devices", "-l").CombinedOutput()
	if err != nil {
		return QuestDevice{}, fmt.Errorf("checking USB connection: %w: %s", err, data)
	}
	return pickQuestDevice(adb, string(data), os.Getenv("ANDROID_SERIAL"), func(serial string) string {
		dev := QuestDevice{ADB: adb, Serial: serial}
		data, err := dev.run(ctx, "shell", "getprop ro.product.model")
		if err != nil {
			return ""
		}
		return strings.TrimSpace(string(data))
	})
}

func pickQuestDevice(adb, devices, serial string, model func(string) string) (QuestDevice, error) {
	var matches []QuestDevice
	unauthorized := false
	for _, line := range strings.Split(devices, "\n") {
		fields := strings.Fields(line)
		if len(fields) < 2 || (serial != "" && fields[0] != serial) {
			continue
		}
		switch fields[1] {
		case "unauthorized":
			unauthorized = true
		case "device":
			name := model(fields[0])
			if strings.Contains(strings.ToLower(name), "quest") {
				matches = append(matches, QuestDevice{ADB: adb, Serial: fields[0], Model: name})
			}
		}
	}
	switch {
	case len(matches) == 1:
		return matches[0], nil
	case len(matches) > 1:
		return QuestDevice{}, fmt.Errorf("more than one Quest is connected. Disconnect the other headsets")
	case unauthorized:
		return QuestDevice{}, fmt.Errorf("allow USB debugging inside the headset and try again")
	default:
		return QuestDevice{}, fmt.Errorf("connect an awake Quest by USB and enable developer mode")
	}
}

func (d QuestDevice) run(ctx context.Context, args ...string) ([]byte, error) {
	return proc.CommandContext(ctx, d.ADB, append([]string{"-s", d.Serial}, args...)...).CombinedOutput()
}

func shellQuote(value string) string {
	return "'" + strings.ReplaceAll(value, "'", "'\"'\"'") + "'"
}

func (d QuestDevice) shell(ctx context.Context, command string) error {
	out, err := d.run(ctx, "shell", command)
	if err != nil {
		return fmt.Errorf("%w: %s", err, strings.TrimSpace(string(out)))
	}
	return nil
}

func (d QuestDevice) push(ctx context.Context, source, destination string) error {
	if err := d.shell(ctx, "mkdir -p "+shellQuote(path.Dir(destination))); err != nil {
		return err
	}
	stage := destination + ".splatpc-part"
	data, err := d.run(ctx, "push", source, stage)
	if err != nil {
		return fmt.Errorf("copying %s to the Quest: %s", filepath.Base(source), strings.TrimSpace(string(data)))
	}
	return d.shell(ctx, "mv -f "+shellQuote(stage)+" "+shellQuote(destination))
}

func installQuest(ctx context.Context, device QuestDevice, apk string, cfg settings.Configuration,
	progress func(done, total int), log logFunc) error {
	version, err := questAPKVersion(apk)
	if err != nil {
		return fmt.Errorf("reading the Quest launcher: %w", err)
	}
	if err := device.shell(ctx, "am force-stop "+questPackage); err != nil {
		return err
	}
	backupDir, err := backupQuest(ctx, device, cfg.OutputDir, log)
	if err != nil {
		return fmt.Errorf("backing up Quest saves: %w", err)
	}

	var result []byte
	installed, err := installedQuestVersion(ctx, device)
	if err != nil {
		return err
	}
	if installed > version {
		return fmt.Errorf("the installed Quest launcher is newer. Download the matching SplatPC Builder")
	}
	if installed != version || os.Getenv("SPLATPC_QUEST_DIST_DIR") != "" {
		result, err = device.run(ctx, "install", "-r", apk)
	}
	if err != nil {
		if !strings.Contains(string(result), "INSTALL_FAILED_UPDATE_INCOMPATIBLE") {
			return fmt.Errorf("installing the Quest launcher: %s", result)
		}
		if !cfg.AllowDevMigration {
			return fmt.Errorf("the installed APK uses a different signing key. Allow migration from a development build to back up your saves and replace it")
		}
		log("Backing up private data from the development build")
		if err := backupDevelopmentQuest(ctx, device, backupDir); err != nil {
			return fmt.Errorf("development backup failed before uninstalling: %w", err)
		}
		if out, err := device.run(ctx, "uninstall", questPackage); err != nil {
			return fmt.Errorf("uninstalling development APK: %s", out)
		}
		if out, err := device.run(ctx, "install", apk); err != nil {
			return fmt.Errorf("installing the launcher after backing up saves to %s: %s", backupDir, out)
		}
	}
	if err := device.shell(ctx, "am start -n "+questPackage+"/.HubActivity"); err != nil {
		return err
	}
	if err := waitQuestStorage(ctx, device); err != nil {
		return err
	}
	if err := device.shell(ctx, "am force-stop "+questPackage); err != nil {
		return err
	}
	if err := device.shell(ctx, "mkdir -p "+questStaging+" && touch "+questStaging+"/installing"); err != nil {
		return err
	}
	if err := syncQuestFiles(ctx, device, cfg, backupDir, progress); err != nil {
		return err
	}
	descriptor, err := os.ReadFile(filepath.Join(cfg.OutputDir, "game.json"))
	if err != nil {
		return err
	}
	remote, _ := device.run(ctx, "shell", "cat "+questStaging+"/game.json")
	if strings.TrimSpace(string(remote)) != strings.TrimSpace(string(descriptor)) ||
		device.shell(ctx, "test -f "+questStaging+"/libGambit.so") != nil {
		for _, name := range []string{"libGambit.so", "game.json"} {
			if err := device.push(ctx, filepath.Join(cfg.OutputDir, name), questStaging+"/"+name); err != nil {
				return err
			}
		}
	}
	if err := device.shell(ctx, "rm -f "+questStaging+"/installing"); err != nil {
		return err
	}
	if err := device.shell(ctx, "am start -n "+questPackage+"/.HubActivity"); err != nil {
		return err
	}
	var game struct {
		Digest string `json:"sha256"`
	}
	if err := json.Unmarshal(descriptor, &game); err != nil || !hexHash(game.Digest) {
		return fmt.Errorf("invalid local Quest game descriptor")
	}
	return waitQuestImport(ctx, device, game.Digest)
}

func installedQuestVersion(ctx context.Context, device QuestDevice) (int, error) {
	data, err := device.run(ctx, "shell", "dumpsys package "+questPackage)
	if err != nil {
		return 0, fmt.Errorf("checking the installed launcher: %s", data)
	}
	if !strings.Contains(string(data), ".HubActivity") {
		return 0, nil
	}
	match := versionCodePattern.FindSubmatch(data)
	if len(match) != 2 {
		return 0, fmt.Errorf("could not identify the installed Quest launcher version")
	}
	return strconv.Atoi(string(match[1]))
}

func questAPKVersion(apk string) (int, error) {
	reader, err := zip.OpenReader(apk)
	if err != nil {
		return 0, err
	}
	defer reader.Close()
	config, err := reader.Open("assets/launcher.json")
	if err != nil {
		return 0, err
	}
	defer config.Close()
	var info struct {
		VersionCode int `json:"version_code"`
	}
	if err := json.NewDecoder(io.LimitReader(config, 65536)).Decode(&info); err != nil {
		return 0, err
	}
	if info.VersionCode < 1 {
		return 0, fmt.Errorf("invalid launcher version code")
	}
	return info.VersionCode, nil
}

func waitQuestImport(ctx context.Context, device QuestDevice, hash string) error {
	deadline, cancel := context.WithTimeout(ctx, 90*time.Second)
	defer cancel()
	ticker := time.NewTicker(time.Second)
	defer ticker.Stop()
	for {
		out, err := device.run(deadline, "shell", "cat "+questStaging+"/installed.sha256")
		if err == nil && strings.TrimSpace(string(out)) == hash {
			return nil
		}
		select {
		case <-deadline.Done():
			return fmt.Errorf("copied the game, but the launcher did not confirm the import. Open SplatPC on the Quest and check its status: %w", deadline.Err())
		case <-ticker.C:
		}
	}
}

func waitQuestStorage(ctx context.Context, device QuestDevice) error {
	deadline, cancel := context.WithTimeout(ctx, 15*time.Second)
	defer cancel()
	ticker := time.NewTicker(400 * time.Millisecond)
	defer ticker.Stop()
	for {
		if device.shell(deadline, "test -d "+questRoot) == nil {
			return nil
		}
		select {
		case <-deadline.Done():
			return fmt.Errorf("the Quest launcher did not create its files folder. Open SplatPC on the headset and retry: %w", deadline.Err())
		case <-ticker.C:
		}
	}
}

var questSaveNames = []string{"mlc01", "settings.ini", "vr.ini", "online_identity.ini", "online_session.ini"}

func backupQuest(ctx context.Context, device QuestDevice, folder string, log logFunc) (string, error) {
	base := filepath.Join(folder, "quest-backups")
	if err := os.MkdirAll(base, 0700); err != nil {
		return "", err
	}
	dir, err := os.MkdirTemp(base, time.Now().Format("2006-01-02-150405-"))
	if err != nil {
		return "", err
	}
	log("Quest backup: %s", dir)
	for _, name := range questSaveNames {
		remote := questRoot + "/" + name
		out, err := device.run(ctx, "shell", "if test -e "+remote+"; then echo present; else echo absent; fi")
		if err != nil {
			return "", fmt.Errorf("checking %s on the Quest: %s", name, out)
		}
		if strings.TrimSpace(string(out)) == "present" {
			if out, err := device.run(ctx, "pull", remote, filepath.Join(dir, name)); err != nil {
				return "", fmt.Errorf("saving %s: %s", name, out)
			}
		}
	}
	return dir, nil
}

func BackupQuestSaves(ctx context.Context, folder string) (string, error) {
	ignore := func(string, ...interface{}) {}
	device, err := CheckQuestConnection(ctx, ignore)
	if err != nil {
		return "", err
	}
	if err := device.shell(ctx, "am force-stop "+questPackage); err != nil {
		return "", err
	}
	return backupQuest(ctx, device, folder, ignore)
}

func RestoreQuestSaves(ctx context.Context, folder, backup string) error {
	device, err := CheckQuestConnection(ctx, func(string, ...interface{}) {})
	if err != nil {
		return err
	}
	if err := device.shell(ctx, "am force-stop "+questPackage); err != nil {
		return err
	}
	if _, err := backupQuest(ctx, device, folder, func(string, ...interface{}) {}); err != nil {
		return fmt.Errorf("backing up current saves before restoring: %w", err)
	}
	restored := 0
	for _, name := range questSaveNames {
		root := filepath.Join(backup, name)
		if _, err := os.Stat(root); os.IsNotExist(err) {
			continue
		} else if err != nil {
			return err
		}
		err := filepath.WalkDir(root, func(file string, entry fs.DirEntry, err error) error {
			if err != nil {
				return err
			}
			if entry.IsDir() {
				return nil
			}
			if !entry.Type().IsRegular() {
				return fmt.Errorf("invalid Quest backup file %s", file)
			}
			rel, err := filepath.Rel(backup, file)
			if err != nil {
				return err
			}
			if err := device.push(ctx, file, questRoot+"/"+filepath.ToSlash(rel)); err != nil {
				return err
			}
			restored++
			return nil
		})
		if err != nil {
			return err
		}
	}
	if restored == 0 {
		return fmt.Errorf("the selected folder has no Quest saves or settings")
	}
	return nil
}

func backupDevelopmentQuest(ctx context.Context, device QuestDevice, dir string) error {
	list := strings.Join(questSaveNames, " ")
	script := "cd files && for f in " + list + "; do if test -e \"$f\"; then echo \"$f\"; fi; done"
	raw, err := device.run(ctx, "shell", "run-as "+questPackage+" sh -c "+shellQuote(script))
	if err != nil {
		return fmt.Errorf("the original app did not allow a private backup: %s", raw)
	}
	found := strings.Fields(string(raw))
	if len(found) == 0 {
		return nil
	}
	for _, name := range found {
		if !isQuestSave(name) {
			return fmt.Errorf("unexpected private backup path %q", name)
		}
	}
	archive := filepath.Join(dir, "development.tar")
	out, err := os.OpenFile(archive, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0600)
	if err != nil {
		return err
	}
	cmd := proc.CommandContext(ctx, device.ADB, "-s", device.Serial, "exec-out",
		"run-as "+questPackage+" tar -C files -cf - "+strings.Join(found, " "))
	cmd.Stdout = out
	runErr := cmd.Run()
	closeErr := out.Close()
	if runErr != nil {
		return runErr
	}
	if closeErr != nil {
		return closeErr
	}
	return unpackQuestSaves(archive, dir)
}

func isQuestSave(name string) bool {
	for _, item := range questSaveNames {
		if name == item {
			return true
		}
	}
	return false
}

func unpackQuestSaves(archive, dir string) error {
	file, err := os.Open(archive)
	if err != nil {
		return err
	}
	defer file.Close()
	entries := tar.NewReader(file)
	for {
		entry, err := entries.Next()
		if errors.Is(err, io.EOF) {
			return nil
		}
		if err != nil {
			return err
		}
		name := path.Clean(entry.Name)
		top, _, _ := strings.Cut(name, "/")
		if !fs.ValidPath(name) || !filepath.IsLocal(filepath.FromSlash(name)) ||
			strings.Contains(name, "\\") || !isQuestSave(top) {
			return fmt.Errorf("invalid development backup entry %q", entry.Name)
		}
		target := filepath.Join(dir, "development", filepath.FromSlash(name))
		switch entry.Typeflag {
		case tar.TypeDir:
			if err := os.MkdirAll(target, 0700); err != nil {
				return err
			}
		case tar.TypeReg, tar.TypeRegA:
			if err := os.MkdirAll(filepath.Dir(target), 0700); err != nil {
				return err
			}
			out, err := os.OpenFile(target, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0600)
			if err != nil {
				return err
			}
			_, copyErr := io.Copy(out, entries)
			if err := errors.Join(copyErr, out.Close()); err != nil {
				return err
			}
		default:
			return fmt.Errorf("unsupported development backup entry %q", entry.Name)
		}
	}
}

func syncQuestFiles(ctx context.Context, device QuestDevice, cfg settings.Configuration, backup string, progress func(int, int)) error {
	folder := cfg.OutputDir
	remoteIndex := questStaging + "/content.json"
	previous := make(map[string]string)
	raw, _ := device.run(ctx, "shell", "cat "+remoteIndex)
	if json.Unmarshal(raw, &previous) != nil {
		previous = nil
	}
	snapshot := make(map[string]string)
	var pending []string
	for _, name := range []string{"content", "meta"} {
		tree := filepath.Join(folder, name)
		err := filepath.WalkDir(tree, func(file string, entry fs.DirEntry, err error) error {
			if err != nil {
				return err
			}
			if err := ctx.Err(); err != nil {
				return err
			}
			if entry.IsDir() {
				return nil
			}
			if !entry.Type().IsRegular() {
				return fmt.Errorf("unsupported game file %s", file)
			}
			relative, err := filepath.Rel(folder, file)
			if err != nil {
				return err
			}
			key := filepath.ToSlash(relative)
			hash, err := fileHash(file)
			if err != nil {
				return err
			}
			snapshot[key] = hash
			if previous[key] != hash {
				pending = append(pending, key)
			}
			return nil
		})
		if err != nil {
			return err
		}
	}
	progress(0, len(pending))
	for i, file := range pending {
		if err := device.push(ctx, filepath.Join(folder, filepath.FromSlash(file)), questRoot+"/"+file); err != nil {
			return err
		}
		progress(i+1, len(pending))
	}
	for _, name := range questSaveNames {
		// Prefer any saved copy on the PC only when the device has no current file.
		if name == "settings.ini" {
			continue
		}
		for _, source := range []string{backup, filepath.Join(backup, "development"), folder} {
			saved := filepath.Join(source, name)
			if _, err := os.Stat(saved); err != nil {
				continue
			}
			if device.shell(ctx, "test -e "+questRoot+"/"+name) == nil {
				break
			}
			if out, err := device.run(ctx, "push", saved, questRoot+"/"+name); err != nil {
				return fmt.Errorf("restoring %s: %s", name, out)
			}
			break
		}
	}
	settingsDir := filepath.Join(backup, "prepared")
	if err := os.MkdirAll(settingsDir, 0700); err != nil {
		return err
	}
	settingsFile := filepath.Join(settingsDir, "settings.ini")
	for _, root := range []string{backup, filepath.Join(backup, "development"), folder} {
		source := filepath.Join(root, "settings.ini")
		if _, err := os.Stat(source); err == nil {
			if err := copySingleFile(source, settingsFile); err != nil {
				return err
			}
			break
		}
	}
	if err := settings.WriteQuestSettingsIni(cfg, settingsDir); err != nil {
		return err
	}
	if err := device.push(ctx, settingsFile, questRoot+"/settings.ini"); err != nil {
		return err
	}
	data, err := json.Marshal(snapshot)
	if err != nil {
		return err
	}
	file := filepath.Join(backup, "content.json")
	if err := os.WriteFile(file, data, 0600); err != nil {
		return err
	}
	return device.push(ctx, file, remoteIndex)
}
