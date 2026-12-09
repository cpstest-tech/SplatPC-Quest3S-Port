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

// troubleshootingTopics are the problems players run into most, with their fixes
func troubleshootingTopics(logPath string, tr func(string) string) []troubleshootingTopic {
	topics := []troubleshootingTopic{
		{tr("The build failed"), tr("Everything the build printed is in this file:\n\n`") + logPath + "`\n\n" +
			tr("**Copy Logs** on the build page copies the same output. Attach it when you open an issue on GitHib.")},
		{tr("Tools are missing"), tr("The **Prerequisites** page lists what is missing.\n\n") +
			tr("- Click **Download & Install Dependencies (100% Userspace)** to download CMake, Python, Ninja, and the C++ toolchain directly from official sources into your user cache — no root or administrator password needed.\n") +
			tr("- After the build finishes, you can delete all downloaded dependencies and build files from the final page (or automatically via Step 3) to reclaim disk space.\n") +
			tr("- Alternatively, you can still use **Run in Terminal (System)** or your distribution's package manager.")},
		{tr("\"Visual Studio is not installed\" although it is"), tr("The Builder needs the **C++** part of Visual Studio. ") +
			tr("Open the **Visual Studio Installer**, click **Modify** and tick **Desktop development with C++**. ") +
			tr("**Install missing tools** does this for you when it finds a Visual Studio without C++.")},
		{tr("CMake cannot build with Visual Studio 2026"), tr("Visual Studio 2026 needs CMake 4.2 or newer:\n\n") +
			"`winget install --id Kitware.CMake -e`"},
		{tr("Python is not found"), tr("Install Python 3.12 or newer, for example `winget install --id Python.Python.3.13 -e`.\n\n") +
			tr("- Windows: if typing `python` opens the Microsoft Store, that is only a shortcut. The Builder also tries `py -3`. ") +
			tr("Turning the shortcuts off under *Settings > Apps > Advanced app settings > App execution aliases* helps other programs too.\n") +
			tr("- Linux: Debian 12 and Ubuntu 22.04 ship an older Python. Install a newer one or use a newer release.")},
		{tr("\"Unsupported game version\""), tr("The Quest needs the **European** copy of the game with **update 288**. ") +
			tr("Use a clean dump from your own console (folders `code`, `content`, `meta`). ") +
			tr("Select the **base game (v16)** as the base ROM and add the v288 update with **Add update or mod...**, not the other way round.")},
		{tr("The build fails with an odd path error"), tr("Brackets, accents or other special characters in a folder name ") +
			tr("(for example `...-main(1)` after downloading the ZIP twice) can break the C++ tools. ") +
			tr("Move the files to a short, plain folder such as `C:\\SplatPC` and build again.")},
		{tr("My prepared files are not detected"), tr("The Builder looks in the folder of its last successful build and in its default `Game` folder. ") +
			tr("Files prepared in another folder (or by an older setup) are found once the Builder has prepared them in that folder.")},
	}
	if runtime.GOOS != "windows" {
		// The Visual Studio and winget topics only apply to Windows
		topics = append(topics[:2], topics[4:]...)
	}
	return topics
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

// troubleshootingButton opens the guidek it sits in the top bar on every page
func (w *Wizard) troubleshootingButton() *widget.Button {
	return widget.NewButtonWithIcon(w.tr("Troubleshooting"), theme.HelpIcon(), w.showTroubleshooting)
}
