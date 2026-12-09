package engine

import (
	"path/filepath"
	"reflect"
	"testing"
)

func TestCheckQuestManifestAcceptsOnlyEurope288(t *testing.T) {
	if err := CheckQuestManifest(filepath.Join("Manifest", "Gambit_v288.manifest")); err != nil {
		t.Errorf("expected the European 288 manifest to be accepted, got %v", err)
	}
	for _, name := range []string{"Gambit_v16.manifest", "Gambit_usa_v288.manifest", "Gambit_jpn_v288.manifest"} {
		if err := CheckQuestManifest(filepath.Join("Manifest", name)); err == nil {
			t.Errorf("expected %s to be refused", name)
		}
	}
}

func TestVersionDefines(t *testing.T) {
	if got, want := versionDefines(""), []string{"-DRBREW_APP_VERSION=", "-DRBREW_BUILD_VERSION=dev"}; !reflect.DeepEqual(got, want) {
		t.Errorf("empty release tag: got %v, want %v", got, want)
	}
	if got, want := versionDefines("  \t\n "), []string{"-DRBREW_APP_VERSION=", "-DRBREW_BUILD_VERSION=dev"}; !reflect.DeepEqual(got, want) {
		t.Errorf("whitespace release tag: got %v, want %v", got, want)
	}
	if got, want := versionDefines(" v1.0.10 "), []string{"-DRBREW_APP_VERSION=v1.0.10", "-DRBREW_BUILD_VERSION=v1.0.10"}; !reflect.DeepEqual(got, want) {
		t.Errorf("release tag: got %v, want %v", got, want)
	}
}
