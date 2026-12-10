package ui

import (
	"image/png"
	"os"
	"path/filepath"
	"testing"

	"fyne.io/fyne/v2"
	"fyne.io/fyne/v2/test"
)

func TestQuestWelcomePreview(t *testing.T) {
	dir := os.Getenv("SPLATQUEST_UI_CAPTURE_DIR")
	if dir == "" {
		t.Skip("preview export is enabled in the Builder CI job")
	}
	app := test.NewApp()
	app.Settings().SetTheme(&SplatTheme{})
	window := app.NewWindow("SplatQuest Builder")
	defer window.Close()
	w := &Wizard{app: app, window: window, language: "it", messages: readLanguage("it")}
	window.SetContent(w.welcome())
	window.Resize(fyne.NewSize(800, 475))
	if err := os.MkdirAll(dir, 0755); err != nil {
		t.Fatal(err)
	}
	f, err := os.Create(filepath.Join(dir, "splatquest-builder.png"))
	if err != nil {
		t.Fatal(err)
	}
	defer f.Close()
	if err := png.Encode(f, window.Canvas().Capture()); err != nil {
		t.Fatal(err)
	}
}
