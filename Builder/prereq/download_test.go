package prereq

import (
	"context"
	"crypto/sha256"
	"encoding/hex"
	"fmt"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"sync/atomic"
	"testing"
	"time"
)

func fastDownloads(t *testing.T) {
	t.Helper()
	delays, stall := downloadRetryDelays, downloadStallTimeout
	downloadRetryDelays = []time.Duration{time.Millisecond, time.Millisecond, time.Millisecond}
	downloadStallTimeout = 200 * time.Millisecond
	t.Cleanup(func() { downloadRetryDelays, downloadStallTimeout = delays, stall })
}

func digestOf(data []byte) string {
	sum := sha256.Sum256(data)
	return hex.EncodeToString(sum[:])
}

var payload = []byte(strings.Repeat("SplatQuest download test payload. ", 4096))

func TestDownloadRetriesTransientErrors(t *testing.T) {
	fastDownloads(t)
	var requests atomic.Int32
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if requests.Add(1) < 3 {
			http.Error(w, "busy", http.StatusServiceUnavailable)
			return
		}
		w.Write(payload)
	}))
	defer server.Close()
	dest := filepath.Join(t.TempDir(), "file.bin")
	if err := Download(context.Background(), server.URL, dest, digestOf(payload), nil); err != nil {
		t.Fatal(err)
	}
	if requests.Load() != 3 {
		t.Fatalf("expected 3 requests, got %d", requests.Load())
	}
}

func TestDownloadResumesPartialFile(t *testing.T) {
	fastDownloads(t)
	var ranges []string
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		ranges = append(ranges, r.Header.Get("Range"))
		var offset int
		if _, err := fmt.Sscanf(r.Header.Get("Range"), "bytes=%d-", &offset); err == nil {
			w.Header().Set("Content-Range", fmt.Sprintf("bytes %d-%d/%d", offset, len(payload)-1, len(payload)))
			w.WriteHeader(http.StatusPartialContent)
			w.Write(payload[offset:])
			return
		}
		w.Write(payload)
	}))
	defer server.Close()
	dest := filepath.Join(t.TempDir(), "file.bin")
	half := len(payload) / 2
	if err := os.WriteFile(dest+".part", payload[:half], 0o644); err != nil {
		t.Fatal(err)
	}
	if err := Download(context.Background(), server.URL, dest, digestOf(payload), nil); err != nil {
		t.Fatal(err)
	}
	if len(ranges) != 1 || ranges[0] != fmt.Sprintf("bytes=%d-", half) {
		t.Fatalf("expected one range request from %d, got %q", half, ranges)
	}
	if _, err := os.Stat(dest + ".part"); !os.IsNotExist(err) {
		t.Fatalf("partial file left behind: %v", err)
	}
}

func TestDownloadRestartsWhenServerIgnoresRange(t *testing.T) {
	fastDownloads(t)
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) { w.Write(payload) }))
	defer server.Close()
	dest := filepath.Join(t.TempDir(), "file.bin")
	if err := os.WriteFile(dest+".part", []byte("stale"), 0o644); err != nil {
		t.Fatal(err)
	}
	if err := Download(context.Background(), server.URL, dest, digestOf(payload), nil); err != nil {
		t.Fatal(err)
	}
}

func TestDownloadDropsStalledConnection(t *testing.T) {
	fastDownloads(t)
	var requests atomic.Int32
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if requests.Add(1) == 1 {
			w.Header().Set("Content-Length", fmt.Sprint(len(payload)))
			w.Write(payload[:100])
			w.(http.Flusher).Flush()
			select {
			case <-r.Context().Done():
			case <-time.After(5 * time.Second):
			}
			return
		}
		var offset int
		fmt.Sscanf(r.Header.Get("Range"), "bytes=%d-", &offset)
		if offset > 0 {
			w.WriteHeader(http.StatusPartialContent)
		}
		w.Write(payload[offset:])
	}))
	defer server.Close()
	dest := filepath.Join(t.TempDir(), "file.bin")
	start := time.Now()
	if err := Download(context.Background(), server.URL, dest, digestOf(payload), nil); err != nil {
		t.Fatal(err)
	}
	if time.Since(start) > 3*time.Second {
		t.Fatalf("stalled connection was not dropped quickly (%s)", time.Since(start))
	}
}

func TestDownloadRejectsWrongChecksum(t *testing.T) {
	fastDownloads(t)
	var requests atomic.Int32
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		requests.Add(1)
		w.Write(payload)
	}))
	defer server.Close()
	dest := filepath.Join(t.TempDir(), "file.bin")
	err := Download(context.Background(), server.URL, dest, strings.Repeat("0", 64), nil)
	if err == nil || !strings.Contains(err.Error(), "checksum mismatch") {
		t.Fatalf("wrong checksum accepted: %v", err)
	}
	if requests.Load() != 2 {
		t.Fatalf("expected one fresh retry after a mismatch, got %d requests", requests.Load())
	}
	for _, path := range []string{dest, dest + ".part"} {
		if _, err := os.Stat(path); !os.IsNotExist(err) {
			t.Fatalf("%s kept after a checksum mismatch", path)
		}
	}
}

func TestDownloadDoesNotRetryMissingFile(t *testing.T) {
	fastDownloads(t)
	var requests atomic.Int32
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		requests.Add(1)
		http.NotFound(w, r)
	}))
	defer server.Close()
	err := Download(context.Background(), server.URL, filepath.Join(t.TempDir(), "file.bin"), "", nil)
	if err == nil || !strings.Contains(err.Error(), "404") || requests.Load() != 1 {
		t.Fatalf("404: err %v after %d requests", err, requests.Load())
	}
}

func TestDownloadKeepsVerifiedFile(t *testing.T) {
	dest := filepath.Join(t.TempDir(), "file.bin")
	if err := os.WriteFile(dest, payload, 0o644); err != nil {
		t.Fatal(err)
	}
	if err := Download(context.Background(), "http://127.0.0.1:1/unreachable", dest, digestOf(payload), nil); err != nil {
		t.Fatalf("verified file downloaded again: %v", err)
	}
}

func TestDownloadRefusesInsecureRedirect(t *testing.T) {
	fastDownloads(t)
	server := httptest.NewTLSServer(http.RedirectHandler("http://example.invalid/file", http.StatusFound))
	defer server.Close()
	client := downloadClient
	downloadClient = &http.Client{Transport: server.Client().Transport, CheckRedirect: client.CheckRedirect}
	t.Cleanup(func() { downloadClient = client })
	err := Download(context.Background(), server.URL, filepath.Join(t.TempDir(), "file.bin"), "", nil)
	if err == nil || !strings.Contains(err.Error(), "insecure") {
		t.Fatalf("redirect to http followed: %v", err)
	}
}

func TestDownloadStopsWhenCancelled(t *testing.T) {
	fastDownloads(t)
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		http.Error(w, "busy", http.StatusServiceUnavailable)
	}))
	defer server.Close()
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	if err := Download(ctx, server.URL, filepath.Join(t.TempDir(), "file.bin"), "", nil); err != context.Canceled {
		t.Fatalf("cancelled download returned %v", err)
	}
}
