# Uitvoeringsstatus DaisyLinux (Rust)

Datum: 27 december 2026.

## Omzetting naar Rust

Het project is omgezet van C++20/CMake/Qt Widgets naar een Rust-workspace:

- **`crates/daisy-core`** — pure Rust kern: modellen, klokparser, natuurlijke sortering,
  tekstcoderingdetectie, URI-resolutie, HTML-tokenizer/sanitering, NCC- en SMIL-parsers,
  tijdlijn, tekstindex, veilige ZIP-extractie, pakketresolver, staging/importer,
  boeklader, planner, audio-decoder (FFmpeg CLI), PCM-ringbuffer, `AudioOutput`-trait,
  cpal-uitgang, `FakeAudioOutput`, `PlaybackSession`, SQLite-catalogus met migraties,
  coverbeheer, importservice, instellingen, startpagina, coverzoeker-hulpen en
  downloadbeheer.
- **`crates/daisyplayer`** — Qt 6/QML-applicatie met een Rust-backend via CXX-Qt
  (`backend.rs`, `Main.qml`, `Theme.qml`). De QML-interface biedt de bibliotheek, lezer
  met navigatieboom/bladwijzers/transportbalk/slaaptimer/lezersthema, en de interne
  WebEngine-browser met startpagina, downloadbeheer en omslag zoeken.
- De oude C++-broncode (`src/`, `tests/` C++), `CMakeLists.txt` en de CMake-build zijn
  verwijderd; de packaging-scripts bouwen nu met Cargo.

## Geverifieerd

- **Build:** `cargo build --workspace` (debug) en `cargo build --release --workspace`
  slagen; `target/release/daisyplayer` is circa 11 MB.
- **Tests:** `cargo test --workspace` — alle 56 testfuncties slagen:
  - `core_tests`: 16
  - `security_tests`: 8
  - `library_tests`: 10
  - `audio_tests`: 15
  - `browser_tests`: 7
- **GUI-rooktest:** met `QT_QPA_PLATFORM=offscreen`, `DAISY_SMOKE_TEST=1` en een
  synthetisch DAISY 2.02-ZIP-bestand zijn import, openen, afspelen tot het einde,
  automatische bladwijzers, lezermetadata en QML-bindingen gecontroleerd zonder QML-
  fouten. De WebEngine-startpagina en het benodigde `QtWebEngineProcess`-pad zijn
  geladen in de offscreen-sessie.
- **CXX-Qt/QML:** de QML-module `org.daisylinux` compileert en laadt; de Fusion-stijl
  wordt na applicatie-initialisatie expliciet gezet zodat een platformthema geen
  onverenigbare QML-stijl kan kiezen.

## Omgeving en toolchain

| Onderdeel | Bevinding |
|---|---|
| Besturingssysteem | Linux x86_64 (Ubuntu 26.04-host) |
| Rust | rustc 1.99.1, cargo 1.99.1 |
| Qt | 6.10.2 (lokaal uitgepakte ontwikkel-SDK via `~/.local/daisylinux-root`; systeem-QML-modules voor Controls/WebEngine) |
| FFmpeg | 8.0.1 (`ffmpeg`/`ffprobe` in `PATH`) |
| SQLite | rusqlite 0.37 met bundled SQLite |
| Overig | `curl` 8.18.0 voor HTTPS-omslagdownloads; `image` 0.25, `zip` 2.6, `roxmltree` 0.20, `cpal` 0.18 |

## Beperkingen / niet geverifieerd

- **Echte audiohardware:** de afspeelengine en klok zijn deterministisch getest met
  `FakeAudioOutput` en `SyntheticDecoder`; de cpal-uitgang compileert en is
  geïmplementeerd, maar niet op echte luidsprekers beluisterd in deze headless omgeving.
- **Schermlezer/Orca/AT-SPI:** de QML-interface zet toegankelijke namen en rollen, maar
  een handmatige Orca-controle in een grafische sessie is niet uitgevoerd.
- **Echte online bibliotheken:** Passend Lezen en de ABC Global Book Service zijn niet
  met echte accounts getest; downloads en redirects zijn tegen een lokale HTTP-server
  getest. De WebEngine-browser is offscreen geladen; interactieve login/captcha-afhandeling
  is niet handmatig getest.
- **Omslagen zoeken in de interne browser:** het WebEngine-contextmenu wordt afgehandeld met
  `request.accepted = true`, omslagdownloads lopen via de browsersessie
  (`DownloadImageToDisk`) met een expliciet `cover`-doel, Google-thumbnails tonen de
  lage-resolutiewaarschuwing, "Bronafbeelding openen" herkent `imgurl`-links, ook
  `data:image`-thumbnails van Google Afbeeldingen worden geaccepteerd en de
  bibliotheek/detail/lezer-afbeeldingen krijgen een mtime-cachebuster zodat een toegepaste
  omslag direct zichtbaar is. Dit is geverifieerd met een offscreen QML/WebEngine-test
  (contextmenu, download-signaal en afbeeldings-URL met query) en de workspace-tests.
- **Packaging:** de Rust-versie is verpakt als draagbaar `.deb`-pakket (versie 1.0.0-6,
  Debian/Ubuntu, Qt 6.10.2, Rust 1.99.1) en AppImage en getest met `--version` en de
  headless GUI-rooktest; het `.deb`-pakket is schoon geïnstalleerd en getest in
  `debian:12-slim`, `ubuntu:22.04` en op de Ubuntu 26.04-host. De `.deb` gebruikt
  `ffmpeg`/`ffprobe` en `curl` uit het systeem. De Flatpak is niet opnieuw gebouwd.
- **Lezerweergave:** gesaniteerde tekst wordt als veilige rich-text HTML met koppen,
  markering en aanklikbare interne/externe koppelingen getoond; afbeeldingen worden in de
  tekstweergave overgeslagen om de tekstposities voor klikken en markeren gelijk te houden.
- **Prestaties bij zeer grote boeken:** dezelfde limieten en caches als in de kern zijn
  aanwezig (gesampelde hash, lazily geladen tekstindex met mutex, URI-caches, snelle
  audioheadervalidatie), maar er zijn geen nieuwe grootschalige benchmarks uitgevoerd.
