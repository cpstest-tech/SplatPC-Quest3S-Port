package ui

import (
	"embed"
	"encoding/json"
	"os"
	"path/filepath"
	"strings"

	"fyne.io/fyne/v2"
	"fyne.io/fyne/v2/container"
	"fyne.io/fyne/v2/dialog"
	"fyne.io/fyne/v2/theme"
	"fyne.io/fyne/v2/widget"

	"splatquest-builder/engine"
)

//go:embed i18n/*.json assets/*.ttf
var questUI embed.FS

func readLanguage(language string) map[string]string {
	data, _ := questUI.ReadFile("i18n/" + language + ".json")
	translated := make(map[string]string)
	_ = json.Unmarshal(data, &translated)
	return translated
}

func preferredLanguage(app fyne.App) string {
	language := app.Preferences().String("language")
	if language == "en" || language == "it" {
		return language
	}
	for _, name := range []string{"LC_ALL", "LC_MESSAGES", "LANG"} {
		if value := os.Getenv(name); value != "" {
			if strings.HasPrefix(strings.ToLower(value), "it") {
				return "it"
			}
			break
		}
	}
	return "en"
}

func (w *Wizard) tr(key string) string {
	if text := w.messages[key]; text != "" {
		return text
	}
	return key
}

func (w *Wizard) languagePicker() *widget.Select {
	languages := widget.NewSelect([]string{"English", "Italiano"}, nil)
	if w.language == "it" {
		languages.SetSelected("Italiano")
	} else {
		languages.SetSelected("English")
	}
	languages.OnChanged = func(value string) {
		language := "en"
		if value == "Italiano" {
			language = "it"
		}
		if w.language == language {
			return
		}
		w.language = language
		w.messages = readLanguage(language)
		w.app.Preferences().SetString("language", language)
		if w.languageMenu != nil && w.languageMenu.Selected != value {
			apply := w.languageMenu.OnChanged
			w.languageMenu.OnChanged = nil
			w.languageMenu.SetSelected(value)
			w.languageMenu.OnChanged = apply
		}
		w.initViews()
		if w.report != nil {
			w.prereqView.ShowReport(*w.report)
		}
		if w.updateLink != nil {
			w.updateLink.SetText(w.tr("builder_update"))
		}
		w.GoToStep(w.currentStep)
	}
	return languages
}

func (w *Wizard) welcome() fyne.CanvasObject {
	title := widget.NewRichTextWithText(w.tr("welcome_title"))
	title.Segments[0].(*widget.TextSegment).Style.SizeName = theme.SizeNameHeadingText
	title.Segments[0].(*widget.TextSegment).Style.TextStyle.Bold = true
	action := widget.NewButtonWithIcon(w.tr("begin"), theme.NavigateNextIcon(), func() {
		w.GoToStep(StepSource)
	})
	action.Importance = widget.HighImportance
	content := container.NewVBox(title, wrappedLabel(w.tr("welcome_copy")), widget.NewSeparator(),
		widget.NewLabel(w.tr("interface_language")), w.languagePicker(), action)
	if w.installed != nil {
		content.Add(widget.NewButtonWithIcon(w.tr("open_installed"), theme.ConfirmIcon(), func() {
			w.doneView.SetInstalled(w.installed.device, w.installed.build)
			w.GoToStep(StepDone)
		}))
	}
	return container.NewPadded(container.NewCenter(container.NewGridWrap(fyne.NewSize(520, content.MinSize().Height), content)))
}

func (w *Wizard) installSource() fyne.CanvasObject {
	compile := widget.NewButton(w.tr("compile_from_dump"), func() {
		w.config.QuestBundlePath = ""
		if w.report != nil && !w.report.AllRequiredMet {
			w.GoToStep(StepPrereq)
			return
		}
		w.GoToStep(StepRoms)
	})
	useZIP := widget.NewButton(w.tr("install_from_zip"), func() {
		w.pickPath(w.tr("install_from_zip"), false, func(path string) {
			if err := engine.CheckQuestBundle(path); err != nil {
				dialog.ShowError(err, w.window)
				return
			}
			w.config.QuestBundlePath = path
			w.GoToStep(StepSettings)
		})
	})
	content := container.NewVBox(widget.NewLabelWithStyle(w.tr("install_source"), fyne.TextAlignLeading, fyne.TextStyle{Bold: true}),
		compile, useZIP)
	if w.config.QuestBundlePath != "" {
		content.Add(wrappedLabel(filepath.Base(w.config.QuestBundlePath)))
	}
	content.Add(widget.NewButton(w.tr("back"), func() { w.GoToStep(StepWelcome) }))
	return container.NewPadded(container.NewCenter(content))
}
