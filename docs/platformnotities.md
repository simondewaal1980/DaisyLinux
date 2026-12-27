# Platformnotities — DaisyLinux in Rust

## Qt 6 en CXX-Qt

- De applicatie gebruikt Qt 6 via `cxx-qt`/`cxx-qt-lib` en QML (`QtQuick`, `QtQuick.Controls`,
  `QtQuick.Layouts`, `QtQuick.Dialogs`, `QtWebEngine`).
- `build.rs` gebruikt `qmake6` uit `PATH`, of een lokale Qt 6-SDK via `DAISY_QT_ROOT` /
  `~/.local/daisylinux-root` (zie `scripts/qmake-wrapper.sh`). De wrapper herstelt `HOME`
  en `PATH` wanneer CXX-Qt's Qt-detectie `qmake` met een lege omgeving aanroept.
- Bij het starten behoudt `main.rs` een bestaande `QML_IMPORT_PATH` (uit de launcher of
  AppRun, dus de gebundelde QML-modules), vult die aan met de lokale Qt QML-map (indien
  aanwezig) en `/usr/lib/x86_64-linux-gnu/qt6/qml`, en configureert
  `QQuickStyle::set_style("Fusion")` na het aanmaken van `QGuiApplication`. Dit voorkomt
  dat een gebundelde runtime systeem-QML-modules van een andere Qt-versie laadt en dat een
  KDE-platformthema een onverenigbare QML-stijl (bijv. een verouderde Breeze/Kirigami-stijl)
  selecteert.
- De applicatie gebruikt een `WebEngineProfilePrototype` met `storageName: "daisyplayer"`
  voor een persistent browserprofiel. Permissieverzoeken worden geweigerd.

## Audio

- `FfmpegDecoder` start `ffmpeg` als subproces met `-ss`, `-t`, `-i`, optioneel
  `-af atempo=<snelheid>` en `-f s16le -ac 2 -ar 44100 pipe:1`; audio wordt in stereo
  s16le gelezen en getrimd. `ffprobe` wordt gebruikt voor `probe`/`checkPlayable` en
  als fallback na snelle WAV/MPEG-headercontrole.
- `CpalAudioOutput` gebruikt `cpal` voor echte audio-uitgang; `FakeAudioOutput` is de
  deterministische testuitgang. De afspeelklok telt daadwerkelijk afgespeelde frames en
  corrigeert onmogelijke of teruglopende backendklokken.

## Opslag en archieven

- SQLite via `rusqlite` (bundled), databaseschema v3 met dezelfde tabellen en migraties
  als voorheen (`books`, `progress`, `bookmarks`).
- ZIP via de `zip`-crate met een aanvullende centrale-directory-scan voor dubbele entries
  (de crate zelf dedupliceert namen bij het inlezen). Symlinks/hardlinks, `..`, absolute
  paden, drive-letters, limieten en compressieratio's worden geweigerd.
- Covers via de `image`-crate (PNG/JPEG/WebP); PNG-hercodering strip metadata; ID3 APIC-
  omslagen worden met `ffmpeg` uit het audiobestand geëxtraheerd.

## Browser en downloads

- De QML-browser gebruikt `WebEngineView` met een apart profiel en de lokale startpagina.
- Downloads via `DownloadManager`: HTTP met een eigen client (inclusief redirects),
  HTTPS via `curl`; downloads van WebEngine worden via staging/registratie in hetzelfde
  beheer opgenomen. Niet-DAISY-bestanden worden met een duidelijke melding als gewoon
  bestand bewaard; geldige DAISY 2.02-ZIP's worden automatisch geïmporteerd.
