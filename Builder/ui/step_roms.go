package ui

import (
	"fmt"
	"os"
	"path/filepath"

	"fyne.io/fyne/v2"
	"fyne.io/fyne/v2/container"
	"fyne.io/fyne/v2/dialog"
	"fyne.io/fyne/v2/theme"
	"fyne.io/fyne/v2/widget"

	"splatpc-builder/roms"
	"splatpc-builder/settings"
)

type StepRomsView struct {
	wizard *Wizard

	container     *fyne.Container
	baseDumpEntry *widget.Entry
	baseBrowseBtn *widget.Button
	baseStatusLbl *widget.Label
	baseInfoCard  *widget.Card

	layersList  *fyne.Container
	addLayerBtn *widget.Button
	layersCard  *widget.Card

	outputEntry     *widget.Entry
	outputBrowseBtn *widget.Button

	prevBtn *widget.Button
	nextBtn *widget.Button
}

func NewStepRomsView(w *Wizard) *StepRomsView {
	v := &StepRomsView{
		wizard:     w,
		layersList: container.NewVBox(),
	}
	v.initUI()
	v.refreshLayers()
	return v
}

func (v *StepRomsView) initUI() {
	title := widget.NewLabelWithStyle(v.wizard.tr("files"), fyne.TextAlignLeading, fyne.TextStyle{Bold: true})
	desc := wrappedLabel(v.wizard.tr("files_help"))

	// Base ROM section
	v.baseDumpEntry = widget.NewEntry()
	v.baseDumpEntry.SetPlaceHolder("Path to base Splatoon dump folder (containing code, content, meta)")
	v.baseDumpEntry.OnChanged = func(val string) {
		v.wizard.config.BaseDumpPath = val
		v.validateBaseROM(val)
	}

	v.baseBrowseBtn = widget.NewButtonWithIcon(v.wizard.tr("browse"), theme.FolderOpenIcon(), func() {
		dialog.ShowFolderOpen(func(uri fyne.ListableURI, err error) {
			if err == nil && uri != nil {
				v.baseDumpEntry.SetText(uri.Path())
			}
		}, v.wizard.window)
	})

	v.baseStatusLbl = wrappedLabel(v.wizard.tr("base_needed"))
	v.baseInfoCard = widget.NewCard(v.wizard.tr("base"), "",
		container.NewVBox(
			container.NewBorder(nil, nil, nil, v.baseBrowseBtn, v.baseDumpEntry),
			v.baseStatusLbl,
		),
	)

	// Overlays section
	v.addLayerBtn = widget.NewButtonWithIcon(v.wizard.tr("browse"), theme.ContentAddIcon(), func() {
		dialog.ShowFolderOpen(func(uri fyne.ListableURI, err error) {
			if err == nil && uri != nil {
				if err := v.addUpdate(uri.Path()); err != nil {
					dialog.ShowError(err, v.wizard.window)
				}
			}
		}, v.wizard.window)
	})

	v.layersCard = widget.NewCard(v.wizard.tr("update"), "",
		container.NewVBox(
			v.layersList,
			container.NewHBox(v.addLayerBtn),
		),
	)

	// Output directory section
	v.outputEntry = widget.NewEntry()
	v.outputEntry.SetText(v.wizard.config.OutputDir)
	v.outputEntry.OnChanged = func(val string) {
		v.wizard.config.OutputDir = val
		iniPath := filepath.Join(val, "settings.ini")
		if _, err := os.Stat(iniPath); err == nil {
			if err := settings.LoadSettingsIni(iniPath, &v.wizard.config); err == nil {
				if v.wizard.settingsView != nil {
					v.wizard.settingsView.SyncUIFromConfig()
				}
			}
		}
	}

	v.outputBrowseBtn = widget.NewButtonWithIcon("Browse...", theme.FolderOpenIcon(), func() {
		dialog.ShowFolderOpen(func(uri fyne.ListableURI, err error) {
			if err == nil && uri != nil {
				v.outputEntry.SetText(uri.Path())
			}
		}, v.wizard.window)
	})

	outputCard := widget.NewCard("3. Destination Output Folder", "Directory where the ready-to-play Splatoon PC port will be installed",
		container.NewBorder(nil, nil, nil, v.outputBrowseBtn, v.outputEntry),
	)

	v.prevBtn = widget.NewButtonWithIcon(v.wizard.tr("back"), theme.NavigateBackIcon(), func() {
		v.wizard.GoToStep(StepWelcome)
	})

	v.nextBtn = widget.NewButtonWithIcon(v.wizard.tr("continue"), theme.NavigateNextIcon(), func() {
		v.wizard.GoToStep(StepSettings)
	})
	v.nextBtn.Importance = widget.HighImportance
	v.nextBtn.Disable()
	v.baseDumpEntry.SetText(v.wizard.config.BaseDumpPath)

	topBar := container.NewVBox(
		title,
		desc,
		widget.NewSeparator(),
	)

	bottomBar := container.NewBorder(
		nil, nil,
		v.prevBtn,
		v.nextBtn,
	)

	v.container = container.NewBorder(
		topBar,
		bottomBar,
		nil,
		nil,
		container.NewVScroll(
			container.NewVBox(
				v.baseInfoCard,
				widget.NewSeparator(),
				v.layersCard,
				widget.NewAccordion(widget.NewAccordionItem(v.wizard.tr("advanced"), outputCard)),
			),
		),
	)
}

func (v *StepRomsView) validateBaseROM(path string) {
	if path == "" {
		v.baseStatusLbl.SetText(v.wizard.tr("base_needed"))
		v.nextBtn.Disable()
		return
	}

	info := roms.ValidateDump(path)
	if !info.IsValidDump || !info.IsV16 || !info.HasRPX || info.ProductCode != "WUP-P-AGMP" {
		v.baseStatusLbl.SetText(v.wizard.tr("base_needed"))
		v.nextBtn.Disable()
		return
	}

	v.baseStatusLbl.SetText("✓ " + v.wizard.tr("base_ok"))
	if len(v.wizard.overlays) == 1 {
		v.nextBtn.Enable()
	} else {
		v.nextBtn.Disable()
	}
}

func (v *StepRomsView) addUpdate(folder string) error {
	if err := roms.CheckQuestMergedDump(roms.ValidateDump(folder)); err != nil {
		return err
	}
	layer, err := roms.NewLayerFromPath(folder)
	if err != nil {
		return err
	}
	v.wizard.overlays = []roms.RomLayer{layer}
	v.refreshLayers()
	return nil
}

func (v *StepRomsView) dropFolders(files []fyne.URI) {
	for _, file := range files {
		if file.Scheme() != "file" {
			continue
		}
		info := roms.ValidateDump(file.Path())
		if info.IsV16 && info.ProductCode == "WUP-P-AGMP" && info.HasRPX {
			v.baseDumpEntry.SetText(file.Path())
		} else if err := v.addUpdate(file.Path()); err != nil {
			dialog.ShowError(err, v.wizard.window)
		}
	}
}

func (v *StepRomsView) refreshLayers() {
	v.layersList.Objects = nil

	if len(v.wizard.overlays) == 0 {
		v.layersList.Add(wrappedLabel(v.wizard.tr("update_needed")))
	} else {
		for i, layer := range v.wizard.overlays {
			idx := i
			l := layer

			badge := "[Mod]"
			if l.IsV288 {
				badge = "⭐ [v288 Update (Active RPX)]"
			} else if l.HasRPX {
				badge = "⚠️ [Mod - RPX Ignored]"
			}

			lbl := widget.NewLabelWithStyle(fmt.Sprintf("#%d %s %s", idx+1, badge, l.Name), fyne.TextAlignLeading, fyne.TextStyle{Bold: true})
			subLbl := widget.NewLabel(l.Path)

			var btnUp *widget.Button
			var btnDown *widget.Button

			btnUp = widget.NewButtonWithIcon("", theme.MoveUpIcon(), func() {
				if idx > 0 {
					v.wizard.overlays[idx], v.wizard.overlays[idx-1] = v.wizard.overlays[idx-1], v.wizard.overlays[idx]
					v.refreshLayers()
				}
			})
			if idx == 0 {
				btnUp.Disable()
			}

			btnDown = widget.NewButtonWithIcon("", theme.MoveDownIcon(), func() {
				if idx < len(v.wizard.overlays)-1 {
					v.wizard.overlays[idx], v.wizard.overlays[idx+1] = v.wizard.overlays[idx+1], v.wizard.overlays[idx]
					v.refreshLayers()
				}
			})
			if idx == len(v.wizard.overlays)-1 {
				btnDown.Disable()
			}

			btnDel := widget.NewButtonWithIcon("", theme.DeleteIcon(), func() {
				v.wizard.overlays = append(v.wizard.overlays[:idx], v.wizard.overlays[idx+1:]...)
				v.refreshLayers()
			})

			actions := container.NewHBox(btnUp, btnDown, btnDel)

			row := container.NewBorder(
				nil, nil,
				nil,
				actions,
				container.NewVBox(lbl, subLbl),
			)

			v.layersList.Add(row)
			if l.WarningMessage != "" {
				warnLbl := widget.NewLabelWithStyle("   └ "+l.WarningMessage, fyne.TextAlignLeading, fyne.TextStyle{Italic: true})
				v.layersList.Add(warnLbl)
			}
			v.layersList.Add(widget.NewSeparator())
		}
	}
	v.layersCard.Refresh()
	v.validateBaseROM(v.wizard.config.BaseDumpPath)
}

func (v *StepRomsView) Container() fyne.CanvasObject {
	return v.container
}
