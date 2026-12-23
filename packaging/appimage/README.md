# AppImage-verpakking

`build-appimage.sh` bouwt een zelfstandige x86_64-AppImage van DaisyLinux. De
AppImage bevat de applicatie, de gebruikte Qt 6-bibliotheken en -plugins, FFmpeg,
libarchive, QtWebEngineProcess met resources/locales en de benodigde NSS-modules.
De AppImage heeft geen installatierechten nodig en laat `~/.local/share/DaisyLinux`
en `~/.cache/DaisyLinux` ongemoeid bij het starten zelf.

Het kant-en-klare resultaat staat in `dist/`:

```bash
chmod +x dist/DaisyLinux-0.1.0-x86_64.AppImage
./dist/DaisyLinux-0.1.0-x86_64.AppImage
./dist/DaisyLinux-0.1.0-x86_64.AppImage /pad/naar/boek.zip
```

Kan de omgeving geen FUSE-mount maken, bijvoorbeeld in een container, gebruik dan:

```bash
./dist/DaisyLinux-0.1.0-x86_64.AppImage --appimage-extract-and-run
# of:
APPIMAGE_EXTRACT_AND_RUN=1 ./dist/DaisyLinux-0.1.0-x86_64.AppImage
```

## Zelf bouwen

Benodigd naast de gewone bouwafhankelijkheden uit de hoofd-README:

- `patchelf`
- `appimagetool` (bijvoorbeeld de continuous build van
  <https://github.com/AppImage/AppImageKit/releases/download/continuous/appimagetool-x86_64.AppImage>)
- Qt 6 met WebEngine, Wayland- en X11-platformplugins, het FFmpeg-multimediaplugin,
  het SQLite-stuurprogramma, TLS-plugins en `qtpaths6`
- optioneel `desktop-file-validate` voor eigen controles van het desktopbestand

```bash
# 1. Gewone Release-build (of gebruik een bestaande buildmap)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DDAISY_BUILD_TESTS=OFF
cmake --build build

# 2. AppImage bouwen; appimagetool en patchelf staan in PATH
packaging/appimage/build-appimage.sh

# Alleen verpakken, bestaande build gebruiken en tools expliciet aanwijzen:
PATCHELF=/pad/naar/patchelf \
APPIMAGETOOL=/pad/naar/appimagetool-x86_64.AppImage \
packaging/appimage/build-appimage.sh --no-build

# Eigen uitvoernaam:
packaging/appimage/build-appimage.sh --output dist/DaisyLinux.AppImage
```

De opties en omgevingsvariabelen staan in `build-appimage.sh --help`. De belangrijkste
zijn `--no-build`, `--build-dir`, `--output`, `APPIMAGETOOL`, `PATCHELF`, `QTPATHS`,
`QT_PLUGINS`, `QT_LIBEXECS`, `QT_RESOURCES`, `QT_TRANSLATIONS`, `VERSION` en `ARCH`.

### Wat het script doet

1. Bouwt `daisyplayer` (tenzij `--no-build` is opgegeven) en maakt een schone AppDir
   onder `build/appimage/AppDir`.
2. Kopieert de applicatie, `QtWebEngineProcess`, de benodigde Qt-plugins,
   WebEngine-resources en -locales, pictogram en desktopbestand.
3. Verzamelt recursief alle gedeelde bibliotheken uit `ldd`, met uitzondering van de
   standaard AppImage-`excludelist` (glibc, `libstdc++`, `libGL`/`libEGL`, X11/Wayland-
   basis, fontconfig/freetype, enzovoort). Die basibliotheken komen van het hostsysteem.
4. Zet met `patchelf` relatieve RPATH's (`$ORIGIN`) en controleert met `ldd` dat niets
   ontbreekt.
5. Verpakt de AppDir met `appimagetool` tot `DaisyLinux-<versie>-<arch>.AppImage`.

`AppRun` zet `LD_LIBRARY_PATH`, `QT_PLUGIN_PATH`, `QT_QPA_PLATFORM_PLUGIN_PATH`,
`QTWEBENGINEPROCESS_PATH`, `QTWEBENGINE_RESOURCES_PATH` en
`QTWEBENGINE_LOCALES_PATH` naar de mappen in de AppImage. De applicatie zelf schakelt
de Chromium-sandbox niet uit.

## Geverifieerd

De meegeleverde AppImage (`DaisyLinux-0.1.0-x86_64.AppImage`, ongeveer 224 MB) is op
23 december 2026 opnieuw gebouwd met de app-brede donkere modus (**Weergave → Thema →
Donkere modus**), de **tijdsprong van 30 seconden tot 5 minuten** (keuzelijst,
knoppen terug/vooruit, `Alt+Pijl links`/`Alt+Pijl rechts` en onthouden grootte), de
**slaaptimer met aftelling** en **handmatige en automatische bladwijzers** (automatisch
bij afspelen, pauzeren, stoppen, slaaptimer en boekuit). De AppImage is getest op
Ubuntu 26.04 x86_64 (KDE, Wayland-sessie) met Qt 6.10.2, FFmpeg 8.0.1, libarchive 3.8.5
en GCC 15.2:

- `--version` en `--help` via zowel de FUSE-mount als `--appimage-extract-and-run`;
- starten in een echte Wayland-sessie (gebruikt de meegeleverde `libqwayland.so` en
  Wayland-shellintegratie) en expliciet onder XCB (`QT_QPA_PLATFORM=xcb`);
- GUI-start en importeren van een DAISY 2.02-ZIP via de opdrachtregel;
- de interne browser: startpagina in WebEngine, rendererproces vanuit de AppImage en
  navigatie naar `https://example.com/` (TLS via de meegeleverde NSS/OpenSSL-stack);
- offscreen opstartcontrole met automatische import via de opdrachtregel; de aangemaakte
  catalogus heeft schemaversie 3 met de nieuwe `kind`-kolom voor bladwijzers;
- de volledige `test_gui`-suite (13 testfuncties, inclusief de tijdsprongtest,
  donkere-modus-test, slaaptimer-aftelling en automatische/handmatige bladwijzers) tegen
  de bibliotheken, plugins en WebEngine-resources uit de AppDir, offscreen met
  `QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu` (zoals ook in CTest); de ingesloten
  `daisyplayer` is gecontroleerd op de aanwezigheid van de nieuwe functionaliteit
  (`Tijdsprong`, `Tijdspronggrootte`, `Alt+pijl links`/`rechts`,
  `Automatische bladwijzer`, `Handmatige bladwijzer toevoegen`, slaaptimerstatus);
- geen onresolveerbare bibliotheekafhankelijkheden in de AppDir.

## Beperkingen

- **Platform:** de AppImage is x86_64 en gebouwd tegen Ubuntu 26.04. De Qt 6.10.2-
  runtimebibliotheken en enkele meegebundelde bibliotheken vragen `GLIBC_2.43`;
  gebruik daarom bij voorkeur Ubuntu 26.04 of nieuwer. Voor oudere distributies moet de
  AppImage in die distributie (of een container met een passende toolchain) opnieuw
  worden gebouwd.
- **Hostbibliotheken:** zoals bij AppImage gebruikelijk komen glibc, `libstdc++`,
  OpenGL/EGL, X11/Wayland-basis, fontconfig/freetype en audio-als-`libasound` van het
  hostsysteem. De AppImage is alleen op Ubuntu 26.04 getest, niet op andere distro's.
- **Geen ingebouwde updates:** er is geen update-informatie (`-u`) ingebed en er wordt
  geen `.zsync`-bestand gemaakt.
- **Audiohardware en externe accounts:** dezelfde grenzen als in `docs/status.md`
  gelden; in de AppImage zijn dezelfde FFmpeg- en Qt-bibliotheken getest als in de
  ontwikkelbuild.
