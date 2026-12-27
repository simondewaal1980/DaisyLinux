> **Rust-versie:** sinds de omzetting naar Rust bouwt het project met
> `cargo build --release --bin daisyplayer` (uitvoer: `target/release/daisyplayer`).
> De onderstaande scripts gebruiken Cargo in plaats van CMake en bundelen Qt QML-modules.
> De draagbare runtime en Flatpak vereisen daarnaast een Rust-toolchain en de
> hulpprogramma's `ffmpeg`, `ffprobe` en `curl`.

# Debian/Ubuntu-verpakking

Deze map bevat de scripts voor het zelfstandige `.deb`-pakket `daisylinux` (x86_64).
Het releasepakket staat in `dist/DaisyLinux-1.0.0-amd64.deb` en wordt samen met de
AppImage als GitHub-release gepubliceerd.

## Installeren

```bash
sudo apt install ./DaisyLinux-1.0.0-amd64.deb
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
| `/usr/lib/daisylinux/daisyplayer-launcher` | zet `LD_LIBRARY_PATH`, `QT_PLUGIN_PATH`, `QT_QPA_PLATFORM_PLUGIN_PATH`, `QML_IMPORT_PATH` en de WebEngine-paden en start `bin/daisyplayer` |
| `/usr/lib/daisylinux/bin/daisyplayer` | de Rust/Qt 6 QML-applicatie |
| `/usr/lib/daisylinux/lib/` | Qt 6.10.2 en overige niet-systeemafhankelijkheden (waaronder NSS, OpenSSL, ICU, fontconfig, FreeType en de Qt-afhankelijke runtimebibliotheken) |
| `/usr/lib/daisylinux/qml/` | Qt QML-modules (QtQuick, Controls, Layouts, Dialogs, WebEngine en benodigde afhankelijkheden) |
| `/usr/lib/daisylinux/libexec/QtWebEngineProcess` | Chromium/WebEngine-hulpprogramma |
| `/usr/lib/daisylinux/plugins/` | Qt-platformplugins (X11, Wayland, offscreen, minimal), xcb- en Wayland-integraties, afbeeldingsformaten, SQLite, multimedia en TLS |
| `/usr/lib/daisylinux/resources/`, `translations/` | WebEngine-resources en -locales |
| `/usr/share/applications/daisyplayer.desktop` | desktopbestand, `Exec=daisyplayer %F` |
| `/usr/share/icons/hicolor/` | `daisyplayer.svg` en `daisyplayer.png` (256×256) |
| `/usr/share/doc/daisylinux/` | README, gebruikershandleiding, copyright en changelog |

De launcher leidt de runtime-map af van zijn eigen locatie. Daardoor werkt dezelfde
symlink ook in een uitgepakt pakket (`dpkg-deb -x`) of in een bouwboom.

### Wat is gebundeld en wat komt van het systeem?

De runtime wordt gebouwd in **Ubuntu 22.04** (glibc 2.35, GCC 11/12) met:

- de officiële **Qt 6.10.2**-binaries voor Linux x86_64 (gebouwd tegen glibc 2.34), inclusief
  Qt WebEngine, Qt SVG, QtWayland, de imageformats en de benodigde QML-modules;
- de Rust-applicatie `daisyplayer`, gebouwd met een vaste officiële Rust-toolchain.

De Rust-versie gebruikt de systeemprogramma's `ffmpeg`/`ffprobe` voor audio en `curl`
voor HTTPS-downloads. Deze staan daarom in `Depends`; de vroegere gebundelde
FFmpeg- en libarchive-bibliotheken zijn niet meer nodig (ZIP-verwerking gebeurt in Rust).

Van het systeem komen bewust:

- **glibc** en de C++-runtime (`libstdc++6`, `libgcc-s1`);
- de **GPU-stack**: `libGL`, `libEGL`, `libGLESv2`, `libGLdispatch`, `libGLX`,
  `libOpenGL`, `libdrm`, `libgbm`, Mesa (`libgl1-mesa-dri`);
- de **Wayland-bibliotheken** (`libwayland-client0`, `libwayland-cursor0`,
  `libwayland-egl1`, `libwayland-server0`).

Daarnaast staan X11/xkbcommon, `xkb-data`, Mesa, `libasound2`, `ffmpeg` en `curl` in
`Depends` (voor de host-GPU-stack, tekstinvoer, toetsenbordindeling, audio-uitgang en
externe hulpprogramma's) en is `fonts-dejavu-core` aanbevolen. De runtime bevat zelf ook
kopieën van de X11/xcb- en xkbcommon-bibliotheken en van Fontconfig, FreeType, D-Bus, NSS,
OpenSSL, ICU en overige afhankelijkheden; die worden via RPATH's en de launcher uit de
bundel geladen. `libasound` (ALSA) komt bewust van het systeem, omdat ALSA dynamisch
hostplugins zoals `libasound_module_pcm_pipewire.so` laadt die bij de systeemversie horen.

Het bundelen van een oudere `libstdc++` of `libwayland-client` blijkt in de praktijk
schadelijk: de Mesa/EGL/GLX-stack van een nieuwere distributie (zoals Ubuntu 26.04) is
tegen de nieuwere systeemversies gebouwd en kan daardoor geen EGL/GLX-context meer
maken. Daarom staan deze bibliotheken in de uitsluitlijst van `stage-runtime.sh` en in
`Depends`. Alle overige bibliotheken (waaronder X11/xcb, fontconfig/freetype, D-Bus,
NSS, OpenSSL, ICU, libxkbcommon en de Qt- en QML-bibliotheken) worden meegeleverd en
via RPATH (`$ORIGIN`) of `LD_LIBRARY_PATH` uit de bundel geladen.

De pakketafhankelijkheden staan in `build-deb.sh` (`DEFAULT_DEPENDS`). `fonts-dejavu-core`
staat onder `Recommends`, zodat ook een installatie zonder aanbevolen pakketten werkt
mits er systeemfonts aanwezig zijn.

## Bouwen

### 1. Vanaf nul: `build-portable-deb.sh`

```bash
packaging/deb/build-portable-deb.sh
# of:
packaging/deb/build-portable-deb.sh --output dist/DaisyLinux-1.0.0-amd64.deb
```

Dit script doet op de bouwhost het volgende:

1. Downloadt Qt 6.10.2 met `aqtinstall` naar `build/deb-cache/qt` (eenmalig, circa 1 GB)
   en de officiële Rust-toolchain (standaard 1.99.1) naar `build/deb-cache/rust`. Een
   bestaande Qt-installatie kan met `QT_DIR=/pad/naar/6.10.2/gcc_64` worden hergebruikt;
   met `AQT` kan een bestaande `aqt`-binary worden aangewezen en met `RUST_TOOLCHAIN` /
   `RUST_DIST_URL` een andere Rust-toolchain.
2. Start een tijdelijke `ubuntu:22.04`-container met de bronmap (alleen-lezen), Qt, de
   Rust-toolchain en `build/deb-cache/work`.
3. Installeert in de container de pakketten uit `container-packages.txt` en draait
   `build-runtime.sh`: `daisyplayer` en de tests bouwen met Cargo (`cargo build` en
   `cargo test --workspace --locked`) en met `stage-runtime.sh` de runtime in
   `work/runtime` samenstellen.
4. Roept `build-deb.sh --runtime build/deb-cache/work/runtime` aan om het `.deb`-pakket
   te maken.

Benodigd op de bouwhost: Docker, `curl`, `tar`, `xz`, `dpkg-deb` en Python 3 met
`venv`/`pip` (voor `aqtinstall`). De volledige bouw duurt enkele minuten; daarna worden
Qt, de Rust-toolchain, de Cargo-cache en de runtime hergebruikt. `SKIP_TESTS=1` slaat
`cargo test` in de container over.

### 2. Alleen verpakken: `build-deb.sh`

```bash
packaging/deb/build-deb.sh --runtime /pad/naar/runtime
packaging/deb/build-deb.sh --runtime build/deb-cache/work/runtime \
    --output dist/DaisyLinux-1.0.0-amd64.deb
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
| `QT_DIR` | `/opt/qt` | Qt 6.10.2-installatie |
| `APP_BINARY` | `/work/target/release/daisyplayer` | gebouwde applicatie (build-runtime.sh geeft `/work/build/release/daisyplayer` mee) |
| `RUNTIME` | `/work/runtime` | uitvoermap |
| `PATCHELF`, `STRIP` | uit `PATH` | hulpmiddelen |

`stage-runtime.sh` kopieert de geselecteerde Qt-plugins, QML-modules, WebEngine-resources
en -locales, verzamelt recursief alle `ldd`-afhankelijkheden behalve de uitgesloten
systeembibliotheken, voegt de dynamisch geladen NSS-modules en OpenSSL toe, zet RPATH's
met `patchelf` (inclusief de QML-plugins), strip't de ELF-bestanden en controleert met
`ldd` dat niets ontbreekt. De plugin
`wayland-graphics-integration-client/libvulkan-server.so` en de optionele
`networkinformation`-plugins worden weggelaten: de applicatie heeft ze niet nodig en ze
zouden extra hostafhankelijkheden toevoegen.

De runtime is ook de basis voor de release-AppImage:

```bash
APPIMAGETOOL=/pad/naar/appimagetool \
  packaging/appimage/build-appimage.sh \
  --runtime build/deb-cache/work/runtime \
  --output dist/DaisyLinux-1.0.0-x86_64.AppImage
```

## Geverifieerd

Op 27 december 2026 is de Rust-versie (inclusief herstel van het openen van boeken
met bewaarde voortgang, de keuzelijst van de afspeelsnelheid en de eerdere
omslagzoeker- en QML-verbeteringen, pakketversie 1.0.0-6) als volgt gebouwd en
getest:

- **Build en tests:** de release-build in de Ubuntu 22.04-container met Qt 6.10.2 en
  Rust 1.99.1 slaagde; `cargo test --workspace --locked` slaagde met alle 56 testfuncties
  (16 core, 8 security, 10 library, 15 audio, 7 browser). De runtime is 417 MB
  geïnstalleerd; het `.deb`-pakket is circa 111 MB.
- **Afhankelijkheden:** `ldd` rapporteert geen ontbrekende bibliotheken; glibc 2.35 is de
  hoogste vereiste glibc-versie en Qt 6.10.2 vraagt maximaal glibc 2.34. `libasound` wordt
  bewust van het systeem gebruikt zodat ALSA-hostplugins (PipeWire/PulseAudio) werken.
- **`.deb`-rooktest:** de uitgepakte runtime gaf `daisyplayer 1.0.0` en doorliep de
  headless GUI-rooktest (offscreen, import van een DAISY 2.02-ZIP, openen, afspelen tot
  het einde, automatische bladwijzers, lezermetadata, WebEngine en `ffmpeg`/
  `ffprobe`-detectie) met `rc=0` en zonder QML-fouten.
- **Schone installatie:** met `apt-get install /pkg.deb` in `debian:12-slim` en
  `ubuntu:22.04` werden alle pakketafhankelijkheden automatisch gevonden en slaagden
  `daisyplayer --version` (`1.0.0`) en dezelfde headless rooktest met `rc=0` (zonder
  geluidskaart in de container, dus de verwachte ALSA-meldingen over kaart 0).
- **AppImage:** gebouwd met `build-appimage.sh --runtime ...` (circa 144 MB); `--version`
  en `--help` werken direct en via `--appimage-extract-and-run`; dezelfde headless
  GUI-rooktest slaagde met `rc=0`.
- **Inhoud:** desktopbestand, pictogrammen, docs, QML-modules, `dpkg-deb --info`,
  `--contents` en de relatieve symlink `/usr/bin/daisyplayer` zijn gecontroleerd.
- **Hostinstallatie:** het `.deb`-pakket 1.0.0-6 is op Ubuntu 26.04 geïnstalleerd als
  upgrade vanaf 1.0.0-5; zowel de geïnstalleerde launcher als de uitgepakte runtime
  doorliepen de headless rooktest met `rc=0`.

Niet handmatig geverifieerd: echte schermlezer/Orca, accounts op externe bibliotheken,
interactieve login/captcha-afhandeling in de browser en de volledige grafische
Wayland/XCB-sessie met de nieuwe Qt 6.10.2-runtime.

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
  meegebundelde Qt/QML-runtime en overige bibliotheken hebben hun eigen licenties.
  `ffmpeg`, `ffprobe` en `curl` komen uit de pakketbronnen van de distributie. Zie
  `packaging/deb/copyright` en `/usr/share/doc/daisylinux/copyright`.
