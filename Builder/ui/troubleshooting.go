package ui

import (
	"path/filepath"
	"runtime"

	"fyne.io/fyne/v2"
	"fyne.io/fyne/v2/container"
	"fyne.io/fyne/v2/dialog"
	"fyne.io/fyne/v2/theme"
	"fyne.io/fyne/v2/widget"
)

type troubleshootingTopic struct {
	title string
	body  string // Markdown
}

// troubleshootingTopics are the problems players run into most, with their fixes.
func troubleshootingTopics(logPath string, tr func(string) string) []troubleshootingTopic {
	return []troubleshootingTopic{
		{tr("The installation failed"), tr("Everything the Builder printed is in this file:\n\n`") + logPath + "`\n\n" +
			tr("**Copy Logs** on the installation page copies the same text. Attach it when you open an issue on GitHub, together with your headset model.")},
		{tr("The Builder cannot find my Quest"), tr("- Turn on **developer mode** for the headset in the Meta Horizon app on your phone.\n") +
			tr("- Use a USB cable that carries data (some charging cables do not) and plug it straight into the computer.\n") +
			tr("- Put the headset on: a dialog asks to **Allow USB debugging**. Tick **Always allow from this computer** and accept.\n") +
			tr("- Close other programs that use the headset over USB, such as SideQuest, Meta Quest Developer Hub or Android Studio.\n") +
			questConnectionTip(tr)},
		{tr("A download failed or is very slow"), tr("The Builder downloads the Android tools (about 1 GB, once) and the signed SplatQuest launcher. ") +
			tr("It tries each download several times and continues an interrupted one where it stopped, also after a restart.\n\n") +
			tr("If it still fails, check your internet connection, firewall or proxy and press **Install** again.")},
		{tr("The installation stopped halfway"), tr("The headset probably went to sleep because nobody was wearing it. Reconnect it and press **Install** again; when the Builder asks, put the headset on with SplatQuest open and keep it on until the copy ends. ") +
			tr("Files that already arrived are checked and kept, damaged ones are sent again. Your saves are backed up before anything changes.")},
		{tr("Not enough space"), tr("The computer needs about 35 GB free during the installation. Afterwards, **Free Disk Space (Build Cleanup)** on the last page deletes the tools and build files. ") +
			tr("The headset needs about 3 GB free. Free some space (Quest: **Settings > Storage**) and try again.")},
		{tr("\"Unsupported game version\""), tr("The Quest needs the **European** copy of the game with **update 288**. ") +
			tr("Use a clean dump from your own console (folders `code`, `content`, `meta`). ") +
			tr("Select the **base game (v16)** in the first field and the **update 288** folder in the second one, not the other way round.")},
		{tr("\"The installed APK uses a different signing key\""), tr("The headset still has a developer build of the game. ") +
			tr("On the headset page, open **Advanced** and tick **Back up and replace a development APK if needed**: the Builder backs up its saves and online account, replaces it with the signed launcher and puts the saves back.")},
		{tr("I cannot find the game in the headset"), tr("Open **Apps**, choose **Unknown Sources** in the filter at the top right and start **SplatQuest**.")},
		{tr("The build fails with an odd path error"), tr("Brackets, accents or other special characters in a folder name can confuse the compiler. ") +
			tr("Move the game files to a short, plain folder such as `C:\\SplatQuest` and try again.")},
	}
}

// questConnectionTip is the step that depends on the computer's operating system.
func questConnectionTip(tr func(string) string) string {
	switch runtime.GOOS {
	case "windows":
		return tr("- Windows: install the [Oculus ADB Drivers](https://developers.meta.com/horizon/downloads/package/oculus-adb-drivers/) from Meta and replug the headset.")
	case "linux":
		return tr("- Linux: install the Android udev rules (package `android-udev-rules` or `android-tools`) and replug the headset.")
	default:
		return tr("- macOS: no driver is needed. Try another USB port or cable.")
	}
}

// showTroubleshooting opens the troubleshooting guide in a window of the Builder
func (w *Wizard) showTroubleshooting() {
	accordion := widget.NewAccordion()
	for _, t := range troubleshootingTopics(filepath.Join(w.repoRoot, "build", "build.log"), w.tr) {
		body := widget.NewRichTextFromMarkdown(t.body)
		body.Wrapping = fyne.TextWrapWord
		accordion.Append(widget.NewAccordionItem(t.title, body))
	}
	intro := wrappedLabel(w.tr("Click a problem to see how to fix it. If nothing helps, ask on Discord or open an issue on GitHub and attach the build log."))
	content := container.NewBorder(intro, nil, nil, nil, container.NewVScroll(accordion))

	d := dialog.NewCustom(w.tr("Troubleshooting"), w.tr("Close"), content, w.window)
	d.Resize(fyne.NewSize(720, 540))
	d.Show()
}

// troubleshootingButton opens the guide; it sits in the top bar on every page.
func (w *Wizard) troubleshootingButton() *widget.Button {
	return widget.NewButtonWithIcon(w.tr("Troubleshooting"), theme.HelpIcon(), w.showTroubleshooting)
}
