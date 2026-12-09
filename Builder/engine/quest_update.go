package engine

import (
	"context"
	"encoding/json"
	"io"
	"net/http"
	"net/url"
	"strconv"
	"strings"
	"time"
)

func releaseVersion(tag string) int {
	parts := strings.Split(strings.TrimPrefix(tag, "v"), ".")
	if len(parts) != 3 {
		return -1
	}
	code := 0
	for i, part := range parts {
		value, err := strconv.Atoi(part)
		if err != nil || value < 0 || (i == 0 && value > 99999) || (i != 0 && value > 99) {
			return -1
		}
		code = code*100 + value
	}
	return code
}

func CheckBuilderUpdate(ctx context.Context) *url.URL {
	current := releaseVersion(ReleaseTag)
	if current < 0 {
		return nil
	}
	const endpoint = "https://api.github.com/repos/cpstest-tech/SplatPC-Quest3S-Port/releases/latest"
	req, err := http.NewRequestWithContext(ctx, http.MethodGet, endpoint, nil)
	if err != nil {
		return nil
	}
	client := &http.Client{Timeout: 5 * time.Second}
	response, err := client.Do(req)
	if err != nil {
		return nil
	}
	defer response.Body.Close()
	if response.StatusCode != http.StatusOK {
		return nil
	}
	var release struct {
		Tag string `json:"tag_name"`
	}
	if err := json.NewDecoder(io.LimitReader(response.Body, 65536)).Decode(&release); err != nil || releaseVersion(release.Tag) <= current {
		return nil
	}
	link, _ := url.Parse(questRepository + "/releases/tag/" + url.PathEscape(release.Tag))
	return link
}
