package settings

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestQuestSettingsPreserveRuntimeOptions(t *testing.T) {
	dir := t.TempDir()
	path := filepath.Join(dir, "settings.ini")
	existing := "# Custom settings\nresolution=720p\nlanguage=2\nplayer_name=Old\n"
	if err := os.WriteFile(path, []byte(existing), 0600); err != nil {
		t.Fatal(err)
	}
	cfg := Configuration{PlayerName: "Ink", LanguageID: 4, Resolution: "1080p"}
	if err := WriteQuestSettingsIni(cfg, dir); err != nil {
		t.Fatal(err)
	}
	data, err := os.ReadFile(path)
	if err != nil {
		t.Fatal(err)
	}
	for _, line := range []string{"# Custom settings\n", "resolution=720p\n", "console_language=4\n", "player_name=Ink\n"} {
		if !strings.Contains(string(data), line) {
			t.Errorf("missing %q in %s", line, data)
		}
	}
	if strings.Contains(string(data), "mouse_sensitivity=") {
		t.Error("Quest settings initialized a desktop option")
	}
}

func TestQuestPlayerNameValidation(t *testing.T) {
	for _, tc := range []struct {
		name   string
		online bool
		valid  bool
	}{
		{"Èrica", false, true},
		{"Èrica", true, false},
		{"Ink-02", true, true},
		{"A", true, false},
		{"TooLongName", true, false},
		{"", true, true},
	} {
		if err := ValidateQuestPlayerName(tc.name, tc.online); (err == nil) != tc.valid {
			t.Errorf("name %q, online %v: %v", tc.name, tc.online, err)
		}
	}
}
