# Debian/Ubuntu-verpakking

Deze map bevat de scripts voor het zelfstandige `.deb`-pakket `daisylinux` (x86_64).
Het releasepakket staat in `dist/DaisyLinux-0.2.0-amd64.deb` en wordt samen met de
AppImage als GitHub-release gepubliceerd.

## Installeren

```bash
sudo apt install ./DaisyLinux-0.2.0-amd64.deb
daisyplayer
```

`apt` lost de pakketafhankelijkheden automatisch op. Bij een losse `dpkg -i` volgt
`sudo apt-get -f install` om ontbrekende afhankelijkheden alsnog te installeren.
Verwijderen kan met `sudo apt remove daisylinux`; de bibliotheek en instellingen in
`~/.local/share/DaisyLinux` en `~/.cache/DaisyLinux` blijven daarbij staan.

Het pakket is gebouwd en getest voor **Debian 12 (bookworm), Debian 13 (trixie),
Ubuntu 22.04, Ubuntu 24.04 en Ubuntu 26.04** op x86_64. De runtime vraagt minstens
glibc 2.35 (Ubuntu 22.04) en libstdc++ 6 uit GCC 12; oudere distributies zoals Debian 11
worden niet ondersteund.

## Inhoud van het pakket

| Pad | Inhoud |
|---|---|
| `/usr/bin/daisyplayer` | relatieve symlink naar `/usr/lib/daisylinux/daisyplayer-launcher` |
| `/usr/lib/daisylinux/daisyplayer-launcher` | zet `LD_LIBRARY_PATH`, `QT_PLUGIN_PATH`, `QT_QPA_PLATFORM_PLUGIN_PATH` en de WebEngine-paden en start `bin/daisyplayer` |
| `/usr/lib/daisylinux/bin/daisyplayer` | de applicatie |
| `/usr/lib/daisylinux/lib/` | Qt 6.8.3, FFmpeg 7.1.1, libarchive 3.8.5 en hun niet-systeemafhankelijkheden |
| `/usr/lib/daisylinux/libexec/QtWebEngineProcess` | Chromium/WebEngine-hulpprogramma |
| `/usr/lib/daisylinux/plugins/` | Qt-platformplugins (X11, Wayland, offscreen, minimal), xcb- en Wayland-integraties, afbeeldingsformaten, SQLite, FFmpeg-multimedia en TLS |
| `/usr/lib/daisylinux/resources/`, `translations/` | WebEngine-resources en -locales |
| `/usr/share/applications/daisyplayer.desktop` | desktopbestand, `Exec=daisyplayer %F` |
| `/usr/share/icons/hicolor/` | `daisyplayer.svg` en `daisyplayer.png` (256×256) |
| `/usr/share/doc/daisylinux/` | README, gebruikershandleiding, copyright en changelog |

De launcher leidt de runtime-map af van zijn eigen locatie. Daardoor werkt dezelfde
symlink ook in een uitgepakt pakket (`dpkg-deb -x`) of in een bouwboom.

### Wat is gebundeld en wat komt van het systeem?

De runtime wordt gebouwd in **Ubuntu 22.04** (glibc 2.35, GCC 11/12) met:

- de officiële **Qt 6.8.3**-binaries voor Linux x86_64 (gebouwd tegen glibc 2.28), inclusief
  Qt WebEngine, Qt Multimedia, Qt SVG, QtWayland en de imageformats;
- **FFmpeg 7.1.1**, zelf gebouwd als gedeelde LGPL-bibliotheken met `atempo` en de
  benodigde decoders.
- **libarchive 3.8.5**, zelf gebouwd zonder libxml2/ICU (voor het veilig uitpakken van
  ZIP-bestanden).

Van het systeem komen bewust:

- **glibc** en de C++-runtime (`libstdc++6`, `libgcc-s1`);
- de **GPU-stack**: `libGL`, `libEGL`, `libGLESv2`, `libGLdispatch`, `libGLX`,
  `libOpenGL`, `libdrm`, `libgbm`, Mesa (`libgl1-mesa-dri`);
- de **Wayland-bibliotheken** (`libwayland-client0`, `libwayland-cursor0`,
  `libwayland-egl1`, `libwayland-server0`).

Daarnaast staan X11/xkbcommon, `xkb-data` en Mesa in `Depends` (voor de host-GPU-stack,
tekstinvoer en toetsenbordindeling) en is `fonts-dejavu-core` aanbevolen. De runtime
bevat zelf ook kopieën van de X11/xcb- en xkbcommon-bibliotheken en van Fontconfig,
FreeType, D-Bus, NSS, OpenSSL, ICU, PulseAudio en overige afhankelijkheden; die worden
via RPATH's en de launcher uit de bundel geladen.

Het bundelen van een oudere `libstdc++` of `libwayland-client` blijkt in de praktijk
schadelijk: de Mesa/EGL/GLX-stack van een nieuwere distributie (zoals Ubuntu 26.04) is
tegen de nieuwere systeemversies gebouwd en kan daardoor geen EGL/GLX-context meer
maken. Daarom staan deze bibliotheken in de uitsluitlijst van `stage-runtime.sh` en in
`Depends`. Alle overige bibliotheken (waaronder X11/xcb, fontconfig/freetype, D-Bus,
NSS, OpenSSL, ICU, PulseAudio, libxkbcommon en de Qt- en FFmpeg-bibliotheken) worden
meegeleverd en via RPATH (`$ORIGIN`) of `LD_LIBRARY_PATH` uit de bundel geladen.

De pakketafhankelijkheden staan in `build-deb.sh` (`DEFAULT_DEPENDS`). `fonts-dejavu-core`
staat onder `Recommends`, zodat ook een installatie zonder aanbevolen pakketten werkt
mits er systeemfonts aanwezig zijn.

## Bouwen

### 1. Vanaf nul: `build-portable-deb.sh`

```bash
packaging/deb/build-portable-deb.sh
# of:
packaging/deb/build-portable-deb.sh --output dist/DaisyLinux-0.2.0-amd64.deb
```

Dit script doet op de bouwhost het volgende:

1. Downloadt Qt 6.8.3 met `aqtinstall` naar `build/deb-cache/qt` (eenmalig, circa 1 GB)
   en FFmpeg 7.1.1 + libarchive 3.8.5 naar `build/deb-cache/downloads`. Een bestaande
   Qt-installatie kan met `QT_DIR=/pad/naar/6.8.3/gcc_64` worden hergebruikt; met `AQT`
   kan een bestaande `aqt`-binary worden aangewezen.
2. Start een tijdelijke `ubuntu:22.04`-container met de bronmap (alleen-lezen), Qt, de
   uitgepakte FFmpeg- en libarchive-bronnen en `build/deb-cache/work`.
3. Installeert in de container de pakketten uit `container-packages.txt` en draait
   `build-runtime.sh`: FFmpeg en libarchive bouwen, `daisyplayer` en de tests bouwen,
   `ctest` uitvoeren en met `stage-runtime.sh` de runtime in `work/runtime` samenstellen.
4. Roept `build-deb.sh --runtime build/deb-cache/work/runtime` aan om het `.deb`-pakket
   te maken.

Benodigd op de bouwhost: Docker, `curl`, `tar`, `xz`, `dpkg-deb` en Python 3 met
`venv`/`pip` (voor `aqtinstall`). De volledige bouw duurt enkele minuten; daarna worden
de gedownloade bronnen en FFmpeg/libarchive-builds hergebruikt. `SKIP_TESTS=1` slaat
`ctest` in de container over.

### 2. Alleen verpakken: `build-deb.sh`

```bash
packaging/deb/build-deb.sh --runtime /pad/naar/runtime
packaging/deb/build-deb.sh --runtime build/deb-cache/work/runtime \
    --output dist/DaisyLinux-0.2.0-amd64.deb
```

`build-deb.sh` verwacht een runtime met de AppDir-indeling (`usr/bin/daisyplayer`,
`usr/lib`, `usr/libexec/QtWebEngineProcess`, `usr/plugins`, `usr/resources`,
`usr/translations/qtwebengine_locales`) en alleen `dpkg-deb` op de bouwhost. Het script:

- kopieert de runtime naar `/usr/lib/daisylinux` in een tijdelijke pakketboom;
- installeert de launcher, de relatieve symlink `/usr/bin/daisyplayer`, desktopbestand,
  pictogrammen en documentatie;
- schrijft `DEBIAN/control`, `postinst`/`postrm` (voor het bijwerken van desktop- en
  pictogramcaches), `md5sums` en bouwt met `dpkg-deb --root-owner-group -Zxz`.

Opties en omgevingsvariabelen staan in `build-deb.sh --help`. De runtime moet zelf tegen
glibc ≤ 2.35 zijn gebouwd om de hierboven genoemde distributies te ondersteunen; de
host-build van de AppImage op Ubuntu 26.04 voldoet daar niet aan.

### 3. Runtime samenstellen: `build-runtime.sh` en `stage-runtime.sh`

`build-runtime.sh` draait binnen de container en regelt de builds en tests.
`stage-runtime.sh` is de eigenlijke bundelaar en kan ook los worden gebruikt:

| Variabele | Standaard | Betekenis |
|---|---|---|
| `QT_DIR` | `/opt/qt` | Qt 6.8.3-installatie |
| `FFMPEG_PREFIX` | `/work/ffmpeg-install` | gebouwde FFmpeg |
| `LIBARCHIVE_PREFIX` | `/work/libarchive-install` | gebouwde libarchive |
| `APP_BINARY` | `/work/build/daisyplayer` | gebouwde applicatie |
| `RUNTIME` | `/work/runtime` | uitvoermap |
| `PATCHELF`, `STRIP` | uit `PATH` | hulpmiddelen |

`stage-runtime.sh` kopieert de geselecteerde Qt-plugins, WebEngine-resources en -locales,
verzamelt recursief alle `ldd`-afhankelijkheden behalve de uitgesloten systeembibliotheken,
voegt de dynamisch geladen NSS-modules en OpenSSL toe, zet RPATH's met `patchelf`, strip't
de ELF-bestanden en controleert met `ldd` dat niets ontbreekt. De plugin
`wayland-graphics-integration-client/libvulkan-server.so` en de optionele
`networkinformation`-plugins worden weggelaten: de applicatie heeft ze niet nodig en ze
zouden extra hostafhankelijkheden toevoegen.

De runtime is ook de basis voor de release-AppImage:

```bash
APPIMAGETOOL=/pad/naar/appimagetool \
  packaging/appimage/build-appimage.sh \
  --runtime build/deb-cache/work/runtime \
  --output dist/DaisyLinux-0.2.0-x86_64.AppImage
```

## Geverifieerd

Op 23 december 2026 is het releasepakket als volgt getest:

- **Schone installatie** met `apt-get install /tmp/daisylinux.deb` in `debian:12-slim`,
  `debian:13-slim`, `ubuntu:22.04`, `ubuntu:24.04` en `ubuntu:26.04`; alle
  pakketafhankelijkheden werden automatisch gevonden en `daisyplayer --version` gaf
  `daisyplayer 0.2.0`.
- **Volledige GUI-testsuite tegen de geïnstalleerde runtime** in elke van deze vijf
  containers (offscreen, met `QTWEBENGINE_DISABLE_SANDBOX=1`): `test_gui` met 15/15
  testfuncties geslaagd, inclusief import, lezer, thema/donkere modus, tijdsprong,
  slaaptimer, bladwijzers, covers, dialogen en de echte WebEngine-startpagina/download.
- **Echte grafische sessie** op Ubuntu 26.04 (KDE, Wayland-sessie) en expliciet onder
  `QT_QPA_PLATFORM=xcb`: de volledige `test_gui`-suite (15/15) slaagde tegen de
  uitgepakte pakketruntime met sandbox aan; WebEngine gebruikte de host-GPU
  (`Chromium GL Backend: desktop`, `Using EGL: yes` respectievelijk `Using GLX: yes`).
- **Afhankelijkheden:** `ldd` toont geen ontbrekende bibliotheken; van buiten de bundel
  worden alleen glibc, `libstdc++`/`libgcc_s`, de GPU-stack en de Wayland-bibliotheken
  gebruikt.
- **AppImage:** de met `build-appimage.sh --runtime ...` gebouwde release-AppImage
  (circa 148 MB) is gestart via FUSE en via `--appimage-extract-and-run`; `--version`
  werkt en de Wayland-start gebruikt Wayland-EGL met GPU-versnelling.
- **Inhoud:** desktopbestand, pictogrammen, docs, `dpkg-deb --info/--contents` en de
  relatieve symlink `/usr/bin/daisyplayer` zijn gecontroleerd.

Niet handmatig geverifieerd: echte audio-uitgang via `QAudioSink` (geen audioapparaat in
de testcontainers), Orca/AT-SPI, accounts op externe bibliotheken en een grafische sessie
op Debian zelf (daar is alleen offscreen getest).

## Beperkingen

- **Alleen x86_64/amd64.** De officiële Qt-build en de geteste runtime zijn x86_64.
- **glibc ≥ 2.35.** De runtime is tegen Ubuntu 22.04 gebouwd. Debian 11 (glibc 2.31) en
  oudere Ubuntu-versies worden niet ondersteund; daarvoor moet in die distributie
  opnieuw worden gebouwd.
- **Host-GPU-stack.** OpenGL/EGL/GBM en de bijbehorende Mesa-stuurprogramma's komen van
  het systeem. Zonder werkende 3D-versnelling kan WebEngine terugvallen op software of
  weigeren; dit is niet op elke GPU/drivercombinatie getest.
- **Geen ingebouwde updates.** De `.deb` en AppImage hebben geen updatekanaal.
- **Licenties.** De applicatiebron zelf bevat geen expliciete licentietekst; de
  meegebundelde Qt-, FFmpeg-, libarchive- en systeembibliotheken hebben hun eigen
  licenties. Zie `packaging/deb/copyright` en `/usr/share/doc/daisylinux/copyright`.
