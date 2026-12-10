package engine

import (
	"context"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

func TestFetchQuestReleaseErrorsSayWhatToDo(t *testing.T) {
	cases := []struct {
		name    string
		handler http.HandlerFunc
		want    string
	}{
		{"missing release", func(w http.ResponseWriter, r *http.Request) { http.NotFound(w, r) }, "no Quest release is published"},
		{"server error", func(w http.ResponseWriter, r *http.Request) { http.Error(w, "x", 502) }, "Try again in a few minutes"},
		{"damaged json", func(w http.ResponseWriter, r *http.Request) { w.Write([]byte("{oops")) }, "damaged"},
	}
	for _, c := range cases {
		server := httptest.NewServer(c.handler)
		_, err := fetchQuestReleaseFrom(context.Background(), server.URL)
		server.Close()
		if err == nil || !strings.Contains(err.Error(), c.want) {
			t.Errorf("%s: got %v, want %q", c.name, err, c.want)
		}
	}
	_, err := fetchQuestReleaseFrom(context.Background(), "http://127.0.0.1:1/update.json")
	if err == nil || !strings.Contains(err.Error(), "internet connection") {
		t.Errorf("unreachable server: %v", err)
	}
	if _, err := fetchQuestRelease(context.Background(), "http://example.org/update.json"); err == nil || !strings.Contains(err.Error(), "HTTPS") {
		t.Errorf("plain http feed accepted: %v", err)
	}
	downgrade := httptest.NewServer(http.RedirectHandler("http://example.org/update.json", http.StatusFound))
	defer downgrade.Close()
	if _, err := fetchQuestReleaseFrom(context.Background(), downgrade.URL); err == nil || !strings.Contains(err.Error(), "redirect") {
		t.Errorf("redirect to plain http followed: %v", err)
	}
}

func TestLocalQuestDistributionChecksItsFiles(t *testing.T) {
	dir := t.TempDir()
	t.Setenv("SPLATQUEST_DIST_DIR", dir)
	if _, err := resolveQuestDistribution(context.Background(), t.TempDir(), "", t.Logf); err == nil ||
		!strings.Contains(err.Error(), "runtime-android") {
		t.Fatalf("empty distribution folder: %v", err)
	}
}

func TestQuestFreeSpaceCheck(t *testing.T) {
	if err := checkFreeSpace(t.TempDir(), 1<<62, "test"); err == nil || !strings.Contains(err.Error(), "not enough free disk space") {
		t.Fatalf("huge requirement accepted: %v", err)
	}
	if err := checkFreeSpace(t.TempDir(), 1, "test"); err != nil {
		t.Fatalf("tiny requirement refused: %v", err)
	}
}
