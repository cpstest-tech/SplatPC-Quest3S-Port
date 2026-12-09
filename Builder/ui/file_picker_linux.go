package ui

import (
	"errors"
	"fmt"
	"net/url"
	"path/filepath"

	"github.com/godbus/dbus/v5"
)

const fileChooserPortal = "org.freedesktop.portal.Desktop"

var errPortalUnavailable = errors.New("desktop file chooser portal unavailable")

func selectSystemPath(title string, directory bool) (string, error) {
	path, err := selectWithDesktopPortal(title, directory)
	if errors.Is(err, errPortalUnavailable) {
		return selectWithZenity(title, directory)
	}
	return path, err
}

func selectWithDesktopPortal(title string, directory bool) (string, error) {
	conn, err := dbus.ConnectSessionBus()
	if err != nil {
		return "", fmt.Errorf("%w: %w", errPortalUnavailable, err)
	}
	defer conn.Close()

	signals := make(chan *dbus.Signal, 8)
	conn.Signal(signals)
	if err := conn.AddMatchSignal(
		dbus.WithMatchSender(fileChooserPortal),
		dbus.WithMatchInterface("org.freedesktop.portal.Request"),
		dbus.WithMatchMember("Response"),
	); err != nil {
		return "", fmt.Errorf("%w: %w", errPortalUnavailable, err)
	}

	portal := conn.Object(fileChooserPortal, "/org/freedesktop/portal/desktop")
	options := map[string]dbus.Variant{
		"directory": dbus.MakeVariant(directory),
		"modal":     dbus.MakeVariant(true),
	}
	var request dbus.ObjectPath
	err = portal.Call("org.freedesktop.portal.FileChooser.OpenFile", 0, "", title, options).Store(&request)
	if err != nil {
		return "", fmt.Errorf("%w: %w", errPortalUnavailable, err)
	}

	for {
		select {
		case <-conn.Context().Done():
			return "", conn.Context().Err()
		case signal, open := <-signals:
			if !open {
				return "", fmt.Errorf("desktop portal disconnected")
			}
			if signal.Path == request {
				return desktopPortalPath(signal.Body)
			}
		}
	}
}

func desktopPortalPath(body []any) (string, error) {
	var response uint32
	var results map[string]dbus.Variant
	if err := dbus.Store(body, &response, &results); err != nil {
		return "", err
	}
	switch response {
	case 1:
		return "", nil
	case 0:
		// The single selection is returned as a file URI.
	default:
		return "", fmt.Errorf("desktop portal returned response %d", response)
	}
	uris, ok := results["uris"].Value().([]string)
	if !ok || len(uris) != 1 {
		return "", fmt.Errorf("desktop portal did not return a single path")
	}
	uri, err := url.Parse(uris[0])
	if err != nil || uri.Scheme != "file" || (uri.Host != "" && uri.Host != "localhost") || !filepath.IsAbs(uri.Path) {
		return "", fmt.Errorf("desktop portal did not return a local file")
	}
	return uri.Path, nil
}
