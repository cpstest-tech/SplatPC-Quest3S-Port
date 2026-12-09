package ui

import (
	"embed"
	"encoding/json"
	"os"
	"strings"

	"fyne.io/fyne/v2"
	"fyne.io/fyne/v2/canvas"
	"fyne.io/fyne/v2/container"
	"fyne.io/fyne/v2/theme"
	"fyne.io/fyne/v2/widget"
)

//go:embed i18n/*.json assets/quest-ink.svg assets/*.ttf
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
	art, _ := questUI.ReadFile("assets/quest-ink.svg")
	picture := canvas.NewImageFromResource(fyne.NewStaticResource("quest-ink.svg", art))
	picture.FillMode = canvas.ImageFillContain
	picture.SetMinSize(fyne.NewSize(220, 220))
	title := widget.NewRichTextWithText(w.tr("welcome_title"))
	title.Segments[0].(*widget.TextSegment).Style.SizeName = theme.SizeNameHeadingText
	title.Segments[0].(*widget.TextSegment).Style.TextStyle.Bold = true
	action := widget.NewButtonWithIcon(w.tr("begin"), theme.NavigateNextIcon(), func() {
		if w.report != nil && !w.report.AllRequiredMet {
			w.GoToStep(StepPrereq)
		} else {
			w.GoToStep(StepRoms)
		}
	})
	action.Importance = widget.HighImportance
	content := container.NewVBox(title, wrappedLabel(w.tr("welcome_copy")), widget.NewSeparator(),
		widget.NewLabel(w.tr("interface_language")), w.languagePicker(), action)
	return container.NewPadded(container.NewCenter(container.NewGridWithColumns(2, content, picture)))
}
