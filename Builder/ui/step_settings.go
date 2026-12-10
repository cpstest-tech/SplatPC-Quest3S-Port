package ui

import (
	"fmt"

	"fyne.io/fyne/v2"
	"fyne.io/fyne/v2/container"
	"fyne.io/fyne/v2/dialog"
	"fyne.io/fyne/v2/theme"
	"fyne.io/fyne/v2/widget"

	"splatpc-builder/roms"
	"splatpc-builder/settings"
)

type StepSettingsView struct {
	wizard        *Wizard
	syncingOnline bool

	container *fyne.Container

	pseudoEntry      *widget.Entry
	langSelect       *widget.Select
	onlineCheck      *widget.Check
	onlineErrorLabel *widget.Label
	resSelect        *widget.Select
	fpsSelect        *widget.Select
	plaza60Check     *widget.Check
	shaderSelect     *widget.Select
	fullscreenCheck  *widget.Check
	gsyncCheck       *widget.Check
	gyroCheck        *widget.Check
	mouseDirectCheck *widget.Check
	fovSlider        *widget.Slider
	fovLabel         *widget.Label
	volumeSlider     *widget.Slider
	volumeLabel      *widget.Label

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
		v.wizard.tr("⚠️ Online requires the latest game version (v288). Add the v288 update in Step 1 (ROMs) to enable online play."),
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
					fmt.Errorf(v.wizard.tr("Online multiplayer requires the latest game version (v288).\n\nGo back to Step 1 (ROMs) and add the official v288 update (or select a merged v288 dump).")),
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

	onlineHelp := widget.NewLabelWithStyle(v.wizard.tr("Requires Splatoon v288. Automatic authentication linked to your PC (online_identity.ini). In-game friends overlay: Press F4."), fyne.TextAlignLeading, fyne.TextStyle{Italic: true})
	onlineHelp.Wrapping = fyne.TextWrapWord

	onlineCard := widget.NewCard(v.wizard.tr("🌐 Online Multiplayer"), "",
		container.NewVBox(
			v.onlineCheck,
			v.onlineErrorLabel,
			widget.NewLabelWithStyle(v.wizard.tr("Server: ")+settings.ProjectServer.Name, fyne.TextAlignLeading, fyne.TextStyle{Bold: true}),
			onlineHelp,
		),
	)

	// 3. Display & Graphics
	v.resSelect = widget.NewSelect([]string{"720p", "1080p", "1440p", "native"}, func(s string) {
		cfg.Resolution = s
	})
	v.resSelect.SetSelected(cfg.Resolution)

	v.fpsSelect = widget.NewSelect([]string{"30 FPS", "60 FPS", "120 FPS", "180 FPS"}, func(s string) {
		switch s {
		case "30 FPS":
			cfg.FrameRate = 30
		case "60 FPS":
			cfg.FrameRate = 60
		case "120 FPS":
			cfg.FrameRate = 120
		case "180 FPS":
			cfg.FrameRate = 180
		}
	})
	v.fpsSelect.SetSelected(fmt.Sprintf(v.wizard.tr("%d FPS"), cfg.FrameRate))

	v.plaza60Check = widget.NewCheck(v.wizard.tr("Plaza 60 FPS (unlocks native 30 FPS plaza cap)"), func(b bool) {
		cfg.Plaza60FPS = b
	})
	v.plaza60Check.SetChecked(cfg.Plaza60FPS)

	v.fullscreenCheck = widget.NewCheck(v.wizard.tr("Fullscreen"), func(b bool) {
		cfg.Fullscreen = b
	})
	v.fullscreenCheck.SetChecked(cfg.Fullscreen)

	v.gsyncCheck = widget.NewCheck(v.wizard.tr("G-Sync / FreeSync (immediate flip presentation)"), func(b bool) {
		cfg.GSync = b
	})
	v.gsyncCheck.SetChecked(cfg.GSync)

	v.shaderSelect = widget.NewSelect([]string{
		v.wizard.tr("Off (Original clean game at 60 FPS)"),
		v.wizard.tr("Low (Lightweight enhanced shaders)"),
		v.wizard.tr("Balanced (Enhanced shaders)"),
		v.wizard.tr("High (Full volumetric clouds, sky and light shafts)"),
	}, func(s string) {
		switch s {
		case v.wizard.tr("Off (Original clean game at 60 FPS)"):
			cfg.ShaderQuality = 0
		case v.wizard.tr("Low (Lightweight enhanced shaders)"):
			cfg.ShaderQuality = 1
		case v.wizard.tr("Balanced (Enhanced shaders)"):
			cfg.ShaderQuality = 2
		case v.wizard.tr("High (Full volumetric clouds, sky and light shafts)"):
			cfg.ShaderQuality = 3
		}
	})
	v.shaderSelect.SetSelectedIndex(cfg.ShaderQuality)

	graphicsCard := widget.NewCard(v.wizard.tr("Graphics & Display Settings (README)"), "",
		container.NewVBox(
			container.NewGridWithColumns(2,
				container.NewVBox(widget.NewLabelWithStyle(v.wizard.tr("Render Resolution:"), fyne.TextAlignLeading, fyne.TextStyle{Bold: true}), v.resSelect),
				container.NewVBox(widget.NewLabelWithStyle(v.wizard.tr("Frame Rate Cap:"), fyne.TextAlignLeading, fyne.TextStyle{Bold: true}), v.fpsSelect),
			),
			widget.NewSeparator(),
			widget.NewLabelWithStyle(v.wizard.tr("Shader Graphics Preset:"), fyne.TextAlignLeading, fyne.TextStyle{Bold: true}),
			v.shaderSelect,
			widget.NewSeparator(),
			container.NewGridWithColumns(3,
				v.plaza60Check,
				v.fullscreenCheck,
				v.gsyncCheck,
			),
		),
	)

	// 3. Gameplay, Controls & Audio
	v.gyroCheck = widget.NewCheck(v.wizard.tr("Gyroscope Motion Aiming (Controller)"), func(b bool) {
		cfg.Gyro = b
	})
	v.gyroCheck.SetChecked(cfg.Gyro)

	v.mouseDirectCheck = widget.NewCheck(v.wizard.tr("Direct Mouse Aiming (1:1 motion aiming, no stick emulation)"), func(b bool) {
		cfg.MouseDirect = b
	})
	v.mouseDirectCheck.SetChecked(cfg.MouseDirect)

	v.fovLabel = widget.NewLabel(fmt.Sprintf(v.wizard.tr("%d° (Default: 55°)"), cfg.CameraFOV))
	v.fovSlider = widget.NewSlider(40, 90)
	v.fovSlider.Value = float64(cfg.CameraFOV)
	v.fovSlider.OnChanged = func(val float64) {
		cfg.CameraFOV = int(val)
		v.fovLabel.SetText(fmt.Sprintf("%d°", cfg.CameraFOV))
	}

	v.volumeLabel = widget.NewLabel(fmt.Sprintf("%d%%", cfg.Volume))
	v.volumeSlider = widget.NewSlider(0, 100)
	v.volumeSlider.Value = float64(cfg.Volume)
	v.volumeSlider.OnChanged = func(val float64) {
		cfg.Volume = int(val)
		v.volumeLabel.SetText(fmt.Sprintf("%d%%", cfg.Volume))
	}

	controlsCard := widget.NewCard(v.wizard.tr("Controls, Camera & Audio"), "",
		container.NewVBox(
			container.NewGridWithColumns(2,
				v.gyroCheck,
				v.mouseDirectCheck,
			),
			widget.NewSeparator(),
			container.NewGridWithColumns(2,
				container.NewVBox(
					container.NewHBox(widget.NewLabelWithStyle(v.wizard.tr("Camera Field of View (FOV):"), fyne.TextAlignLeading, fyne.TextStyle{Bold: true}), v.fovLabel),
					v.fovSlider,
				),
				container.NewVBox(
					container.NewHBox(widget.NewLabelWithStyle(v.wizard.tr("Master Volume:"), fyne.TextAlignLeading, fyne.TextStyle{Bold: true}), v.volumeLabel),
					v.volumeSlider,
				),
			),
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
				widget.NewSeparator(),
				widget.NewAccordion(widget.NewAccordionItem(v.wizard.tr("advanced"),
					container.NewVBox(graphicsCard, controlsCard))),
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

	v.resSelect.SetSelected(cfg.Resolution)
	v.fpsSelect.SetSelected(fmt.Sprintf(v.wizard.tr("%d FPS"), cfg.FrameRate))
	v.plaza60Check.SetChecked(cfg.Plaza60FPS)
	v.fullscreenCheck.SetChecked(cfg.Fullscreen)
	v.gsyncCheck.SetChecked(cfg.GSync)
	v.shaderSelect.SetSelectedIndex(cfg.ShaderQuality)

	v.gyroCheck.SetChecked(cfg.Gyro)
	v.mouseDirectCheck.SetChecked(cfg.MouseDirect)
	v.fovSlider.SetValue(float64(cfg.CameraFOV))
	v.fovLabel.SetText(fmt.Sprintf("%d°", cfg.CameraFOV))
	v.volumeSlider.SetValue(float64(cfg.Volume))
	v.volumeLabel.SetText(fmt.Sprintf("%d%%", cfg.Volume))
}

func (v *StepSettingsView) Container() fyne.CanvasObject {
	return v.container
}
