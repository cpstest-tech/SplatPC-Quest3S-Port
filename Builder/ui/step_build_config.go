package ui

import (
	"context"
	"fmt"
	"runtime"
	"time"

	"fyne.io/fyne/v2"
	"fyne.io/fyne/v2/container"
	"fyne.io/fyne/v2/theme"
	"fyne.io/fyne/v2/widget"

	"splatquest-builder/engine"
)

type StepBuildConfigView struct {
	wizard   *Wizard
	view     fyne.CanvasObject
	status   *widget.Label
	check    *widget.Button
	install  *widget.Button
	checking bool
}

func NewStepBuildConfigView(w *Wizard) *StepBuildConfigView {
	v := &StepBuildConfigView{wizard: w}
	v.status = wrappedLabel(w.tr("headset_help"))
	v.check = widget.NewButtonWithIcon(w.tr("headset_check"), theme.ViewRefreshIcon(), v.checkConnection)
	v.install = widget.NewButton(w.tr("install"), w.StartBuild)
	v.install.Importance = widget.HighImportance
	v.install.Disable()

	jobs := widget.NewSlider(1, float64(runtime.NumCPU()))
	jobs.SetValue(float64(w.config.ParallelJobs))
	jobsValue := widget.NewLabel(fmt.Sprintf(v.wizard.tr("Parallel build jobs · %d"), w.config.ParallelJobs))
	jobs.OnChanged = func(value float64) {
		w.config.ParallelJobs = int(value)
		jobsValue.SetText(fmt.Sprintf(v.wizard.tr("Parallel build jobs · %d"), w.config.ParallelJobs))
	}
	migration := widget.NewCheck(w.tr("migration"), func(value bool) { w.config.AllowDevMigration = value })
	migration.SetChecked(w.config.AllowDevMigration)
	clean := widget.NewCheck(v.wizard.tr("Clean rebuild"), func(value bool) { w.config.CleanBuild = value })
	clean.SetChecked(w.config.CleanBuild)
	options := widget.NewAccordion(widget.NewAccordionItem(w.tr("advanced"), container.NewVBox(jobsValue, jobs, clean, migration)))

	title := widget.NewLabelWithStyle(w.tr("headset"), fyne.TextAlignLeading, fyne.TextStyle{Bold: true})
	header := container.NewVBox(title, wrappedLabel(w.tr("headset_help")), widget.NewSeparator())
	footer := container.NewBorder(nil, nil,
		widget.NewButtonWithIcon(w.tr("back"), theme.NavigateBackIcon(), func() { w.GoToStep(StepSettings) }), v.install)
	v.view = container.NewBorder(header, footer, nil, nil, container.NewVScroll(container.NewPadded(container.NewVBox(
		widget.NewCard(w.tr("headset"), "", container.NewVBox(v.status, v.check)), options,
	))))
	return v
}

func (v *StepBuildConfigView) checkConnection() {
	if v.checking {
		return
	}
	v.checking = true
	v.status.SetText(v.wizard.tr("headset_checking"))
	v.check.Disable()
	v.install.Disable()
	v.wizard.config.QuestSerial = ""
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), 2*time.Minute)
		defer cancel()
		device, err := engine.CheckQuestConnection(ctx, func(string, ...interface{}) {})
		var installed bool
		var installErr error
		if err == nil {
			installed, installErr = device.HasInstalledGame(ctx)
		}
		fyne.Do(func() {
			v.checking = false
			v.check.Enable()
			if err != nil {
				v.status.SetText(err.Error())
				return
			}
			v.wizard.config.QuestSerial = device.Serial
			name := fmt.Sprintf("%s (%s)", device.Model, device.Serial)
			v.install.SetText(v.wizard.tr("install"))
			switch {
			case installed:
				v.status.SetText(fmt.Sprintf(v.wizard.tr("headset_game_installed"), name))
				v.install.SetText(v.wizard.tr("update_quest"))
			case installErr != nil:
				v.status.SetText(fmt.Sprintf(v.wizard.tr("headset_installation_unknown"), name))
			default:
				v.status.SetText(fmt.Sprintf(v.wizard.tr("headset_ready"), name))
			}
			v.install.Enable()
		})
	}()
}

func (v *StepBuildConfigView) Container() fyne.CanvasObject {
	return v.view
}
