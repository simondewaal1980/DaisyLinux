# DaisyLinux — DAISY 2.02-speler voor Linux (Rust)

DaisyLinux is een toegankelijke offline DAISY 2.02-speler voor Linux. De applicatie is
in Rust geschreven: de volledige DAISY-kern, bibliotheek, audio-afspeelengine,
downloadbeheer en browserlogica staan in de crate `daisy-core` (zonder Qt-afhankelijkheid),
en de grafische interface is een Qt 6/QML-applicatie met een Rust-backend via CXX-Qt.

De uitvoerbare applicatie heet `daisyplayer`.

## Mogelijkheden

- **Alle zes DAISY 2.02-inhoudstypen:** `audioOnly`, `audioNcc`, `audioPartText`,
  `audioFullText`, `textPartAudio` en `textNcc`.
- **Tekst volgen:** gesynchroniseerde XHTML/NCC-tekst wordt getoond met markering van de
  huidige passage en automatisch meescrollen (tijdelijk uit bij handmatig scrollen).
- **Navigatie:** hoofdstukken/kopniveaus, pagina's, bijzondere onderdelen, percentage,
  tijd, bladwijzers en "verder lezen".
- **Bladwijzers:** handmatig (`B` of knop) en automatisch bij afspelen, pauzeren, stoppen,
  slaaptimer en het einde van het boek. Per boek worden maximaal 5 automatische
  bladwijzers bewaard; de oudste vervalt.
- **Weergave:** lettergrootte, regelhoogte, kolombreedte, tekst- en achtergrondkleur,
  hoog contrast en een app-breed licht/donker/systeemthema.
- **Audio:** streaming decoderen met FFmpeg (`ffmpeg`/`ffprobe`), vooruitbuffering,
  naadloze clip- en passagewissels, exact zoeken, snelheid 0,5×–3× met behoud van
  stemhoogte (`atempo`), volume, dempen, tijdsprong van 30 seconden tot 5 minuten en
  slaaptimer (na huidige passage of na 5/15/30/60/90/120 minuten).
- **Ondersteunde audio:** PCM-WAV, MP2 en MP3 (wat de FFmpeg-installatie ondersteunt).
  Sigtuna-ADPCM2 wordt gedetecteerd en met een duidelijke melding overgeslagen.
- **Import:** uitgepakte mappen, gemounte media en ZIP-bestanden (met keuzelijst bij
  meerdere boeken in één archief), via de knop, drag-and-drop, opdrachtregel en
  "Openen met". Na een geslaagde ZIP-import wordt gevraagd of het bronarchief verwijderd
  mag worden.
- **Veilige verwerking:** ZIP-slip, symlinks, dubbele entries, te veel entries, extreme
  compressieverhoudingen en uitpaklimieten worden geweigerd. XML wordt zonder externe
  resolutie gelezen; XHTML wordt gesaneerd (scripts, formulieren, frames, externe
  bronnen en gebeurtenisattributen verwijderd).
- **Bibliotheek:** SQLite-catalogus (rusqlite, bundled) met schemamigraties v1→v2→v3,
  raster- en lijstweergave, zoeken, sorteren, detailweergave en verwijderen met
  bevestiging.
- **Covers:** automatische detectie (pakket → titelpagina/NCC → ingesloten ID3 APIC),
  gegenereerde kaart als fallback, lokaal gekozen omslag met zoomen/positioneren en
  "Oorspronkelijke omslag herstellen".
- **Interne browser:** Qt WebEngine/QML met een persistent profiel voor Passend Lezen en
  de ABC Global Book Service (startpagina met centrale koppelingen), adresbalk,
  navigatie, permissieweigering, downloads met voortgang en automatische import van
  geldige DAISY 2.02-ZIP-downloads.
- **Omslag zoeken:** optionele Google Afbeeldingen-modus met privacy melding vóór de
  eerste zoekactie, contextmenu "Als omslag gebruiken" / "Bronafbeelding openen",
  downloaden en voorbeeld/bijsnijden vóór opslaan.

## Projectstructuur

```text
Cargo.toml                     Workspace (daisy-core + daisyplayer)
crates/
  daisy-core/                  Pure Rust kern zonder Qt-afhankelijkheid
    src/
      models.rs, clock.rs, natural_sort.rs
      encoding.rs, uri.rs, html_lite.rs
      ncc_parser.rs, smil_parser.rs, timeline.rs, text_index.rs
      archive.rs, package_resolver.rs, importer.rs, book_loader.rs
      planner.rs
      audio/                   decoder (FFmpeg CLI), PCM-ringbuffer, AudioOutput (cpal), fake output
      playback/                PlaybackSession (werkthread, klok, snelheid, slaaptimer)
      catalog.rs, cover_manager.rs, import_service.rs, settings.rs
      browser/                 startpagina, coverzoeker-hulpen, downloadbeheer
    tests/                     core-, security-, library-, audio- en browsertests
  daisyplayer/                 Qt 6-applicatie
    src/main.rs                start Qt/QML en verwerkt opdrachtregelargumenten
    src/backend.rs             CXX-Qt QObject-backend (state, acties, QML-koppelingen)
    qml/Main.qml, Theme.qml    toegankelijke QML-interface
scripts/                       qmake-wrapper voor lokaal uitgepakte Qt 6 SDK
packaging/                     desktopbestand, pictogram, AppImage-, deb- en Flatpak-scripts
docs/                          status, gebruikershandleiding, toegankelijkheid, platformnotities
```

De DAISY-kern (`daisy-core`) is volledig vrij van Qt en kan zelfstandig worden getest met
`cargo test -p daisy-core`. De GUI (`daisyplayer`) bouwt daarop voort via CXX-Qt en QML.

## Afhankelijkheden

- Rust 1.85 of nieuwer (getest met Rust 1.99) en Cargo
- Een C++17-compiler en CMake (nodig voor de CXX-Qt-build en gebundelde SQLite)
- Qt 6.9 of nieuwer met de ontwikkelbestanden voor `Core`, `Gui`, `Qml`, `Quick`,
  `QuickControls2` en de QML-runtime (nodig voor `WebEngineProfilePrototype`; getest met
  Qt 6.10.2). Voor de ingebouwde browser zijn de Qt WebEngine-bibliotheken en QML-module
  (`QtWebEngine`, `QtQuick.Controls`) nodig.
- `ffmpeg` en `ffprobe` in `PATH` (decoderen, trimmen, `atempo` en diagnose)
- `curl` in `PATH` voor HTTPS-downloads van omslagen (HTTP gebruikt de ingebouwde client)
- Optioneel: `fonts-dejavu-core` voor tekst op gegenereerde omslagen

Op Ubuntu/Debian:

```bash
sudo apt install build-essential cmake pkg-config \
  qt6-base-dev qt6-declarative-dev qt6-declarative-dev-tools \
  qml6-module-qtquick-controls qml6-module-qtquick-dialogs \
  qml6-module-qtquick-layouts qml6-module-qtquick-window \
  qt6-webengine-dev libqt6webenginequick6 qt6-image-formats-plugins \
  ffmpeg curl
```

De Qt-ontwikkelbestanden worden gevonden via `qmake6` in `PATH`. Wanneer Qt lokaal is
uitgepakt (zonder systeempakketten) kan `DAISY_QT_ROOT` naar die map wijzen, of een Qt 6-
SDK in `~/.local/daisylinux-root` staan; `scripts/qmake-wrapper.sh` en `build.rs` gebruiken
die dan automatisch. De QML-importpaden worden bij het starten aangevuld: een bestaande
`QML_IMPORT_PATH` van de launcher/AppImage (de gebundelde QML-modules) blijft voorop
staan, met de lokale Qt-map en de systeem-QML-modules (`/usr/lib/x86_64-linux-gnu/qt6/qml`)
als fallback.

## Bouwen

```bash
cargo build --release --workspace
# uitvoerbaar bestand:
./target/release/daisyplayer
# of met paden om te importeren (mappen of ZIP-bestanden):
./target/release/daisyplayer /pad/naar/boek /pad/naar/archief.zip
```

Voor ontwikkeling:

```bash
cargo build --workspace
./target/debug/daisyplayer
```

## Tests

```bash
cargo test --workspace
```

De testreeksen (56 testfuncties) draaien zonder netwerk (behalve een lokale HTTP-testserver
op `127.0.0.1`), zonder echte audiohardware (via `FakeAudioOutput`) en zonder display:

| Testreeks | Inhoud |
|---|---|
| `core_tests` (16) | klokparser, natuurlijke sortering, encoderingen, URI-resolutie, NCC/SMIL-parsers, alle zes inhoudstypen, tijdlijnvolgorde, tekstindex/sanitering, rich-text lezerweergave met koppelingen, import-staging en multi-boekkeuze |
| `security_tests` (8) | ZIP-slip, symlinks, dubbele entries, limieten, zipbom, XXE, XHTML-sanitering, padescapes, afbeeldingsvalidatie, downloadbestandsnamen |
| `library_tests` (10) | SQLite CRUD, migraties v1→v2→v3, handmatige/automatische bladwijzers, instellingen/thema, coverprioriteit (incl. ID3 APIC), atomaire import, deduplicatie, codec-diagnostiek, verwijderen |
| `audio_tests` (15) | FFmpeg-decoder (WAV/MP2/MP3, trimmen, snelheid/`atempo`), FakeAudioOutput, PCM-ringbuffer, afspeelklok, pauzeren, zoeken, relatieve tijdsprong, clipwissels, snelheid, slaaptimers, afspeelgebeurtenissen, apparaatverlies, klokcorrecties |
| `browser_tests` (7) | startpagina/links, coverzoeker-hulpen, lokale HTTP-server, download/import, content-detectie, coverdownloads, annuleren, foutpaden, WebEngine-staging, staging-opruiming |

### GUI-rooktest

De QML-interface kan headless worden gecontroleerd:

```bash
QT_QPA_PLATFORM=offscreen QTWEBENGINE_CHROMIUM_FLAGS="--no-sandbox --disable-gpu" \
  DAISY_SMOKE_TEST=1 DAISY_DATA_DIR=/tmp/daisy-smoke \
  ./target/release/daisyplayer /pad/naar/synthetisch-boek.zip
```

De rooktest importeert het boek, opent en speelt het af en drukt de status, bibliotheek,
lezersmetadata, afspeelstatus en bladwijzers op de console af waarna de applicatie afsluit.

## Starten en bediening

```bash
./target/release/daisyplayer
./target/release/daisyplayer /pad/naar/boek /pad/naar/archief.zip
```

De applicatie heeft drie secties: **Bibliotheek**, **Lezer** en **Online bibliotheek**
(`Ctrl+1`, `Ctrl+2`, `Ctrl+3`). De menubalk biedt **Bestand → Importeer...**,
**Weergave → Thema** (systeem/licht/donker) en **Help → Sneltoetsen** (`F1`) en
**Over DaisyLinux**. De gebruikershandleiding staat in
[`docs/gebruikershandleiding.md`](docs/gebruikershandleiding.md).

### Sneltoetsen in de lezer

| Sneltoets | Actie |
|---|---|
| Spatie | Afspelen / pauzeren |
| Pijlen links/rechts (en omlaag/omhoog) | Vorige / volgende passage |
| PageUp / PageDown | Vorige / volgende kop |
| Ctrl+PageUp / Ctrl+PageDown | Vorige / volgende pagina |
| Shift+PageUp / Shift+PageDown | Kop van hetzelfde of hoger niveau |
| Alt+Pijl links / Alt+Pijl rechts | Tijdsprong terug / vooruit |
| B | Handmatige bladwijzer toevoegen |
| F | Tekst volgen aan/uit |
| `[` en `]` | Snelheid verlagen / verhogen |
| M | Dempen aan/uit |
| Escape | Terug naar de bibliotheek |
| F1 | Sneltoetsenoverzicht |

## Omgevingsvariabelen

- `DAISY_QT_ROOT` — pad naar een lokaal uitgepakte Qt 6-ontwikkelomgeving
- `DAISY_DATA_DIR` — geïsoleerde data-/cachemap voor tests of rooktests
- `DAISY_SMOKE_TEST=1` — headless rooktest die na korte tijd afsluit
- `DAISY_QT_QML_DIR` — compileertijdpad naar de Qt QML-modules (automatisch gezet door
  `build.rs` wanneer een lokale Qt-SDK wordt gebruikt)

## Beperkingen en verschillen met de C++-versie

- De C++20/Qt Widgets-broncode en CMake-build zijn vervangen door Rust (workspace met
  `daisy-core` en `daisyplayer`). De oude C++-tests zijn geport naar Rust-integratietests.
- De lezer rendert gesaniteerde boektekst als veilige rich-text HTML met koppen, nadruk,
  markering van de huidige passage en aanklikbare interne en externe koppelingen;
  afbeeldingen worden in de tekstweergave overgeslagen om de tekstposities stabiel te houden.
- Audio gebruikt de FFmpeg-opdrachtregel (`ffmpeg`/`ffprobe`) in plaats van de FFmpeg-
  bibliotheken; HTTPS-omslagdownloads gebruiken `curl`.
- De GUI is geheel in QML herbouwd met CXX-Qt; de C++ Qt Widgets-tests zijn niet 1-op-1
  overgezet, maar de backend en de kern worden door de 56 kerntests gedekt en de QML-
  interface is met de headless rooktest gecontroleerd.
- De verpakkingsscripts bouwen met Cargo; de draagbare `.deb`-runtime en AppImage gebruiken
  officiële Qt 6.10.2-bibliotheken en bundelen de benodigde QML-modules. `ffmpeg`/`ffprobe`
  en `curl` worden als systeemhulpprogramma's gebruikt (voor het `.deb`-pakket als
  pakketafhankelijkheid). Zie `packaging/*/README.md`.
