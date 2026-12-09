package ui

import (
	"errors"
	"fmt"

	"fyne.io/fyne/v2"
	"fyne.io/fyne/v2/dialog"
	"github.com/ncruces/zenity"
)

func (w *Wizard) pickPath(title string, directory bool, selected func(string)) {
	if w.pickingPath {
		return
	}
	w.pickingPath = true
	step := w.currentStep
	go func() {
		path, err := selectSystemPath(title, directory)
		fyne.Do(func() {
			w.pickingPath = false
			if w.currentStep != step || errors.Is(err, zenity.ErrCanceled) {
				return
			}
			if err != nil {
				dialog.ShowError(fmt.Errorf("could not open the system file picker: %w", err), w.window)
				return
			}
			if path != "" {
				selected(path)
			}
		})
	}()
}

func selectWithZenity(title string, directory bool) (string, error) {
	options := []zenity.Option{zenity.Title(title), zenity.Modal()}
	if directory {
		options = append(options, zenity.Directory())
	}
	return zenity.SelectFile(options...)
}
