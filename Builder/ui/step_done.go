package ui

import (
	"context"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"time"

	"fyne.io/fyne/v2"
	"fyne.io/fyne/v2/container"
	"fyne.io/fyne/v2/dialog"
	"fyne.io/fyne/v2/layout"
	"fyne.io/fyne/v2/theme"
	"fyne.io/fyne/v2/widget"

	"splatquest-builder/engine"
	"splatquest-builder/settings"
)

type StepDoneView struct {
	wizard *Wizard

	container    *fyne.Container
	title        *widget.Label
	description  *widget.Label
	summary      *fyne.Container
	cleanupCard  *widget.Card
	cleanupLabel *widget.Label
	cleanDepsBtn *widget.Button
	cleanAllBtn  *widget.Button
	backupBtn    *widget.Button
	restoreBtn   *widget.Button
	exportBtn    *widget.Button
}

func NewStepDoneView(w *Wizard) *StepDoneView {
	v := &StepDoneView{
		wizard: w,
	}
	v.initUI()
	return v
}

// wrappedLabel is a label that wraps instead of widening the window, for
// long paths and sentences.
func wrappedLabel(text string) *widget.Label {
	label := widget.NewLabel(text)
	label.Wrapping = fyne.TextWrapWord
	return label
}

func (v *StepDoneView) initUI() {
	v.title = widget.NewLabelWithStyle("", fyne.TextAlignCenter, fyne.TextStyle{Bold: true})
	v.description = widget.NewLabelWithStyle("", fyne.TextAlignCenter, fyne.TextStyle{})
	header := container.NewVBox(
		container.NewCenter(container.NewHBox(widget.NewIcon(theme.ConfirmIcon()), v.title)),
		v.description,
		widget.NewSeparator(),
	)

	openFolderBtn := widget.NewButtonWithIcon(v.wizard.tr("Open Quest Files Folder"), theme.FolderOpenIcon(), func() {
		if err := engine.OpenFolder(v.wizard.config.OutputDir); err != nil {
			dialog.ShowError(err, v.wizard.window)
		}
	})
	settingsBtn := widget.NewButtonWithIcon(v.wizard.tr("update_quest"), theme.ViewRefreshIcon(), func() {
		v.wizard.GoToStep(StepSource)
	})
	settingsBtn.Importance = widget.HighImportance
	v.backupBtn = widget.NewButton(v.wizard.tr("backup"), func() {
		v.runSaveTask("")
	})
	v.restoreBtn = widget.NewButton(v.wizard.tr("restore"), func() {
		v.wizard.pickPath(v.wizard.tr("restore"), true, func(path string) {
			dialog.ShowConfirm(v.wizard.tr("restore"), v.wizard.tr("restore_confirm"), func(confirm bool) {
				if confirm {
					v.runSaveTask(path)
				}
			}, v.wizard.window)
		})
	})

	v.exportBtn = widget.NewButton(v.wizard.tr("export_quest_zip"), func() {
		dialog.ShowConfirm(v.wizard.tr("export_quest_zip"), v.wizard.tr("export_quest_private"), func(ok bool) {
			if ok {
				v.wizard.pickPath(v.wizard.tr("export_quest_zip"), true, v.exportBundle)
			}
		}, v.wizard.window)
	})

	v.summary = container.New(layout.NewFormLayout())

	v.cleanupLabel = wrappedLabel("")
	v.cleanDepsBtn = widget.NewButtonWithIcon(v.wizard.tr("Delete Dependencies"), theme.DeleteIcon(), func() {
		v.runCleanup(false)
	})
	v.cleanAllBtn = widget.NewButtonWithIcon(v.wizard.tr("Delete Dependencies & Build Files"), theme.DeleteIcon(), func() {
		v.runCleanup(true)
	})
	v.cleanAllBtn.Importance = widget.DangerImportance
	v.cleanupCard = widget.NewCard(v.wizard.tr("Free Disk Space (Build Cleanup)"),
		v.wizard.tr("Delete downloaded tools and dependencies now that the Quest files are ready. Your game files and saves are untouched."),
		container.NewVBox(
			v.cleanupLabel,
			container.NewHBox(v.cleanDepsBtn, v.cleanAllBtn),
		),
	)
	v.cleanupCard.Hide()

	bottomBar := container.NewVBox(
		widget.NewSeparator(),
		container.NewPadded(container.NewGridWithColumns(2, openFolderBtn, settingsBtn)),
	)

	content := container.NewVBox(
		widget.NewCard(v.wizard.tr("Summary"), "", v.summary),
		container.NewHBox(v.backupBtn, v.restoreBtn, v.exportBtn),
		v.cleanupCard,
	)
	v.container = container.NewBorder(header, bottomBar, nil, nil, container.NewVScroll(container.NewPadded(content)))
}

func (v *StepDoneView) exportBundle(destination string) {
	source := v.wizard.config.OutputDir
	v.exportBtn.SetText(v.wizard.tr("exporting_quest_zip"))
	v.exportBtn.Disable()
	go func() {
		filename, err := engine.ExportQuestBundle(context.Background(), source, destination)
		fyne.Do(func() {
			v.exportBtn.SetText(v.wizard.tr("export_quest_zip"))
			v.exportBtn.Enable()
			if err != nil {
				dialog.ShowError(err, v.wizard.window)
				return
			}
			dialog.ShowInformation(v.wizard.tr("export_quest_zip"), fmt.Sprintf(v.wizard.tr("export_quest_done"), filename), v.wizard.window)
		})
	}()
}

func (v *StepDoneView) runSaveTask(backup string) {
	v.backupBtn.Disable()
	v.restoreBtn.Disable()
	folder := v.wizard.config.OutputDir
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), 10*time.Minute)
		defer cancel()
		var message string
		var err error
		if backup == "" {
			message, err = engine.BackupQuestSaves(ctx, folder)
		} else {
			err = engine.RestoreQuestSaves(ctx, folder, backup)
			message = v.wizard.tr("restore_done")
		}
		fyne.Do(func() {
			v.backupBtn.Enable()
			v.restoreBtn.Enable()
			if err != nil {
				dialog.ShowError(err, v.wizard.window)
			} else {
				dialog.ShowInformation(v.wizard.tr("backup"), message, v.wizard.window)
			}
		})
	}()
}

func languageName(id int) string {
	for _, l := range settings.SupportedLanguages {
		if l.ID == id {
			return l.Name
		}
	}
	return fmt.Sprintf("ID %d", id)
}

// SetSuccess shows the installation the Builder just verified.
func (v *StepDoneView) SetSuccess(elapsed time.Duration) {
	cfg := v.wizard.config
	onlineStatus := v.wizard.tr("Disabled (offline)")
	if cfg.EnableOnline && strings.TrimSpace(cfg.OnlineServer) != "" {
		onlineStatus = v.wizard.tr("Enabled (") + strings.TrimSpace(cfg.OnlineServer) + ")"
	}
	v.show(v.wizard.tr("installed"), v.wizard.tr("installed_help")+"\n\n"+v.wizard.tr("installed_shaders"), [][2]string{
		{v.wizard.tr("Quest files"), cfg.OutputDir},
		{v.wizard.tr("Player name"), cfg.PlayerName},
		{v.wizard.tr("Online"), onlineStatus},
		{v.wizard.tr("Language"), languageName(cfg.LanguageID)},
		{v.wizard.tr("Region"), cfg.ConsoleRegion},
		{v.wizard.tr("Build time"), elapsed.Round(time.Second).String()},
	})
}

func (v *StepDoneView) SetInstalled(device engine.QuestDevice, build preparedBuild) {
	name := fmt.Sprintf("%s (%s)", device.Model, device.Serial)
	rows := [][2]string{{v.wizard.tr("headset"), name}}
	if build.dir != "" {
		rows = append(rows, [2]string{v.wizard.tr("local_build"), build.describe()})
	}
	v.show(v.wizard.tr("installed"), v.wizard.tr("installed_help"), rows)
}

func (v *StepDoneView) show(title, description string, rows [][2]string) {
	v.title.SetText(title)
	v.description.SetText(description)

	v.summary.RemoveAll()
	for _, row := range rows {
		v.summary.Add(widget.NewLabelWithStyle(row[0], fyne.TextAlignLeading, fyne.TextStyle{Bold: true}))
		v.summary.Add(wrappedLabel(row[1]))
	}

	if _, err := os.Stat(filepath.Join(v.wizard.config.OutputDir, "game.json")); err == nil {
		v.exportBtn.Show()
	} else {
		v.exportBtn.Hide()
	}
	v.refreshCleanupCard()
	v.container.Refresh()
}

func (v *StepDoneView) refreshCleanupCard() {
	stats := engine.MeasureCleanup(v.wizard.repoRoot, v.wizard.config.OutputDir)
	depsBytes := stats.TotalDepsBytes()
	allBytes := stats.TotalAllBytes()
	if allBytes == 0 {
		v.cleanupCard.Hide()
		return
	}
	v.cleanupLabel.SetText(fmt.Sprintf(
		v.wizard.tr("Downloaded userspace tools & dependencies: %s\nIntermediate build cache & objects: %s"),
		engine.FormatBytes(depsBytes),
		engine.FormatBytes(stats.BuildArtifactsBytes),
	))
	if depsBytes > 0 {
		v.cleanDepsBtn.SetText(fmt.Sprintf(v.wizard.tr("Delete Dependencies (%s)"), engine.FormatBytes(depsBytes)))
		v.cleanDepsBtn.Enable()
		v.cleanDepsBtn.Show()
	} else {
		v.cleanDepsBtn.Hide()
	}
	v.cleanAllBtn.SetText(fmt.Sprintf(v.wizard.tr("Delete Dependencies & Build Files (%s)"), engine.FormatBytes(allBytes)))
	v.cleanAllBtn.Enable()
	v.cleanupCard.Show()
}

func (v *StepDoneView) runCleanup(includeBuildArtifacts bool) {
	stats := engine.MeasureCleanup(v.wizard.repoRoot, v.wizard.config.OutputDir)
	targetBytes := stats.TotalDepsBytes()
	scopeDesc := v.wizard.tr("downloaded userspace tools, dependency archives, and compiled dependency libraries")
	if includeBuildArtifacts {
		targetBytes = stats.TotalAllBytes()
		scopeDesc = v.wizard.tr("downloaded userspace tools, dependencies, AND intermediate C++/recompiler build directories")
	}
	msg := fmt.Sprintf(v.wizard.tr("Delete %s?\n\nThis will free %s.\nYour game files in %s and your saves are NOT deleted."),
		scopeDesc, engine.FormatBytes(targetBytes), v.wizard.config.OutputDir)
	dialog.ShowConfirm(v.wizard.tr("Confirm Cleanup"), msg, func(confirm bool) {
		if !confirm {
			return
		}
		v.cleanDepsBtn.Disable()
		v.cleanAllBtn.Disable()
		go func() {
			freed, err := engine.CleanupAfterBuild(v.wizard.repoRoot, v.wizard.config.OutputDir, includeBuildArtifacts, nil)
			fyne.Do(func() {
				if err != nil {
					dialog.ShowError(err, v.wizard.window)
				} else {
					dialog.ShowInformation(v.wizard.tr("Cleanup Complete"), fmt.Sprintf(v.wizard.tr("Freed %s of disk space."), engine.FormatBytes(freed)), v.wizard.window)
				}
				v.refreshCleanupCard()
				v.container.Refresh()
			})
		}()
	}, v.wizard.window)
}

func (v *StepDoneView) Container() fyne.CanvasObject {
	return v.container
}
