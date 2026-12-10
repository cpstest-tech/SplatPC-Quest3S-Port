package engine

import (
	"archive/tar"
	"archive/zip"
	"context"
	"crypto/sha256"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"io/fs"
	"os"
	"path"
	"path/filepath"
	"regexp"
	"slices"
	"strconv"
	"strings"
	"time"

	"splatquest-builder/prereq"
	"splatquest-builder/proc"
	"splatquest-builder/settings"
)

const questPackage = "com.cpstest.splatquest"
const questRoot = "/sdcard/Android/data/" + questPackage + "/files"
const questStaging = questRoot + "/.install"
const questTransfer = questStaging + "/next"

var versionCodePattern = regexp.MustCompile(`(?m)^\s*versionCode=([0-9]+)\b`)

type QuestDevice struct {
	ADB    string
	Serial string
	Model  string
}

func CheckQuestConnection(ctx context.Context, log func(string, ...interface{})) (QuestDevice, error) {
	return checkQuestConnection(ctx, os.Getenv("ANDROID_SERIAL"), log)
}

func checkQuestConnection(ctx context.Context, serial string, log logFunc) (QuestDevice, error) {
	if serial == "" {
		serial = os.Getenv("ANDROID_SERIAL")
	}
	adb, err := prereq.EnsureQuestADB(ctx, log)
	if err != nil {
		return QuestDevice{}, err
	}
	data, err := proc.CommandContext(ctx, adb, "devices", "-l").CombinedOutput()
	if err != nil {
		return QuestDevice{}, fmt.Errorf("checking USB connection: %w: %s", err, data)
	}
	return pickQuestDevice(adb, string(data), serial, func(serial string) string {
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
	unauthorized, offline, noPermission := false, false, false
	for _, line := range strings.Split(devices, "\n") {
		fields := strings.Fields(line)
		if len(fields) < 2 || (serial != "" && fields[0] != serial) {
			continue
		}
		switch fields[1] {
		case "unauthorized":
			unauthorized = true
		case "offline":
			offline = true
		case "no":
			noPermission = true // "no permissions (...)": missing udev rule on Linux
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
	case offline:
		return QuestDevice{}, fmt.Errorf("the Quest is connected but not responding. Unplug the USB cable, wake the headset and plug it in again")
	case noPermission:
		return QuestDevice{}, fmt.Errorf("this computer is not allowed to talk to the Quest over USB. On Linux, install the Android udev rules (package android-udev or android-tools) and replug the headset")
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
	stage := destination + ".splatquest-part"
	data, err := d.run(ctx, "push", source, stage)
	if err != nil {
		return fmt.Errorf("copying %s to the Quest: %s", filepath.Base(source), strings.TrimSpace(string(data)))
	}
	return d.shell(ctx, "mv -f "+shellQuote(stage)+" "+shellQuote(destination))
}

func keepQuestAwake(ctx context.Context, device QuestDevice, log logFunc) func() {
	const setting = "stay_on_while_plugged_in"
	const proximityOn = "am broadcast -a com.oculus.vrpowermanager.prox_close"
	const proximityOff = "am broadcast -a com.oculus.vrpowermanager.automation_disable"

	previous, err := device.run(ctx, "shell", "settings get global "+setting)
	if err != nil {
		log("Could not read the Quest sleep setting: %v", err)
		return func() {}
	}
	value := strings.TrimSpace(string(previous))
	restore := "settings delete global " + setting
	if value != "null" {
		if _, err := strconv.ParseUint(value, 10, 32); err != nil {
			log("Unexpected Quest sleep setting %q", value)
			return func() {}
		}
		restore = "settings put global " + setting + " " + value
	}

	if err := device.shell(ctx, "svc power stayon true"); err != nil {
		log("Could not keep the Quest screen awake: %v", err)
	}
	if err := device.shell(ctx, "input keyevent KEYCODE_WAKEUP && "+proximityOn); err != nil {
		log("Could not wake the Quest automatically: %v", err)
	}
	return func() {
		cleanup, cancel := context.WithTimeout(context.Background(), 10*time.Second)
		defer cancel()
		if err := device.shell(cleanup, restore); err != nil {
			log("Could not restore the Quest sleep setting: %v", err)
		}
		if err := device.shell(cleanup, proximityOff); err != nil {
			log("Could not release the Quest proximity override: %v", err)
		}
	}
}

// questAppOpen waits until the player has the headset on with SplatQuest open: the headset sleeps when nobody
// wears it, and a sleeping headset drops the USB copy. Nil does not wait (command line).
type questAppOpen func(ctx context.Context, model string) error

func installQuest(ctx context.Context, device QuestDevice, apk string, cfg settings.Configuration,
	progress phaseProgress, appOpen questAppOpen, log logFunc) error {
	version, err := questAPKVersion(apk)
	if err != nil {
		return fmt.Errorf("reading the Quest launcher: %w", err)
	}
	descriptor, err := os.ReadFile(filepath.Join(cfg.OutputDir, "game.json"))
	if err != nil {
		return err
	}
	game, err := decodeQuestGameDescriptor(descriptor)
	if err != nil {
		return err
	}
	if err := device.shell(ctx, "am force-stop "+questPackage); err != nil {
		return err
	}
	backupDir, err := backupQuest(ctx, device, cfg.OutputDir, log)
	if err != nil {
		return fmt.Errorf("backing up Quest saves: %w", err)
	}

	installed, err := installedQuestVersion(ctx, device)
	if err != nil {
		return err
	}
	if installed > version {
		return fmt.Errorf("the installed Quest launcher is newer. Download the matching SplatQuest Builder")
	}
	updateAPK := installed != version || os.Getenv("SPLATQUEST_DIST_DIR") != ""
	if updateAPK && (installed == 0 || cfg.AllowDevMigration) {
		if err := installQuestAPK(ctx, device, apk, backupDir, cfg.AllowDevMigration, log); err != nil {
			return err
		}
		updateAPK = false
	}
	// The launcher prepares its storage folder, and while it is open in a worn headset the headset stays
	// awake for the copy. The app is stopped again before the copied files are moved into place.
	progress("Opening SplatQuest on the Quest", "Waiting for the launcher to prepare storage", nil)
	if err := device.shell(ctx, "am start -n "+questPackage+"/.HubActivity"); err != nil {
		return err
	}
	if err := waitQuestStorage(ctx, device); err != nil {
		return err
	}
	if appOpen != nil {
		progress("Put on your Quest", "Open SplatQuest in the headset, then choose Continue", nil)
		log("Waiting for the player to open SplatQuest in the headset")
		if err := appOpen(ctx, device.Model); err != nil {
			return err
		}
	}
	progress("Checking game files", "Finding files to copy to the Quest", nil)
	transfer, err := stageQuestContent(ctx, device, cfg.OutputDir, progress)
	if err != nil {
		return err
	}
	progress("Installing the game library", "Copying and registering the library on the Quest", nil)
	remote, err := device.questFileHashes(ctx, questStaging, "libGambit.so", "game.json")
	if err != nil {
		return err
	}
	for _, entry := range []struct{ name, hash string }{
		{"libGambit.so", game.Digest}, {"game.json", fmt.Sprintf("%x", sha256.Sum256(descriptor))},
	} {
		if remote[entry.name] == entry.hash {
			continue
		}
		staged := path.Join(questTransfer, entry.name)
		if err := device.push(ctx, filepath.Join(cfg.OutputDir, entry.name), staged); err != nil {
			return err
		}
		transfer.move(staged, path.Join(questStaging, entry.name))
	}
	if updateAPK {
		if err := installQuestAPK(ctx, device, apk, backupDir, false, log); err != nil {
			return err
		}
	}
	if err := device.shell(ctx, "mkdir -p "+questStaging+" && touch "+questStaging+"/installing && am force-stop "+questPackage); err != nil {
		return err
	}
	if err := transfer.apply(ctx, device, backupDir); err != nil {
		return fmt.Errorf("applying Quest files: %w", err)
	}
	if err := applyQuestSettings(ctx, device, cfg, backupDir, progress); err != nil {
		return err
	}
	if err := device.shell(ctx, "rm -rf "+questTransfer+" && rm -f "+questStaging+"/installed.sha256 "+questStaging+"/installing"); err != nil {
		return err
	}
	if err := device.shell(ctx, "am start -n "+questPackage+"/.HubActivity"); err != nil {
		return err
	}
	progress("Waiting for the Quest launcher", "Verifying the game library was imported", nil)
	return waitQuestImport(ctx, device, game.Digest)
}

func installQuestAPK(ctx context.Context, device QuestDevice, apk, backup string, allowMigration bool, log logFunc) error {
	result, err := device.run(ctx, "install", "-r", apk)
	if err == nil {
		return nil
	}
	if !strings.Contains(string(result), "INSTALL_FAILED_UPDATE_INCOMPATIBLE") {
		return fmt.Errorf("installing the Quest launcher: %s", result)
	}
	if !allowMigration {
		return fmt.Errorf("the installed APK uses a different signing key. Allow migration from a development build to back up your saves and replace it")
	}
	log("Backing up private data from the development build")
	if err := backupDevelopmentQuest(ctx, device, backup); err != nil {
		return fmt.Errorf("development backup failed before uninstalling: %w", err)
	}
	if out, err := device.run(ctx, "uninstall", questPackage); err != nil {
		return fmt.Errorf("uninstalling development APK: %s", out)
	}
	if out, err := device.run(ctx, "install", apk); err != nil {
		return fmt.Errorf("installing the launcher after backing up saves to %s: %s", backup, out)
	}
	return nil
}

func installedQuestVersion(ctx context.Context, device QuestDevice) (int, error) {
	data, err := device.run(ctx, "shell", "dumpsys package "+questPackage)
	if err != nil {
		return 0, fmt.Errorf("checking the installed launcher: %s", data)
	}
	if !strings.Contains(string(data), ".HubActivity") {
		return 0, nil
	}
	return parseQuestVersionCode(data), nil
}

// parseQuestVersionCode returns 0 when dumpsys has no readable versionCode, so the
// launcher is reinstalled instead of the whole install failing on a new Horizon OS format.
func parseQuestVersionCode(dumpsys []byte) int {
	match := versionCodePattern.FindSubmatch(dumpsys)
	if len(match) != 2 {
		return 0
	}
	version, err := strconv.Atoi(string(match[1]))
	if err != nil {
		return 0
	}
	return version
}

// HasInstalledGame checks the launcher's import acknowledgement on this headset.
func (d QuestDevice) HasInstalledGame(ctx context.Context) (bool, error) {
	version, err := installedQuestVersion(ctx, d)
	if err != nil || version == 0 {
		return false, err
	}
	descriptor := shellQuote(questStaging + "/game.json")
	receipt := shellQuote(questStaging + "/installed.sha256")
	staging := shellQuote(questStaging + "/installing")
	library := shellQuote(questStaging + "/libGambit.so")
	meta := shellQuote(questRoot + "/meta/meta.xml")
	out, err := d.run(ctx, "shell", "if test ! -e "+staging+" && test -f "+descriptor+" && test -f "+receipt+
		" && test -f "+library+" && test -f "+meta+"; then cat "+receipt+" && cat "+descriptor+"; fi")
	if err != nil {
		return false, fmt.Errorf("checking the game installation on %s: %w", d.Model, err)
	}
	return validQuestInstallReceipt(string(out)), nil
}

func validQuestInstallReceipt(output string) bool {
	receipt, raw, ok := strings.Cut(output, "\n")
	if !ok {
		return false
	}
	var game struct {
		Digest string `json:"sha256"`
	}
	return json.Unmarshal([]byte(raw), &game) == nil && hexHash(game.Digest) &&
		strings.TrimSpace(receipt) == game.Digest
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
			return fmt.Errorf("copied the game, but the launcher did not confirm the import. Open SplatQuest on the Quest and check its status: %w", deadline.Err())
		case <-ticker.C:
		}
	}
}

func waitQuestStorage(ctx context.Context, device QuestDevice) error {
	deadline, cancel := context.WithTimeout(ctx, 60*time.Second)
	defer cancel()
	ticker := time.NewTicker(400 * time.Millisecond)
	defer ticker.Stop()
	for {
		if device.shell(deadline, "test -d "+questRoot) == nil {
			return nil
		}
		select {
		case <-deadline.Done():
			return fmt.Errorf("the Quest launcher did not create its files folder. Open SplatQuest on the headset and retry: %w", deadline.Err())
		case <-ticker.C:
		}
	}
}

var questProtectedNames = []string{"online_identity.ini", "online_session.ini"}
var questSaveNames = append([]string{"save", "mlc01", "settings.ini", "vr.ini"}, questProtectedNames...)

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
	pruneQuestBackups(base, dir, log)
	for _, name := range questSaveNames {
		remote := questRoot + "/" + name
		check := "if test -e " + shellQuote(remote) + "; then "
		if slices.Contains(questProtectedNames, name) {
			check += "if test -r " + shellQuote(remote) + "; then echo present; else echo protected; fi"
		} else {
			check += "echo present"
		}
		out, err := device.run(ctx, "shell", check+"; else echo absent; fi")
		if err != nil {
			return "", fmt.Errorf("checking %s on the Quest: %s", name, out)
		}
		switch strings.TrimSpace(string(out)) {
		case "protected":
			log("Leaving protected online credentials on the Quest (%s).", name)
		case "present":
			if out, err := device.run(ctx, "pull", remote, filepath.Join(dir, name)); err != nil {
				return "", fmt.Errorf("saving %s: %s", name, out)
			}
		}
	}
	return dir, nil
}

// questBackupsKept is how many backups stay in quest-backups; older ones are deleted.
const questBackupsKept = 10

var questBackupName = regexp.MustCompile(`^\d{4}-\d{2}-\d{2}-\d{6}-\d+$`)

// pruneQuestBackups deletes the oldest backups the Builder made beyond questBackupsKept. Their names start with
// the time they were made, so name order is age order. Other folders are left alone, and so is current.
func pruneQuestBackups(base, current string, log logFunc) {
	entries, err := os.ReadDir(base)
	if err != nil {
		return
	}
	var backups []string
	for _, entry := range entries {
		if entry.IsDir() && questBackupName.MatchString(entry.Name()) {
			backups = append(backups, entry.Name())
		}
	}
	slices.Sort(backups)
	for _, name := range backups[:max(0, len(backups)-questBackupsKept)] {
		old := filepath.Join(base, name)
		if old == current {
			continue
		}
		if err := os.RemoveAll(old); err != nil {
			log("Could not delete the old Quest backup %s: %v", old, err)
		} else {
			log("Deleted the old Quest backup %s", old)
		}
	}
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
	if err := tarQuestSaves(ctx, device, dir, "development.tar", "files", found); err != nil {
		return err
	}
	// The online credentials live in the external folder and adb cannot read them, but the
	// debuggable app can. They are deleted with the app, so they must be saved first.
	protected, err := protectedQuestFiles(ctx, device)
	if err != nil {
		return err
	}
	protected = slices.DeleteFunc(protected, func(name string) bool { return slices.Contains(found, name) })
	return tarQuestSaves(ctx, device, dir, "development-external.tar", questRoot, protected)
}

func tarQuestSaves(ctx context.Context, device QuestDevice, dir, name, base string, found []string) error {
	if len(found) == 0 {
		return nil
	}
	for _, item := range found {
		if !isQuestSave(item) {
			return fmt.Errorf("unexpected private backup path %q", item)
		}
	}
	archive := filepath.Join(dir, name)
	out, err := os.OpenFile(archive, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0600)
	if err != nil {
		return err
	}
	cmd := proc.CommandContext(ctx, device.ADB, "-s", device.Serial, "exec-out",
		"run-as "+questPackage+" tar -C "+shellQuote(base)+" -cf - "+strings.Join(found, " "))
	cmd.Stdout = out
	runErr := cmd.Run()
	closeErr := out.Close()
	if runErr != nil {
		return fmt.Errorf("the original app did not allow a private backup of %s: %w", strings.Join(found, ", "), runErr)
	}
	if closeErr != nil {
		return closeErr
	}
	return unpackQuestSaves(archive, dir)
}

// protectedQuestFiles lists the online credential files that adb cannot read.
func protectedQuestFiles(ctx context.Context, device QuestDevice) ([]string, error) {
	var protected []string
	for _, name := range questProtectedNames {
		remote := shellQuote(questRoot + "/" + name)
		out, err := device.run(ctx, "shell", "if test -e "+remote+" && ! test -r "+remote+"; then echo protected; fi")
		if err != nil {
			return nil, fmt.Errorf("checking %s on the Quest: %s", name, out)
		}
		if strings.TrimSpace(string(out)) == "protected" {
			protected = append(protected, name)
		}
	}
	return protected, nil
}

func isQuestSave(name string) bool {
	return slices.Contains(questSaveNames, name)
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

// ADB copies into staging first. The live file tree is touched only after
// every file is present on the headset, and each promotion is a rename.
type questContentTransfer struct {
	snapshot map[string]string
	moves    strings.Builder
}

func (t *questContentTransfer) move(source, target string) {
	fmt.Fprintf(&t.moves, "mkdir -p %s\nmv -f %s %s\n",
		shellQuote(path.Dir(target)), shellQuote(source), shellQuote(target))
}

func (t *questContentTransfer) apply(ctx context.Context, device QuestDevice, backup string) error {
	if t.moves.Len() != 0 {
		local := filepath.Join(backup, "apply.sh")
		remote := questTransfer + "/apply.sh"
		if err := os.WriteFile(local, []byte("set -e\n"+t.moves.String()), 0600); err != nil {
			return err
		}
		if err := device.push(ctx, local, remote); err != nil {
			return err
		}
		if err := device.shell(ctx, "sh "+shellQuote(remote)); err != nil {
			return err
		}
	}
	data, err := json.Marshal(t.snapshot)
	if err != nil {
		return err
	}
	file := filepath.Join(backup, "content.json")
	if err := os.WriteFile(file, data, 0600); err != nil {
		return err
	}
	return device.push(ctx, file, questStaging+"/content.json")
}

func (d QuestDevice) questFileHashes(ctx context.Context, root string, names ...string) (map[string]string, error) {
	trees := make([]string, len(names))
	for i, name := range names {
		trees[i] = shellQuote(name)
	}
	command := "if test -d " + shellQuote(root) + "; then cd " + shellQuote(root) + " || exit; for item in " +
		strings.Join(trees, " ") + "; do if test -e \"$item\"; then find \"$item\" -type f -exec sha256sum {} + || exit; fi; done; fi"
	out, err := d.run(ctx, "shell", command)
	if err != nil {
		return nil, fmt.Errorf("checking files on the Quest: %w: %s", err, out)
	}
	return parseQuestFileHashes(string(out)), nil
}

func parseQuestFileHashes(output string) map[string]string {
	hashes := make(map[string]string)
	for _, line := range strings.Split(output, "\n") {
		digest, file, found := strings.Cut(line, " ")
		if found && hexHash(digest) {
			hashes[strings.TrimPrefix(strings.TrimLeft(file, " "), "*")] = digest
		}
	}
	return hashes
}

func stageQuestContent(ctx context.Context, device QuestDevice, folder string, progress phaseProgress) (*questContentTransfer, error) {
	trees := []string{"content", "meta"}
	live, err := device.questFileHashes(ctx, questRoot, trees...)
	if err != nil {
		return nil, err
	}
	staged, err := device.questFileHashes(ctx, questTransfer, trees...)
	if err != nil {
		return nil, err
	}
	transfer := &questContentTransfer{snapshot: make(map[string]string)}
	var pending []transferFile
	var status WorkProgress
	for _, name := range trees {
		err := filepath.WalkDir(filepath.Join(folder, name), func(file string, entry fs.DirEntry, err error) error {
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
			transfer.snapshot[key] = hash
			if live[key] == hash {
				return nil
			}
			transfer.move(path.Join(questTransfer, key), path.Join(questRoot, key))
			if staged[key] != hash {
				info, err := entry.Info()
				if err != nil {
					return err
				}
				pending = append(pending, transferFile{key, info.Size()})
				status.BytesTotal += info.Size()
			}
			return nil
		})
		if err != nil {
			return nil, err
		}
	}
	if len(pending) > 0 {
		if err := device.checkAvailableQuestSpace(ctx, uint64(status.BytesTotal)+questHeadroom); err != nil {
			return nil, err
		}
		status.Total = len(pending)
		report := reportWork(progress, "Copying game files", "Transferring files to your Quest over USB")
		report(status)
		// A staged file cut short by an interruption fails its hash check on the next run and is sent again,
		// so staged files need no temporary name.
		err := device.pushTree(ctx, folder, questTransfer, pending, func(file transferFile) {
			status.Done++
			status.BytesDone += file.size
			report(status)
		})
		if err != nil {
			return nil, err
		}
	}
	return transfer, nil
}

type transferFile struct {
	path string // relative, with slashes
	size int64
}

// One adb push carries several files: enough to hide the cost of each command (about 45 ms on a Quest 3S),
// few enough for a smooth progress bar and a short command line.
const (
	questPushFiles = 32
	questPushBytes = 128 << 20
)

// pushTree copies files from local to the same relative paths under remote. The folders are created with one
// command, then each folder's files are sent in batches.
func (d QuestDevice) pushTree(ctx context.Context, local, remote string, files []transferFile, done func(transferFile)) error {
	var dirs []string
	byDir := make(map[string][]transferFile)
	for _, file := range files {
		dir := path.Dir(file.path)
		if _, ok := byDir[dir]; !ok {
			dirs = append(dirs, dir)
		}
		byDir[dir] = append(byDir[dir], file)
	}
	for start := 0; start < len(dirs); start += 64 {
		quoted := make([]string, 0, 64)
		for _, dir := range dirs[start:min(start+64, len(dirs))] {
			quoted = append(quoted, shellQuote(path.Join(remote, dir)))
		}
		if err := d.shell(ctx, "mkdir -p "+strings.Join(quoted, " ")); err != nil {
			return err
		}
	}
	for _, dir := range dirs {
		group := byDir[dir]
		for start := 0; start < len(group); {
			end, size := start, int64(0)
			for end < len(group) && end-start < questPushFiles && (end == start || size+group[end].size <= questPushBytes) {
				size += group[end].size
				end++
			}
			args := []string{"push"}
			for _, file := range group[start:end] {
				args = append(args, filepath.Join(local, filepath.FromSlash(file.path)))
			}
			args = append(args, path.Join(remote, dir)+"/")
			if out, err := d.run(ctx, args...); err != nil {
				if ctx.Err() != nil {
					return ctx.Err()
				}
				return fmt.Errorf("copying %s to the Quest: %s", path.Join(dir, path.Base(group[start].path)), strings.TrimSpace(string(out)))
			}
			for _, file := range group[start:end] {
				done(file)
			}
			start = end
		}
	}
	return nil
}

func applyQuestSettings(ctx context.Context, device QuestDevice, cfg settings.Configuration, backup string, progress phaseProgress) error {
	folder := cfg.OutputDir
	progress("Applying Quest settings", "Copying settings and recording the transferred files", nil)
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
			if err := pushMissingQuestSave(ctx, device, saved, questRoot+"/"+name); err != nil {
				return fmt.Errorf("restoring %s: %w", name, err)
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
	return device.push(ctx, settingsFile, questRoot+"/settings.ini")
}

func pushMissingQuestSave(ctx context.Context, device QuestDevice, source, destination string) error {
	info, err := os.Stat(source)
	if err != nil {
		return err
	}
	if !info.IsDir() {
		return device.push(ctx, source, destination)
	}

	output, err := device.run(ctx, "shell", "mktemp -d "+shellQuote(questStaging+"/restore.XXXXXX"))
	if err != nil {
		return fmt.Errorf("creating temporary directory on the Quest: %s: %w", output, err)
	}
	staging := strings.TrimSpace(string(output))
	if path.Dir(staging) != questStaging || !strings.HasPrefix(path.Base(staging), "restore.") {
		return fmt.Errorf("unexpected temporary directory on the Quest: %q", staging)
	}
	defer func() {
		cleanup, cancel := context.WithTimeout(context.Background(), 5*time.Second)
		defer cancel()
		_ = device.shell(cleanup, "rm -rf "+shellQuote(staging))
	}()
	if err := device.shell(ctx, "chmod g+rwx "+shellQuote(staging)); err != nil {
		return err
	}
	err = filepath.WalkDir(source, func(file string, entry fs.DirEntry, err error) error {
		if err != nil || entry.IsDir() {
			return err
		}
		if !entry.Type().IsRegular() {
			return fmt.Errorf("unsupported Quest save file %s", file)
		}
		relative, err := filepath.Rel(source, file)
		if err != nil {
			return err
		}
		return device.push(ctx, file, path.Join(staging, filepath.ToSlash(relative)))
	})
	if err != nil {
		return err
	}
	return device.shell(ctx, "mv -T "+shellQuote(staging)+" "+shellQuote(destination))
}
