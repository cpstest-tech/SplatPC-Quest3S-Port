package settings

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestProjectServerIsTheOnlyServer(t *testing.T) {
	cfg := DefaultConfiguration(t.TempDir())
	if cfg.OnlineServer != ProjectServer.Server || cfg.OnlineRegister != ProjectServer.Register {
		t.Fatalf("default server: %+v", cfg)
	}

	// An old settings.ini that names another server must not change it.
	dir := t.TempDir()
	path := filepath.Join(dir, "settings.ini")
	old := "online_server=173.249.46.125:60000\nonline_account=https://account.protarium.online\nonline_boss=https://boss.example\nonline_nncs1=1.2.3.4\n"
	if err := os.WriteFile(path, []byte(old), 0o644); err != nil {
		t.Fatal(err)
	}
	if err := LoadSettingsIni(path, &cfg); err != nil {
		t.Fatal(err)
	}
	if cfg.OnlineServer != ProjectServer.Server || cfg.OnlineAccount != "" || cfg.OnlineBoss != "" ||
		cfg.OnlineNncs1 != ProjectServer.Nncs1 || !cfg.EnableOnline {
		t.Fatalf("an old settings.ini replaced the project server: %+v", cfg)
	}

	if err := WriteSettingsIni(cfg, dir); err != nil {
		t.Fatal(err)
	}
	data, _ := os.ReadFile(path)
	if want := "online_server=" + ProjectServer.Server; !strings.Contains(string(data), want) {
		t.Fatalf("settings.ini lacks %q:\n%s", want, data)
	}
}
