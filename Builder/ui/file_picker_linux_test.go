package ui

import (
	"testing"

	"github.com/godbus/dbus/v5"
)

func TestDesktopPortalPath(t *testing.T) {
	tests := []struct {
		name     string
		response uint32
		uris     []string
		want     string
		wantErr  bool
	}{
		{name: "local folder", uris: []string{"file:///tmp/Splatoon%20+%20Update%20%5B288%5D"}, want: "/tmp/Splatoon + Update [288]"},
		{name: "cancelled", response: 1},
		{name: "portal failure", response: 2, wantErr: true},
		{name: "no selection", wantErr: true},
		{name: "remote URI", uris: []string{"smb://server/Splatoon"}, wantErr: true},
	}
	for _, test := range tests {
		t.Run(test.name, func(t *testing.T) {
			results := map[string]dbus.Variant{}
			if test.uris != nil {
				results["uris"] = dbus.MakeVariant(test.uris)
			}
			path, err := desktopPortalPath([]any{test.response, results})
			if path != test.want || (err != nil) != test.wantErr {
				t.Fatalf("desktopPortalPath() = %q, %v; want %q (error: %t)", path, err, test.want, test.wantErr)
			}
		})
	}
}
