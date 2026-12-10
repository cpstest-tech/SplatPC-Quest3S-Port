package ui

import (
	"context"
	"fmt"
	"os"
	"path/filepath"
	"time"

	"fyne.io/fyne/v2"
	"fyne.io/fyne/v2/container"
	"fyne.io/fyne/v2/dialog"
	"fyne.io/fyne/v2/widget"

	"splatquest-builder/engine"
	"splatquest-builder/prereq"
	"splatquest-builder/roms"
	"splatquest-builder/settings"
)

type StepID int

const (
	StepWelcome     StepID = -2
	StepPrereq      StepID = -1
	StepSource      StepID = 0
	StepRoms        StepID = 1
	StepSettings    StepID = 2
	StepBuildConfig StepID = 3
	StepBuilding    StepID = 5
	StepDone        StepID = 6
)

type Wizard struct {
	app      fyne.App
	window   fyne.Window
	repoRoot string

	config   settings.Configuration
	overlays []roms.RomLayer
	language string
	messages map[string]string
	report   *prereq.CheckReport

	currentStep StepID
	building    bool
	pickingPath bool
	cancelFunc  context.CancelFunc

	mainContainer *fyne.Container
	stepperBar    *fyne.Container
	stepContent   *fyne.Container
	languageMenu  *widget.Select
	installed     *installedQuest
	updateLink    *widget.Hyperlink

	prereqView      *StepPrereqView
	romsView        *StepRomsView
	settingsView    *StepSettingsView
	buildConfigView *StepBuildConfigView
	buildingView    *StepBuildingView
	doneView        *StepDoneView
}

func NewWizard(a fyne.App, w fyne.Window, repoRoot string, isStandalone bool) *Wizard {
	cfg := settings.DefaultConfiguration(repoRoot)
	cfg.OutputDir = settings.OutputDirFor(repoRoot, isStandalone)
	cfg.InstallQuest = true
	language := preferredLanguage(a)
	if language == "it" {
		cfg.LanguageID = 4
	}

	wiz := &Wizard{
		app:      a,
		window:   w,
		repoRoot: repoRoot,
		config:   cfg,
		overlays: make([]roms.RomLayer, 0),
		language: language,
		messages: readLanguage(language),
	}

	build, prepared := findPreparedBuild(a.Preferences(), wiz.config.OutputDir)
	if prepared {
		wiz.config.OutputDir = build.dir
	}

	// Auto-import existing settings.ini if present in output folder or repo
	initialIniCandidates := []string{
		filepath.Join(wiz.config.OutputDir, "settings.ini"),
		filepath.Join(repoRoot, "Game", "settings.ini"),
		filepath.Join(repoRoot, "settings.ini"),
	}
	for _, iniPath := range initialIniCandidates {
		if _, err := os.Stat(iniPath); err == nil {
			_ = settings.LoadSettingsIni(iniPath, &wiz.config)
			break
		}
	}

	wiz.initViews()
	wiz.settingsView.SyncUIFromConfig()
	wiz.initUI()

	// The system check starts several programs and takes a moment: show a
	// loading screen meanwhile instead of a window that is not there yet.
	wiz.GoToStep(StepWelcome)
	go func() {
		report := prereq.CheckReport{AllRequiredMet: true}
		if !engine.HasBundledRecompiler(repoRoot) {
			report = prereq.RunChecks()
		}
		ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
		defer cancel()
		device, err := engine.CheckQuestConnection(ctx, func(string, ...interface{}) {})
		installed := false
		if err == nil {
			installed, _ = device.HasInstalledGame(ctx)
		}
		fyne.Do(func() { wiz.start(report, device, build, installed) })
		if link := engine.CheckBuilderUpdate(context.Background()); link != nil {
			fyne.Do(func() {
				wiz.updateLink.SetURL(link)
				wiz.updateLink.Show()
			})
		}
	}()
	return wiz
}

// start opens the first step once the system check is done: the prerequisites
// if something is missing, otherwise the ROMs, or the installed game.
func (w *Wizard) start(report prereq.CheckReport, device engine.QuestDevice, build preparedBuild, installed bool) {
	w.report = &report
	w.prereqView.ShowReport(report)
	if installed {
		w.installed = &installedQuest{device: device, build: build}
		if w.currentStep == StepWelcome {
			w.GoToStep(StepWelcome)
		}
	}
}

// installedQuest is the headset found with the game already on it.
type installedQuest struct {
	device engine.QuestDevice
	build  preparedBuild
}

func (w *Wizard) initViews() {
	w.prereqView = NewStepPrereqView(w)
	w.romsView = NewStepRomsView(w)
	w.settingsView = NewStepSettingsView(w)
	w.buildConfigView = NewStepBuildConfigView(w)
	w.buildingView = NewStepBuildingView(w)
	w.doneView = NewStepDoneView(w)
}

func (w *Wizard) initUI() {
	w.stepContent = container.NewStack()
	w.stepperBar = container.NewHBox()
	w.languageMenu = w.languagePicker()
	w.updateLink = widget.NewHyperlink(w.tr("builder_update"), nil)
	w.updateLink.Hide()

	header := container.NewVBox(
		container.NewBorder(nil, nil, nil,
			container.NewHBox(w.updateLink, w.languageMenu, w.troubleshootingButton(), w.discordButton()), w.stepperBar),
		widget.NewSeparator(),
	)

	w.mainContainer = container.NewBorder(
		header,
		nil,
		nil,
		nil,
		w.stepContent,
	)
}

func (w *Wizard) updateStepper() {
	w.stepperBar.Objects = nil

	steps := []struct {
		id    StepID
		label string
	}{
		{StepRoms, w.tr("files")},
		{StepSettings, w.tr("settings")},
		{StepBuildConfig, w.tr("headset")},
		{StepBuilding, w.tr("installing")},
	}

	for _, s := range steps {
		stepID := s.id
		text := s.label
		isCurrent := stepID == w.currentStep

		// Display-only indicator badge: clicking the top bar is disabled
		btn := widget.NewButton(text, nil)
		btn.Disable()

		if isCurrent {
			btn.Importance = widget.HighImportance
		}

		w.stepperBar.Add(btn)
	}
	w.stepperBar.Refresh()
}

func (w *Wizard) GoToStep(step StepID) {
	w.currentStep = step
	w.updateStepper()
	if step == StepWelcome {
		w.languageMenu.Hide()
	} else {
		w.languageMenu.Show()
	}
	if step == StepBuilding {
		w.languageMenu.Disable()
	} else {
		w.languageMenu.Enable()
	}
	w.window.SetOnDropped(nil)

	w.stepContent.Objects = nil
	switch step {
	case StepWelcome:
		w.stepContent.Add(w.welcome())
	case StepPrereq:
		w.stepContent.Add(w.prereqView.Container())
	case StepSource:
		w.stepContent.Add(w.installSource())
	case StepRoms:
		w.stepContent.Add(w.romsView.Container())
		w.window.SetOnDropped(func(_ fyne.Position, files []fyne.URI) {
			w.romsView.dropFolders(files)
		})
	case StepSettings:
		w.settingsView.SyncUIFromConfig()
		w.stepContent.Add(w.settingsView.Container())
	case StepBuildConfig:
		w.stepContent.Add(w.buildConfigView.Container())
		w.buildConfigView.checkConnection()
	case StepBuilding:
		w.stepContent.Add(w.buildingView.Container())
	case StepDone:
		w.stepContent.Add(w.doneView.Container())
	}
	w.stepContent.Refresh()
}

func (w *Wizard) hasV288() bool {
	return w.config.QuestBundlePath != "" || roms.HasV288(w.config.BaseDumpPath, w.overlays, w.config.OutputDir)
}

func (w *Wizard) StartBuild() {
	if w.building {
		return
	}
	if w.config.BaseDumpPath == "" && w.config.QuestBundlePath == "" {
		dialog.ShowError(fmt.Errorf(w.tr("please specify the base ROM in Step 1")), w.window)
		w.GoToStep(StepRoms)
		return
	}
	if w.config.EnableOnline && !w.hasV288() {
		dialog.ShowError(fmt.Errorf(w.tr("online multiplayer requires the latest game version (v288). Please add the v288 update in Step 1 or disable Online in Step 2")), w.window)
		w.GoToStep(StepSettings)
		return
	}

	w.building = true
	w.GoToStep(StepBuilding)
	w.buildingView.Reset()

	ctx, cancel := context.WithCancel(context.Background())
	w.cancelFunc = cancel

	go func() {
		engine.RunBuild(ctx, w.repoRoot, w.config, w.overlays, engine.BuildCallbacks{
			OnProgress: func(info engine.StepInfo) {
				w.buildingView.UpdateProgress(info)
			},
			OnLog: func(line string) {
				w.buildingView.AppendLog(line)
			},
			OnQuestAppOpen: w.askQuestAppOpen,
			OnDone: func(success bool, err error, elapsed time.Duration) {
				fyne.Do(func() {
					w.building = false
					w.cancelFunc = nil
					w.buildingView.StopTimer()
					if success {
						rememberBuild(w.app.Preferences(), w.config.OutputDir, time.Now(), elapsed)
						w.doneView.SetSuccess(elapsed)
						w.GoToStep(StepDone)
					} else if ctx.Err() == context.Canceled {
						dialog.ShowInformation(w.tr("Cancelled"), w.tr("Build was cancelled by the user."), w.window)
						w.GoToStep(StepBuildConfig)
					} else {
						w.buildingView.SetFailed(err)
						w.showBuildFailed(err)
					}
				})
			},
		})
	}()
}

// askQuestAppOpen asks the player to put on the headset with SplatQuest open before the game files are copied,
// since a headset nobody wears goes to sleep and drops the USB copy. It returns once they choose Continue,
// or with an error if they cancel or the build stops.
func (w *Wizard) askQuestAppOpen(ctx context.Context, model string) error {
	answer := make(chan bool, 1)
	fyne.Do(func() {
		message := wrappedLabel(fmt.Sprintf(w.tr("quest_open_help"), model))
		d := dialog.NewCustomConfirm(w.tr("quest_open_title"), w.tr("continue"), w.tr("Cancel"), message,
			func(ok bool) { answer <- ok }, w.window)
		d.Resize(fyne.NewSize(520, 0))
		d.Show()
	})
	select {
	case ok := <-answer:
		if !ok {
			if w.cancelFunc != nil {
				w.cancelFunc()
			}
			return context.Canceled
		}
		return nil
	case <-ctx.Done():
		return ctx.Err()
	}
}

func (w *Wizard) showBuildFailed(err error) {
	message := wrappedLabel(fmt.Sprintf(w.tr("Build failed: %v\n\nYou can inspect the build log and click Retry Build or Back to Config."), err))
	d := dialog.NewCustomConfirm(w.tr("Build failed"), w.tr("report"), "Close", message, func(copyReport bool) {
		if copyReport {
			if log, readErr := os.ReadFile(filepath.Join(w.repoRoot, "build", "build.log")); readErr == nil {
				w.window.Clipboard().SetContent(err.Error() + "\n\n" + string(log))
			}
		}
	}, w.window)
	d.Resize(fyne.NewSize(520, 0))
	d.Show()
}

func (w *Wizard) CancelBuild() bool {
	if !w.building || w.cancelFunc == nil {
		return false
	}
	w.cancelFunc()
	return true
}

func (w *Wizard) Container() fyne.CanvasObject {
	return w.mainContainer
}
