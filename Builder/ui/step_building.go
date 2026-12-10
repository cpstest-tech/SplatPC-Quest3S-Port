package ui

import (
	"fmt"
	"strings"
	"sync"
	"time"

	"fyne.io/fyne/v2"
	"fyne.io/fyne/v2/container"
	"fyne.io/fyne/v2/dialog"
	"fyne.io/fyne/v2/theme"
	"fyne.io/fyne/v2/widget"

	"splatquest-builder/engine"
)

type StepBuildingView struct {
	wizard *Wizard

	container   *fyne.Container
	stepTitle   *widget.Label
	stepDesc    *widget.Label
	progressBar *widget.ProgressBar
	busyBar     *widget.ProgressBarInfinite
	workLabel   *widget.Label
	questHint   *widget.Label

	logBox         *widget.Entry
	cancelBtn      *widget.Button
	backBtn        *widget.Button
	retryBtn       *widget.Button
	copyLogBtn     *widget.Button
	timerLabel     *widget.Label
	remainingLabel *widget.Label
	phaseWork      *engine.WorkProgress
	lastProgress   time.Time

	// The build goroutine appends to logLines the window picks up the newest
	// lines a few times a second.
	mu         sync.Mutex
	logLines   []string
	logChanged bool

	startTime time.Time
	stop      chan struct{}
}

// maxLogLines is how much of the log Copy Logs keeps build.log has all of it.
const maxLogLines = 5000

// shownLogLines is how much of the log the text box shows, wrapping the text
// gets slow quickly (about 0.06 s for 500 lines, 0.9 s for 2000).
const shownLogLines = 300
const logRefresh = 250 * time.Millisecond

func NewStepBuildingView(w *Wizard) *StepBuildingView {
	v := &StepBuildingView{wizard: w}
	v.initUI()
	return v
}

func (v *StepBuildingView) initUI() {
	v.stepTitle = widget.NewLabelWithStyle(v.wizard.tr("installing"), fyne.TextAlignLeading, fyne.TextStyle{Bold: true})
	v.stepDesc = widget.NewLabel(v.wizard.tr("Initializing compilation processes..."))

	v.progressBar = widget.NewProgressBar()
	v.progressBar.SetValue(0.0)

	v.busyBar = widget.NewProgressBarInfinite()
	v.busyBar.Hide()
	v.workLabel = widget.NewLabel("")
	v.questHint = wrappedLabel("")
	v.questHint.Hide()

	v.timerLabel = widget.NewLabel("")
	v.remainingLabel = widget.NewLabel("")

	v.logBox = widget.NewMultiLineEntry()
	v.logBox.TextStyle = fyne.TextStyle{Monospace: true}
	v.logBox.Wrapping = fyne.TextWrapWord

	v.copyLogBtn = widget.NewButtonWithIcon(v.wizard.tr("Copy Logs"), theme.ContentCopyIcon(), func() {
		v.mu.Lock()
		text := strings.Join(v.logLines, "\n")
		v.mu.Unlock()
		v.wizard.window.Clipboard().SetContent(text)
		dialog.ShowInformation(v.wizard.tr("Logs Copied"), v.wizard.tr("The complete log output was copied to the clipboard."), v.wizard.window)
	})

	v.cancelBtn = widget.NewButtonWithIcon(v.wizard.tr("Cancel Build"), theme.CancelIcon(), func() {
		dialog.ShowConfirm(v.wizard.tr("Confirmation"), v.wizard.tr("Are you sure you want to cancel the build in progress?"), func(confirm bool) {
			if confirm && v.wizard.CancelBuild() {
				v.SetCancelling()
			}
		}, v.wizard.window)
	})
	v.cancelBtn.Importance = widget.DangerImportance

	v.backBtn = widget.NewButtonWithIcon(v.wizard.tr("Back to Config"), theme.NavigateBackIcon(), func() {
		v.wizard.GoToStep(StepBuildConfig)
	})
	v.backBtn.Hide()

	v.retryBtn = widget.NewButtonWithIcon(v.wizard.tr("Retry Build"), theme.ViewRefreshIcon(), func() {
		v.wizard.StartBuild()
	})
	v.retryBtn.Importance = widget.HighImportance
	v.retryBtn.Hide()

	topSection := container.NewVBox(
		v.stepTitle,
		v.stepDesc,
		container.NewStack(v.progressBar, v.busyBar),
		v.workLabel,
		container.NewHBox(v.timerLabel, v.remainingLabel),
		v.questHint,
		widget.NewSeparator(),
	)

	bottomBar := container.NewBorder(
		nil, nil,
		container.NewHBox(v.cancelBtn, v.backBtn, v.retryBtn),
		v.copyLogBtn,
	)

	v.container = container.NewBorder(
		topSection,
		bottomBar,
		nil,
		nil,
		v.logBox,
	)
}

// Reset starts a new build: empty log, timer from zero. Runs on the UI thread.
func (v *StepBuildingView) Reset() {
	v.StopTimer()
	v.mu.Lock()
	v.logLines = nil
	v.logChanged = false
	v.startTime = time.Now()
	v.mu.Unlock()
	v.logBox.SetText("")
	v.progressBar.SetValue(0.0)
	v.progressBar.Hide()
	v.busyBar.Show()
	v.workLabel.Hide()
	v.questHint.Hide()
	v.stepTitle.SetText(v.wizard.tr("installing"))
	v.stepDesc.SetText(v.wizard.tr("Starting build pipeline..."))
	v.updateClock(time.Now(), 0)
	v.cancelBtn.SetText(v.wizard.tr("Cancel Build"))
	v.cancelBtn.Enable()
	v.cancelBtn.Show()
	v.backBtn.Hide()
	v.retryBtn.Hide()

	stop := make(chan struct{})
	v.stop = stop
	started := v.startTime
	go func() {
		logTick := time.NewTicker(logRefresh)
		clockTick := time.NewTicker(time.Second)
		defer logTick.Stop()
		defer clockTick.Stop()
		for {
			select {
			case <-logTick.C:
				fyne.Do(v.showNewLines)
			case now := <-clockTick.C:
				fyne.Do(func() {
					if v.stop == stop {
						v.updateClock(now, now.Sub(started))
					}
				})
			case <-stop:
				return
			}
		}
	}()
}

// SetCancelling updates the build page right away when cancellation is requested
// so the user gets immediate feedback while child processes stop. Runs on the UI thread.
func (v *StepBuildingView) SetCancelling() {
	v.cancelBtn.SetText(v.wizard.tr("Cancelling..."))
	v.cancelBtn.Disable()
	v.stepDesc.SetText(v.wizard.tr("Cancelling build and stopping active processes..."))
	v.phaseWork = nil
	v.remainingLabel.Hide()
}

// SetFailed switches the build page into a failed state with Retry Build and
// Back to Config buttons instead of Cancel Build. Runs on the UI thread.
func (v *StepBuildingView) SetFailed(err error) {
	v.StopTimer()
	v.stepTitle.SetText(v.wizard.tr("Build Failed"))
	desc := v.wizard.tr("The build did not complete. Check the log below or retry.")
	if err != nil {
		first := strings.TrimSpace(strings.SplitN(err.Error(), "\n", 2)[0])
		if first != "" {
			desc = first
		}
	}
	v.stepDesc.SetText(desc)
	v.cancelBtn.Hide()
	v.backBtn.Show()
	v.retryBtn.Show()
}

// StopTimer ends the build page updates and shows the last log lines. Runs on
// the UI thread.
func (v *StepBuildingView) StopTimer() {
	if v.stop != nil {
		close(v.stop)
		v.stop = nil
	}
	v.phaseWork = nil
	v.busyBar.Hide()
	v.remainingLabel.Hide()
	v.showNewLines()
}

// AppendLog is called by the build for every line it prints; it only stores
// the line, the window picks new lines up a few times a second.
func (v *StepBuildingView) AppendLog(line string) {
	v.mu.Lock()
	v.logLines = append(v.logLines, line)
	if len(v.logLines) > maxLogLines {
		v.logLines = v.logLines[len(v.logLines)-maxLogLines:]
	}
	v.logChanged = true
	v.mu.Unlock()
}

// showNewLines puts the lines that arrived since the last call on screen.
func (v *StepBuildingView) showNewLines() {
	v.mu.Lock()
	if !v.logChanged {
		v.mu.Unlock()
		return
	}
	newest := v.logLines[max(0, len(v.logLines)-shownLogLines):]
	text := strings.Join(newest, "\n")
	v.logChanged = false
	v.mu.Unlock()
	v.logBox.SetText(text)
	v.logBox.CursorRow = len(newest)
}

func (v *StepBuildingView) UpdateProgress(step engine.StepInfo) {
	fyne.Do(func() {
		v.stepTitle.SetText(fmt.Sprintf("[%d/%d] %s", step.Index, step.Total, step.Title))
		v.stepDesc.SetText(step.Description)
		if v.wizard.config.InstallQuest && step.Index == step.Total && step.Progress < 1 {
			v.questHint.SetText(v.wizard.tr("build_quest_hint"))
			v.questHint.Show()
		} else {
			v.questHint.Hide()
		}
		now := time.Now()
		v.phaseWork = step.Work
		v.lastProgress = now
		switch {
		case step.Work != nil && step.Work.Total > 0:
			work := step.Work
			v.busyBar.Hide()
			v.progressBar.SetValue(float64(work.Done) / float64(work.Total))
			v.progressBar.Show()
			label := fmt.Sprintf(v.wizard.tr("build_file_count"), work.Done, work.Total)
			if work.BytesTotal > 0 {
				const bytesPerMiB = 1024 * 1024
				label += fmt.Sprintf(v.wizard.tr("  ·  %.1f / %.1f MiB"), float64(work.BytesDone)/bytesPerMiB, float64(work.BytesTotal)/bytesPerMiB)
			}
			v.workLabel.SetText(label)
			v.workLabel.Show()
		case step.Progress == 1:
			v.busyBar.Hide()
			v.progressBar.SetValue(1)
			v.progressBar.Show()
			v.workLabel.Hide()
		default:
			v.progressBar.Hide()
			v.busyBar.Show()
			v.workLabel.Hide()
		}
		v.updateClock(now, now.Sub(v.startTime))
	})
}

func (v *StepBuildingView) updateClock(now time.Time, elapsed time.Duration) {
	v.timerLabel.SetText(fmt.Sprintf(v.wizard.tr("build_elapsed"), elapsed.Truncate(time.Second)))
	work := v.phaseWork
	if work == nil || work.Done == work.Total {
		v.remainingLabel.Hide()
		return
	}
	if remaining := estimatePhaseRemaining(*work, now.Sub(v.lastProgress)); remaining > 0 {
		v.remainingLabel.SetText(fmt.Sprintf(v.wizard.tr("build_remaining"), remaining))
	} else {
		v.remainingLabel.SetText(v.wizard.tr("build_estimating"))
	}
	v.remainingLabel.Show()
}

func estimatePhaseRemaining(work engine.WorkProgress, sinceUpdate time.Duration) time.Duration {
	if work.Done <= 0 || work.Done >= work.Total || work.Elapsed < 3*time.Second {
		return 0
	}
	remaining := time.Duration(float64(work.Elapsed)*float64(work.Total-work.Done)/float64(work.Done)) - max(0, sinceUpdate)
	if remaining <= 0 {
		return 0
	}
	return (remaining + 5*time.Second - 1).Truncate(5 * time.Second)
}

func (v *StepBuildingView) Container() fyne.CanvasObject {
	return v.container
}
