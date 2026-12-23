# AppImage-verpakking

`build-appimage.sh` bouwt een zelfstandige x86_64-AppImage van DaisyLinux. De
AppImage bevat de applicatie, de gebruikte Qt 6-bibliotheken en -plugins, FFmpeg,
libarchive, QtWebEngineProcess met resources/locales en de benodigde NSS-modules.
De AppImage heeft geen installatierechten nodig en laat `~/.local/share/DaisyLinux`
en `~/.cache/DaisyLinux` ongemoeid bij het starten zelf.

Er zijn twee bouwroutes:

1. **Draagbare runtime (route voor de release).** De runtime wordt gebouwd in
   Ubuntu 22.04 met de officiële Qt 6.8.3-binaries, FFmpeg 7.1.1 en libarchive 3.8.5
   (zie [`../deb/README.md`](../deb/README.md)). Daarna verpakt
   `build-appimage.sh --runtime MAP` deze runtime als AppImage. De release-Asset
   `DaisyLinux-1.0.0-x86_64.AppImage` (circa 148 MB) is zo gebouwd en gebruikt
   dezelfde runtime als het `.deb`-pakket.
2. **Hostroute (standaard).** Zonder `--runtime` bouwt of hergebruikt het script
   `daisyplayer` uit de bronmap en bundelt het de Qt-installatie van de bouwhost.
   Deze route erft de glibc- en Qt-versie van de host; bijvoorbeeld op Ubuntu 26.04
   vraagt het resultaat `GLIBC_2.43`. Gebruik voor bredere distributieondersteuning
   route 1.

Het kant-en-klare resultaat staat in `dist/`:

```bash
chmod +x dist/DaisyLinux-1.0.0-x86_64.AppImage
./dist/DaisyLinux-1.0.0-x86_64.AppImage
./dist/DaisyLinux-1.0.0-x86_64.AppImage /pad/naar/boek.zip
```

Kan de omgeving geen FUSE-mount maken, bijvoorbeeld in een container, gebruik dan:

```bash
./dist/DaisyLinux-1.0.0-x86_64.AppImage --appimage-extract-and-run
# of:
APPIMAGE_EXTRACT_AND_RUN=1 ./dist/DaisyLinux-1.0.0-x86_64.AppImage
```

## Zelf bouwen

### Route 1: draagbare runtime

```bash
# Bouwt build/deb-cache/work/runtime (en het .deb) in een Ubuntu 22.04-container:
packaging/deb/build-portable-deb.sh

# Verpakt die runtime als AppImage:
APPIMAGETOOL=/pad/naar/appimagetool \
  packaging/appimage/build-appimage.sh \
  --runtime build/deb-cache/work/runtime \
  --output dist/DaisyLinux-1.0.0-x86_64.AppImage
```

Benodigd: `appimagetool` en een bestaande runtime met de AppDir-indeling
(`usr/bin/daisyplayer`, `usr/lib`, `usr/libexec/QtWebEngineProcess`, `usr/plugins`,
`usr/resources`, `usr/translations/qtwebengine_locales`). `patchelf` is niet nodig:
de runtime is al van RPATH's voorzien.

### Route 2: hostbuild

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
```

De opties en omgevingsvariabelen staan in `build-appimage.sh --help`. De belangrijkste
zijn `--no-build`, `--build-dir`, `--runtime`, `--output`, `APPIMAGETOOL`, `PATCHELF`,
`QTPATHS`, `QT_PLUGINS`, `QT_LIBEXECS`, `QT_RESOURCES`, `QT_TRANSLATIONS`, `VERSION` en
`ARCH`.

### Wat de hostroute doet

1. Bouwt `daisyplayer` (tenzij `--no-build` is opgegeven) en maakt een schone AppDir
   onder `build/appimage/AppDir`.
2. Kopieert de applicatie, `QtWebEngineProcess`, de benodigde Qt-plugins,
   WebEngine-resources en -locales, pictogram en desktopbestand.
3. Verzamelt recursief alle gedeelde bibliotheken uit `ldd`, met uitzondering van de
   standaard AppImage-`excludelist` (glibc, `libstdc++`, `libGL`/`libEGL`, X11/Wayland-
   basis, fontconfig/freetype, enzovoort). Die basisbibliotheken komen van het hostsysteem.
4. Zet met `patchelf` relatieve RPATH's (`$ORIGIN`) en controleert met `ldd` dat niets
   ontbreekt.
5. Verpakt de AppDir met `appimagetool` tot `DaisyLinux-<versie>-<arch>.AppImage`.

Bij `--runtime` slaat het script de stappen 1, 3 en 4 over: de runtime wordt ongewijzigd
in de AppDir geplaatst en met `AppRun`, desktopbestand en pictogrammen verpakt.

`AppRun` zet `LD_LIBRARY_PATH`, `QT_PLUGIN_PATH`, `QT_QPA_PLATFORM_PLUGIN_PATH`,
`QTWEBENGINEPROCESS_PATH`, `QTWEBENGINE_RESOURCES_PATH` en
`QTWEBENGINE_LOCALES_PATH` naar de mappen in de AppImage en start daarna
`usr/bin/daisyplayer`. De applicatie zelf schakelt de Chromium-sandbox niet uit.

## Geverifieerd

De release-AppImage (`DaisyLinux-1.0.0-x86_64.AppImage`, circa 148 MB) is op
23 december 2026 gebouwd met `build-appimage.sh --runtime` uit de draagbare runtime
(Qt 6.8.3, FFmpeg 7.1.1, libarchive 3.8.5, gebouwd op Ubuntu 22.04) en getest op
Ubuntu 26.04 x86_64 (KDE, Wayland-sessie):

- `--version` en `--help` via zowel de FUSE-mount als `--appimage-extract-and-run`;
- starten in de echte Wayland-sessie: gebruikt de meegeleverde Wayland-plugin en
  Wayland-EGL met GPU-versnelling (`Chromium GL Backend: desktop`, `Using EGL: yes`);
- starten onder XCB (`QT_QPA_PLATFORM=xcb`) met GLX (`Using GLX: yes`);
- de volledige `test_gui`-suite (15 testfuncties, inclusief donkere modus, tijdsprong,
  slaaptimer, automatische/handmatige bladwijzers, covers, dialogen en de echte
  WebEngine-startpagina en download) tegen dezelfde runtime: geslaagd in de echte
  Wayland-sessie, onder XCB en offscreen;
- dezelfde runtime is als `.deb` geïnstalleerd en getest in schone Debian 12/13- en
  Ubuntu 22.04/24.04/26.04-containers (zie [`../deb/README.md`](../deb/README.md));
- geen onresolveerbare bibliotheekafhankelijkheden in de runtime.

## Beperkingen

- **Platform:** uitsluitend x86_64. De release-AppImage is gebouwd tegen glibc 2.35 en
  werkt daardoor op Debian 12/13 en Ubuntu 22.04/24.04/26.04. Voor distributies met een
  oudere glibc moet in die distributie (of een container met een passende toolchain)
  opnieuw worden gebouwd.
- **Hostbibliotheken:** zoals bij AppImage gebruikelijk komen glibc, `libstdc++`,
  `libgcc_s`, OpenGL/EGL/GBM en Mesa, en de Wayland-bibliotheken van het hostsysteem.
  De GPU-stack moet op de host werken; dit is getest op Ubuntu 26.04, niet op iedere
  GPU/drivercombinatie of desktopomgeving.
- **Hostroute:** de standaardroute zonder `--runtime` gebruikt de Qt- en glibc-versie
  van de bouwhost; het resultaat is dan alleen bruikbaar op systemen met een minstens
  even nieuwe glibc.
- **Geen ingebouwde updates:** er is geen update-informatie (`-u`) ingebed en er wordt
  geen `.zsync`-bestand gemaakt.
- **Audiohardware en externe accounts:** dezelfde grenzen als in `docs/status.md`
  gelden; in de AppImage zijn dezelfde FFmpeg- en Qt-bibliotheken getest als in de
  ontwikkelbuild.
