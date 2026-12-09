//go:build !linux

package ui

func selectSystemPath(title string, directory bool) (string, error) {
	return selectWithZenity(title, directory)
}
