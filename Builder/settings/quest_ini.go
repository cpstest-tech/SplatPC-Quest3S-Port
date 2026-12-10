package settings

import (
	"fmt"
	"os"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
)

var questOnlinePseudo = regexp.MustCompile(`^[A-Za-z0-9 _.\-]{2,10}$`)

func ValidateQuestPlayerName(name string, online bool) error {
	name = strings.TrimSpace(name)
	if online && name != "" && !questOnlinePseudo.MatchString(name) {
		return fmt.Errorf("Online nicknames must have 2–10 characters: A–Z, 0–9, spaces, _, - or .")
	}
	return nil
}

// WriteQuestSettingsIni updates only the settings written by the Quest installer.
func WriteQuestSettingsIni(cfg Configuration, outFolder string) error {
	if err := ValidateQuestPlayerName(cfg.PlayerName, cfg.EnableOnline); err != nil {
		return err
	}
	pairs := [][2]string{
		{"player_name", cfg.PlayerName},
		{"pseudo", cfg.PlayerName},
		{"console_language", strconv.Itoa(cfg.LanguageID)},
		{"console_region", RegionMask("EUR")},
		{"online_server", cfg.OnlineServer},
		{"online_register", cfg.OnlineRegister},
		{"online_account", cfg.OnlineAccount},
		{"online_boss", cfg.OnlineBoss},
		{"online_nncs1", cfg.OnlineNncs1},
		{"online_nncs2", cfg.OnlineNncs2},
	}
	values := make(map[string]string, len(pairs))
	for _, pair := range pairs {
		key, value := pair[0], strings.TrimSpace(pair[1])
		if !cfg.EnableOnline && strings.HasPrefix(key, "online_") {
			value = ""
		}
		if strings.ContainsAny(value, "\r\n\x00") {
			return fmt.Errorf("invalid value for %s", key)
		}
		values[key] = value
	}

	path := filepath.Join(outFolder, "settings.ini")
	existing, err := os.ReadFile(path)
	if err != nil && !os.IsNotExist(err) {
		return err
	}
	var result strings.Builder
	seen := make(map[string]bool, len(pairs))
	for _, line := range strings.Split(strings.TrimSuffix(string(existing), "\n"), "\n") {
		if len(existing) == 0 {
			break
		}
		key, _, hasValue := strings.Cut(line, "=")
		key = strings.TrimSpace(key)
		if value, managed := values[key]; hasValue && managed {
			if seen[key] {
				continue
			}
			line = key + "=" + value
			seen[key] = true
		}
		result.WriteString(strings.TrimSuffix(line, "\r") + "\n")
	}
	for _, pair := range pairs {
		key := pair[0]
		if !seen[key] {
			result.WriteString(key + "=" + values[key] + "\n")
		}
	}

	tmp, err := os.CreateTemp(outFolder, ".settings-*.ini")
	if err != nil {
		return err
	}
	defer os.Remove(tmp.Name())
	_, writeErr := tmp.WriteString(result.String())
	closeErr := tmp.Close()
	if writeErr != nil {
		return writeErr
	}
	if closeErr != nil {
		return closeErr
	}
	return os.Rename(tmp.Name(), path)
}
