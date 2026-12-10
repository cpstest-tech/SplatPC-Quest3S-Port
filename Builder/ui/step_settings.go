package ui

import (
	"errors"
	"fmt"

	"fyne.io/fyne/v2"
	"fyne.io/fyne/v2/container"
	"fyne.io/fyne/v2/dialog"
	"fyne.io/fyne/v2/theme"
	"fyne.io/fyne/v2/widget"

	"splatquest-builder/roms"
	"splatquest-builder/settings"
)

type StepSettingsView struct {
	wizard        *Wizard
	syncingOnline bool

	container *fyne.Container

	pseudoEntry      *widget.Entry
	langSelect       *widget.Select
	onlineCheck      *widget.Check
	onlineErrorLabel *widget.Label

	importBtn *widget.Button
	prevBtn   *widget.Button
	nextBtn   *widget.Button
}

func NewStepSettingsView(w *Wizard) *StepSettingsView {
	v := &StepSettingsView{
		wizard: w,
	}
	v.initUI()
	v.SyncUIFromConfig()
	return v
}

func (v *StepSettingsView) initUI() {
	title := widget.NewLabelWithStyle(v.wizard.tr("settings"), fyne.TextAlignLeading, fyne.TextStyle{Bold: true})

	cfg := &v.wizard.config

	v.importBtn = widget.NewButtonWithIcon(v.wizard.tr("Import Existing settings.ini..."), theme.DocumentIcon(), func() {
		v.wizard.pickPath(v.wizard.tr("Import Existing settings.ini"), false, func(filePath string) {
			if err := settings.LoadSettingsIni(filePath, &v.wizard.config); err != nil {
				dialog.ShowError(fmt.Errorf(v.wizard.tr("failed to load settings.ini: %w"), err), v.wizard.window)
				return
			}
			v.SyncUIFromConfig()
			dialog.ShowInformation(v.wizard.tr("Settings Imported"), fmt.Sprintf(v.wizard.tr("Successfully imported settings from:\n%s"), filePath), v.wizard.window)
		})
	})

	// 1. Profile & Nickname
	v.pseudoEntry = widget.NewEntry()
	v.pseudoEntry.SetText(cfg.PlayerName)
	v.pseudoEntry.SetPlaceHolder(v.wizard.tr("E.g. Inkling (10 characters max)"))
	v.pseudoEntry.OnChanged = func(val string) {
		cfg.PlayerName = val
	}
	pseudoHelp := widget.NewLabelWithStyle(v.wizard.tr("Name displayed in-game (replaces the default 'default' nickname)"), fyne.TextAlignLeading, fyne.TextStyle{Italic: true})

	var langNames []string
	selectedIndex := 0
	for i, l := range settings.QuestLanguages() {
		langNames = append(langNames, l.Name)
		if l.ID == cfg.LanguageID {
			selectedIndex = i
		}
	}
	v.langSelect = widget.NewSelect(langNames, func(selected string) {
		for _, l := range settings.QuestLanguages() {
			if l.Name == selected {
				cfg.LanguageID = l.ID
				break
			}
		}
	})
	v.langSelect.SetSelectedIndex(selectedIndex)

	accountCard := widget.NewCard(v.wizard.tr("Player Profile & Language"), "",
		container.NewVBox(
			container.NewBorder(nil, nil, nil, v.importBtn, widget.NewLabel("")),
			widget.NewLabelWithStyle(v.wizard.tr("In-game Nickname (Mii / Profile):"), fyne.TextAlignLeading, fyne.TextStyle{Bold: true}),
			v.pseudoEntry,
			pseudoHelp,
			widget.NewSeparator(),
			widget.NewLabelWithStyle(v.wizard.tr("game_language"), fyne.TextAlignLeading, fyne.TextStyle{Bold: true}),
			v.langSelect,
		),
	)

	// 2. Online Multiplayer: the project server is the only one the build can authenticate with.
	v.onlineErrorLabel = widget.NewLabelWithStyle(
		v.wizard.tr("⚠️ Online play needs update 288. Add it on the Game files page."),
		fyne.TextAlignLeading,
		fyne.TextStyle{Bold: true},
	)
	v.onlineErrorLabel.Wrapping = fyne.TextWrapWord
	v.onlineErrorLabel.Importance = widget.DangerImportance
	v.onlineErrorLabel.Hide()

	v.onlineCheck = widget.NewCheck(v.wizard.tr("Enable Online (requires v288)"), func(b bool) {
		if v.syncingOnline {
			return
		}
		if b && !v.wizard.hasV288() {
			v.wizard.config.EnableOnline = false
			v.syncingOnline = true
			v.onlineCheck.SetChecked(false)
			v.syncingOnline = false
			v.onlineErrorLabel.Show()
			if v.wizard.window != nil {
				dialog.ShowError(
					errors.New(v.wizard.tr("Online play needs update 288.\n\nGo back to the Game files page and add the European update 288.")),
					v.wizard.window,
				)
			}
			return
		}
		v.wizard.config.EnableOnline = b
		if b {
			v.onlineErrorLabel.Hide()
		}
	})

	onlineHelp := widget.NewLabelWithStyle(v.wizard.tr("Your online account is created on the headset the first time you play online, and stays there. The friends list is in the headset menu."), fyne.TextAlignLeading, fyne.TextStyle{Italic: true})
	onlineHelp.Wrapping = fyne.TextWrapWord

	onlineCard := widget.NewCard(v.wizard.tr("🌐 Online Multiplayer"), "",
		container.NewVBox(
			v.onlineCheck,
			v.onlineErrorLabel,
			widget.NewLabelWithStyle(v.wizard.tr("Server: ")+settings.ProjectServer.Name, fyne.TextAlignLeading, fyne.TextStyle{Bold: true}),
			onlineHelp,
		),
	)

	v.prevBtn = widget.NewButtonWithIcon(v.wizard.tr("back"), theme.NavigateBackIcon(), func() {
		if v.wizard.config.QuestBundlePath != "" {
			v.wizard.GoToStep(StepSource)
		} else {
			v.wizard.GoToStep(StepRoms)
		}
	})

	v.nextBtn = widget.NewButtonWithIcon(v.wizard.tr("continue"), theme.NavigateNextIcon(), func() {
		if err := settings.ValidateQuestPlayerName(cfg.PlayerName, cfg.EnableOnline); err != nil {
			dialog.ShowInformation(v.wizard.tr("settings"), v.wizard.tr(err.Error()), v.wizard.window)
			return
		}
		v.wizard.GoToStep(StepBuildConfig)
	})
	v.nextBtn.Importance = widget.HighImportance

	topBar := container.NewVBox(
		title,
		widget.NewSeparator(),
	)

	bottomBar := container.NewBorder(
		nil, nil,
		v.prevBtn,
		v.nextBtn,
	)

	v.container = container.NewBorder(
		topBar,
		bottomBar,
		nil,
		nil,
		container.NewVScroll(
			container.NewVBox(
				accountCard,
				widget.NewSeparator(),
				onlineCard,
			),
		),
	)
}

func (v *StepSettingsView) SyncUIFromConfig() {
	cfg := &v.wizard.config
	v.pseudoEntry.SetText(cfg.PlayerName)

	hasV288 := v.wizard.hasV288()
	hasSource := cfg.BaseDumpPath != "" || roms.HasMetaFile(cfg.OutputDir)
	if !hasV288 {
		if hasSource {
			cfg.EnableOnline = false
		}
		v.onlineErrorLabel.Show()
	} else {
		v.onlineErrorLabel.Hide()
	}

	effectiveOnline := cfg.EnableOnline && hasV288
	v.syncingOnline = true
	v.onlineCheck.SetChecked(effectiveOnline)
	v.syncingOnline = false

	for i, l := range settings.QuestLanguages() {
		if l.ID == cfg.LanguageID {
			v.langSelect.SetSelectedIndex(i)
			break
		}
	}

}

func (v *StepSettingsView) Container() fyne.CanvasObject {
	return v.container
}
