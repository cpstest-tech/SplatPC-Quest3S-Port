package prereq

import (
	"context"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"fmt"
	"hash"
	"io"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"time"
)

// Download settings, variables so tests can shorten them.
var (
	downloadRetryDelays  = []time.Duration{2 * time.Second, 5 * time.Second, 15 * time.Second}
	downloadStallTimeout = 60 * time.Second
)

var errInsecureRedirect = errors.New("refusing a redirect from HTTPS to an insecure address")

var downloadClient = &http.Client{
	Transport: &http.Transport{
		Proxy:                 http.ProxyFromEnvironment,
		DialContext:           (&net.Dialer{Timeout: 30 * time.Second, KeepAlive: 30 * time.Second}).DialContext,
		ForceAttemptHTTP2:     true,
		TLSHandshakeTimeout:   30 * time.Second,
		ResponseHeaderTimeout: 60 * time.Second,
		IdleConnTimeout:       90 * time.Second,
	},
	CheckRedirect: func(req *http.Request, via []*http.Request) error {
		if len(via) >= 10 {
			return errors.New("too many redirects")
		}
		if len(via) > 0 && via[0].URL.Scheme == "https" && req.URL.Scheme != "https" {
			return errInsecureRedirect
		}
		return nil
	},
}

// errPermanent marks a failure that another attempt cannot fix.
type errPermanent struct{ err error }

func (e errPermanent) Error() string { return e.err.Error() }
func (e errPermanent) Unwrap() error { return e.err }

// Download saves url to dest. A transient failure is retried, a partial file
// (dest.part) is resumed with an HTTP range request, also by a later run, and
// a connection that delivers nothing for a minute is dropped and retried.
// When expected is set, dest must have that hex digest (newDigest, SHA-256 by
// default); a matching dest is kept without downloading again.
func Download(ctx context.Context, url, dest, expected string, newDigest func() hash.Hash) error {
	if newDigest == nil {
		newDigest = sha256.New
	}
	if expected != "" {
		if digest, err := fileDigest(dest, newDigest); err == nil && strings.EqualFold(digest, expected) {
			return nil
		}
	}
	if err := os.MkdirAll(filepath.Dir(dest), 0o755); err != nil {
		return err
	}
	partial := dest + ".part"
	mismatchRetried := false
	var lastErr error
	for attempt := 0; ; attempt++ {
		if attempt > 0 {
			delay := downloadRetryDelays[min(attempt-1, len(downloadRetryDelays)-1)]
			select {
			case <-ctx.Done():
				return ctx.Err()
			case <-time.After(delay):
			}
		}
		err := fetchOnce(ctx, url, partial)
		if err == nil {
			err = checkDigest(partial, filepath.Base(dest), expected, newDigest)
			if err == nil {
				return os.Rename(partial, dest)
			}
			_ = os.Remove(partial)
			if mismatchRetried {
				return err
			}
			mismatchRetried = true // a damaged transfer: download once more from scratch
		}
		if ctx.Err() != nil {
			return ctx.Err()
		}
		var permanent errPermanent
		if errors.As(err, &permanent) {
			return permanent.err
		}
		lastErr = err
		if attempt >= len(downloadRetryDelays) {
			return fmt.Errorf("%w (gave up after %d attempts)", lastErr, attempt+1)
		}
	}
}

// fetchOnce downloads url into partial, continuing it when the server allows.
func fetchOnce(ctx context.Context, url, partial string) error {
	var offset int64
	if info, err := os.Stat(partial); err == nil && info.Mode().IsRegular() {
		offset = info.Size()
	}
	attemptCtx, cancel := context.WithCancel(ctx)
	defer cancel()
	req, err := http.NewRequestWithContext(attemptCtx, http.MethodGet, url, nil)
	if err != nil {
		return errPermanent{err}
	}
	if offset > 0 {
		req.Header.Set("Range", fmt.Sprintf("bytes=%d-", offset))
	}
	resp, err := downloadClient.Do(req)
	if errors.Is(err, errInsecureRedirect) {
		return errPermanent{err}
	}
	if err != nil {
		return err
	}
	defer resp.Body.Close()

	flags := os.O_CREATE | os.O_WRONLY
	switch {
	case resp.StatusCode == http.StatusPartialContent && offset > 0:
		flags |= os.O_APPEND
	case resp.StatusCode == http.StatusOK:
		flags |= os.O_TRUNC
	case resp.StatusCode == http.StatusRequestedRangeNotSatisfiable:
		_ = os.Remove(partial) // the partial file no longer matches: start over
		return fmt.Errorf("HTTP %s", resp.Status)
	case resp.StatusCode == http.StatusTooManyRequests || resp.StatusCode == http.StatusRequestTimeout ||
		resp.StatusCode >= 500:
		return fmt.Errorf("HTTP %s", resp.Status)
	default:
		return errPermanent{fmt.Errorf("HTTP %s", resp.Status)}
	}
	out, err := os.OpenFile(partial, flags, 0o644)
	if err != nil {
		return errPermanent{err}
	}
	body := &stallReader{reader: resp.Body, timer: time.AfterFunc(downloadStallTimeout, cancel)}
	_, copyErr := io.Copy(out, body)
	stalled := body.stop()
	if err := errors.Join(copyErr, out.Close()); err != nil {
		if stalled && ctx.Err() == nil {
			return fmt.Errorf("the download stalled for %s", downloadStallTimeout)
		}
		return err
	}
	return nil
}

// stallReader cancels the request when no data arrives within the timer's
// duration. stop reports whether that happened.
type stallReader struct {
	reader io.Reader
	timer  *time.Timer
	mu     sync.Mutex
}

func (r *stallReader) Read(buffer []byte) (int, error) {
	n, err := r.reader.Read(buffer)
	if n > 0 {
		r.mu.Lock()
		r.timer.Reset(downloadStallTimeout)
		r.mu.Unlock()
	}
	return n, err
}

func (r *stallReader) stop() bool {
	r.mu.Lock()
	defer r.mu.Unlock()
	return !r.timer.Stop()
}

func checkDigest(path, name, expected string, newDigest func() hash.Hash) error {
	if expected == "" {
		return nil
	}
	actual, err := fileDigest(path, newDigest)
	if err != nil {
		return err
	}
	if !strings.EqualFold(actual, expected) {
		return fmt.Errorf("SHA-%d checksum mismatch for %s: got %s, expected %s", len(actual)*4, name, actual, expected)
	}
	return nil
}

func fileDigest(path string, newDigest func() hash.Hash) (string, error) {
	file, err := os.Open(path)
	if err != nil {
		return "", err
	}
	defer file.Close()
	digest := newDigest()
	if _, err := io.Copy(digest, file); err != nil {
		return "", err
	}
	return hex.EncodeToString(digest.Sum(nil)), nil
}
