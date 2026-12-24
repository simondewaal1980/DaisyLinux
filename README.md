# DaisyLinux — DAISY 2.02-speler voor Linux

DaisyLinux is een toegankelijke offline DAISY 2.02-speler voor Linux, geschreven in
C++20 met Qt 6 (Widgets, Multimedia, WebEngine, SQL) en FFmpeg. De applicatie is in de
eerste plaats bedoeld voor mensen met een leesbeperking: toetsenbordbediening,
schermlezerondersteuning, contrast en schaalbare tekst zijn kernonderdelen.

De uitvoerbare applicatie heet `daisyplayer`.

## Mogelijkheden

- **Alle zes DAISY 2.02-inhoudstypen:** `audioOnly`, `audioNcc`, `audioPartText`,
  `audioFullText`, `textPartAudio` en `textNcc`.
- **Tekst volgen:** gesynchroniseerde XHTML/NCC-tekst wordt getoond met markering van de
  huidige passage en automatisch meescrollen (tijdelijk uit bij handmatig scrollen).
- **Navigatie:** hoofdstukken/kopniveaus, pagina's, bijzondere onderdelen, direct naar
  pagina, percentage, tijd, bladwijzers en "verder lezen".
- **Bladwijzers:** één handmatige functie (knop of `B`) en één automatische functie die
  bij afspelen, pauzeren, stoppen, het einde van het boek en de slaaptimer de positie
  vastlegt. Er worden maximaal 5 automatische bladwijzers per boek bewaard; de oudste
  vervalt bij een nieuwe. Beide soorten zijn herkenbaar gelabeld en te openen of te
  verwijderen.
- **Weergave:** lettergrootte, regelhoogte, letterafstand, kolombreedte, tekst- en
  achtergrondkleur en een hoog-contrastthema.
- **Licht/donker thema:** app-brede **Donkere modus** plus licht thema en
  systeemthema volgen via **Weergave → Thema**, onthouden tussen sessies. Alle
  vensters, dialogen, het standaard lezersthema, de startpagina en de interne browser
  volgen de keuze; hoog contrast en eigen lezerkleuren blijven leidend.
- **Audio:** streaming decoderen met FFmpeg in een werkthread, vooruitbuffering,
  naadloze clip- en passagewissels, exact zoeken binnen clips, snelheid 0,5×–3× met
  behoud van stemhoogte (`atempo`), volume, dempen, tijdsprong van 30 seconden tot
  5 minuten terug of vooruit (gekozen grootte wordt onthouden), slaaptimer (na de
  huidige passage of na 5/15/30/60/90/120 minuten, met aftelling) en foutherstel bij
  wegvallende audio-uitgang.
- **Ondersteunde audio:** PCM-WAV, MP2 en MP3 via de FFmpeg-bibliotheken. WAV-ADPCM
  werkt voor zover de FFmpeg-build dat ondersteunt. Het verouderde Sigtuna-ADPCM2 wordt
  gedetecteerd en met een duidelijke melding overgeslagen.
- **Import:** uitgepakte mappen, gemounte media en ZIP-bestanden (met keuzelijst bij
  meerdere boeken in één archief), via de knop, drag-and-drop, opdrachtregel en
  "Openen met". Een ZIP wordt eenmalig naar de bibliotheek uitgepakt; daarna vraagt
  de applicatie of het oorspronkelijke ZIP-bestand verwijderd mag worden. Het boek
  blijft altijd in de bibliotheek beschikbaar.
- **Veilige verwerking:** ZIP-slip, symlinks/hardlinks, dubbele entries, te veel entries,
  extreme compressieverhoudingen en uitpaklimieten worden geweigerd. XML wordt zonder
  externe resolutie gelezen; boektekst wordt gesaneerd en bevat geen actieve inhoud.
- **Bibliotheek:** SQLite-catalogus met schemamigraties, raster- en lijstweergave,
  zoeken, sorteren, detailweergave en verwijderen met bevestiging.
- **Covers:** automatische detectie (pakket → titelpagina/NCC → ingesloten ID3 APIC),
  gegenereerde kaart als fallback, lokaal gekozen omslag met bijsnijden/positioneren en
  "Oorspronkelijke omslag herstellen".
- **Interne browser:** apart persistent WebEngine-profiel voor Passend Lezen en de ABC
  Global Book Service (startpagina met centrale koppelingen), adresbalk, navigatie,
  permissieweigering, gescheiden downloads met zichtbare voortgang en automatische
  import van geldige DAISY 2.02-ZIP-downloads.
- **Omslag zoeken:** optionele Google Afbeeldingen-modus met privacy melding vóór de
  eerste zoekactie, contextmenu "Als omslag gebruiken" / "Bronafbeelding openen",
  waarschuwing voor lage-resolutie thumbnails, download via de browsersessie en
  voorbeeld/bijsnijden vóór opslaan.

Buiten de eerste versie vallen DAISY 3/DTBook, EPUB, NIMAS, PDF, eigen TTS,
DRM-omzeiling, scraping van online bibliotheken en volautomatische ondersteuning voor
meerdelige setboeken over meerdere schijven.

## Projectstructuur

```text
CMakeLists.txt
src/
  core/        modellen en hulpfuncties (klokparser, natuurlijke sortering)
  daisy/       pakketresolver, veilige ZIP-import, NCC/SMIL-parsers, tekstindex, tijdlijn
  audio/       FFmpeg-decoder, PCM-ringbuffer, AudioOutput, QAudioSink-uitvoer
  playback/    planner, PlaybackSession (werkthread, klok, snelheid, slaaptimer)
  library/     SQLite-catalogus, coverbeheer, importservice, instellingen
  browser/     startpagina/links, downloadbeheer, coverzoeker-hulpen
  ui/          hoofdvenster, bibliotheek, lezer, navigatieboom, transportbalk,
               interne browser, dialogen
tests/         unit-, integratie-, audio-, browser-, beveiligings- en GUI-tests
packaging/     desktopbestand, pictogram, AppImage-bouwscript, Debian-pakketscripts,
               Flatpak-manifest
docs/          status, gebruikershandleiding, toegankelijkheid, platformnotities
```

De DAISY-kern (`daisy_core`) is onafhankelijk van Widgets en WebEngine en kan zelfstandig
worden getest. De GUI (`daisy_ui`) bouwt daarop voort.

## Afhankelijkheden

- C++20-compiler (getest met GCC 15.2), CMake ≥ 3.22, Ninja of Make
- Qt 6: `Core`, `Gui`, `Widgets`, `Multimedia`, `Network`, `Sql`, `WebEngineWidgets`,
  `Test` (getest met Qt 6.8.3 en 6.10.2; minimaal Qt 6.5 gedeclareerd, nieuwere
  WebEngine-permissie-API's en audiostreaminstellingen zijn met versieguards afgeschermd)
- FFmpeg-ontwikkelbibliotheken: `libavformat`, `libavcodec`, `libavutil`,
  `libswresample`, `libavfilter` (voor `atempo`)
- `libarchive`-ontwikkelbibliotheek
- Qt SQLite-stuurprogramma (`QSQLITE`)
- Voor WebP-covers: Qt imageformats-plugin met WebP-ondersteuning (aanbevolen)
- Voor de AppImage: `qt6-wayland`/Wayland-platformplugins, `patchelf`, `appimagetool`
  en `qtpaths6` (zie [`packaging/appimage/README.md`](packaging/appimage/README.md))

Op Ubuntu/Debian (pakketnamen kunnen per release verschillen):

```bash
sudo apt install build-essential cmake ninja-build pkg-config \
  qt6-base-dev qt6-multimedia-dev qt6-webengine-dev libqt6sql6-sqlite \
  qt6-image-formats-plugins libqt6svg6 \
  libavformat-dev libavcodec-dev libavutil-dev libswresample-dev libavfilter-dev \
  libarchive-dev
```

## Bouwen

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Opties:

- `-DDAISY_BUILD_TESTS=OFF` — tests niet bouwen
- `-DDAISY_BUILD_GUI=OFF` — alleen `daisy_core` bouwen (zonder Widgets/WebEngine)
- `-DCMAKE_INSTALL_PREFIX=...` — installatielocatie voor `cmake --install build`

Installeren (applicatie, desktopbestand en pictogram):

```bash
cmake --install build
```

## AppImage

Een kant-en-klare x86_64-AppImage staat in `dist/` en als asset bij de
[GitHub-release](https://github.com/simondewaal1980/DaisyLinux/releases):

```bash
chmod +x dist/DaisyLinux-1.0.0-x86_64.AppImage
./dist/DaisyLinux-1.0.0-x86_64.AppImage
./dist/DaisyLinux-1.0.0-x86_64.AppImage /pad/naar/boek.zip
```

De release-AppImage (circa 148 MB) wordt gebouwd uit dezelfde draagbare runtime als het
`.deb`-pakket: Qt 6.8.3 (officiële x86_64-build), FFmpeg 7.1.1 en libarchive 3.8.5,
gecompileerd tegen de glibc van Ubuntu 22.04 (2.35). Daardoor werkt hij op Debian 12/13
en Ubuntu 22.04/24.04/26.04 x86_64, mits de desktop-GPU-stack (Mesa/EGL/GLX) en
basisbibliotheken aanwezig zijn. De app-brede themakeuze (systeem, licht of donkere modus
onder **Weergave → Thema**), de tijdsprong van 30 seconden tot 5 minuten, de slaaptimer
en de bladwijzers zijn inbegrepen. Zonder FUSE werkt `--appimage-extract-and-run`.

Zelf bouwen kan op twee manieren:

```bash
# 1. Vanuit de draagbare runtime (de route voor de release; zie packaging/deb/):
packaging/deb/build-portable-deb.sh          # bouwt build/deb-cache/work/runtime + .deb
packaging/appimage/build-appimage.sh --runtime build/deb-cache/work/runtime

# 2. Vanuit de host-build en de lokaal geïnstalleerde Qt 6 (nodig: patchelf en appimagetool):
packaging/appimage/build-appimage.sh
# of met bestaande build en expliciete tools:
PATCHELF=/pad/naar/patchelf APPIMAGETOOL=/pad/naar/appimagetool \
  packaging/appimage/build-appimage.sh --no-build
```

De hostroute erft de glibc- en Qt-versie van de bouwhost; gebruik voor bredere
distributieondersteuning de draagbare runtime. Zie
[`packaging/appimage/README.md`](packaging/appimage/README.md) voor werking,
omgevingsvariabelen, testresultaten en beperkingen.

## Debian/Ubuntu-pakket (.deb)

Een kant-en-klaar Debian-pakket voor x86_64 staat in `dist/` en als asset bij de
GitHub-release:

```bash
sudo apt install ./dist/DaisyLinux-1.0.0-amd64.deb
daisyplayer
daisyplayer /pad/naar/boek.zip
```

Het pakket `daisylinux` (versie 1.0.0-1) werkt op **Debian 12 (bookworm), Debian 13
(trixie), Ubuntu 22.04, Ubuntu 24.04 en Ubuntu 26.04** (x86_64). Het installeert:

- `/usr/bin/daisyplayer` (relatieve symlink naar de launcher in `/usr/lib/daisylinux`);
- de applicatie, Qt 6.8.3, FFmpeg 7.1.1, libarchive 3.8.5, Qt-plugins, WebEngine-process,
  -resources en -locales in `/usr/lib/daisylinux/`;
- desktopbestand, SVG- en PNG-pictogram, README, gebruikershandleiding, copyright en
  changelog onder `/usr/share/`.

Alleen glibc (≥ 2.35), de C++-runtime (`libstdc++6`/`libgcc-s1`), de GPU-stack
(OpenGL/EGL/GBM/Mesa) en de Wayland-bibliotheken komen van het systeem. X11/xcb,
xkbcommon, Fontconfig/FreeType, D-Bus, NSS, OpenSSL, ICU en PulseAudio zitten in de
bundel. De bijbehorende pakketafhankelijkheden (waaronder X11/xkbcommon, `xkb-data` en
Mesa) en `fonts-dejavu-core` (aanbevolen) staan in het pakket. De `.deb` en de
release-AppImage gebruiken dezelfde runtime en hebben dezelfde functionele inhoud.

Zelf bouwen:

```bash
# Volledig vanaf nul in een Ubuntu 22.04-container (Docker, eenmalig circa 1 GB Qt-download):
packaging/deb/build-portable-deb.sh

# Alleen verpakken van een bestaande runtime met de AppDir-indeling:
packaging/deb/build-deb.sh --runtime /pad/naar/runtime
```

Zie [`packaging/deb/README.md`](packaging/deb/README.md) voor de opbouw, achtergronden
en de testmatrix.

Bij de GitHub-release staat ook `SHA256SUMS` voor beide bestanden; controleer met
`sha256sum -c SHA256SUMS` in de map met de gedownloade assets.

## Tests

```bash
cd build
ctest --output-on-failure
```

De tests draaien zonder netwerk (behalve een lokale HTTP-testserver op `127.0.0.1`),
zonder echte audiohardware (via `FakeAudioOutput`) en zonder display
(`QT_QPA_PLATFORM=offscreen`). De GUI-test gebruikt echte Qt WebEngine in de
offscreeenmodus en zet daarvoor in de testomgeving Chromium-sandboxing uit; de
applicatie zelf doet dat niet.

Testreeksen:

| Test | Inhoud |
|---|---|
| `test_daisy_core` | klokparser, URI-resolutie, encoderingen, NCC/SMIL, alle zes inhoudstypen, tijdlijnvolgorde, tekstindex (geneste elementen, tabellen, lijsten, niet-ASCII) |
| `test_security` | ZIP-slip, symlinks, dubbele entries, zipbom, XXE, XHTML-sanitering, padescapes, afbeeldingsvalidatie, bestandsnamen van downloads |
| `test_library` | SQLite CRUD, migraties v1→v2→v3, handmatige/automatische bladwijzers, instellingen (incl. tijdspronggrootte), coverprioriteit (incl. ID3 APIC), atomaire import, deduplicatie, multi-boekkeuze, codec-diagnostiek, verwijderen |
| `test_audio` | FFmpeg-decoder (WAV/MP2/MP3, trimmen, snelheid/`atempo`), FakeAudioOutput, afspeelklok, pauzeren, zoeken, relatieve tijdsprong, clipwissels, snelheid, slaaptimers, afspeelgebeurtenissen voor automatische bladwijzers, apparaatverlies |
| `test_browser` | startpagina/links, coverzoeker-hulpen, lokale HTTP-server, download/import, coverdoel, annuleren, foutpaden, WebEngine-adapter, staging-opruiming |
| `test_gui` | offscreen GUI-flows: importeren (incl. vraag om bron-ZIP te verwijderen), zoeken, raster/lijst, openen, markeren, navigatie, klikken in tekst, toetsenbord, tijdsprongknoppen en -sneltoetsen, handmatige en automatische bladwijzers, slaaptimer met aftelling, voortgang/hervatten, thema, donkere modus, covers, dialogen, waarschuwingen, browser-startpagina, echte WebEngine-download en verwijderen |

Zie [`docs/status.md`](docs/status.md) voor de actuele testresultaten en wat niet in deze
omgeving geverifieerd kon worden.

## Starten

```bash
./build/daisyplayer
# of met paden om te importeren (mappen of ZIP-bestanden):
./build/daisyplayer /pad/naar/boek /pad/naar/archief.zip
```

## Sneltoetsen in de lezer

| Sneltoets | Actie |
|---|---|
| Spatie | Afspelen / pauzeren |
| Pijlen links/rechts (en omlaag/omhoog) | Vorige / volgende passage |
| PageUp / PageDown | Vorige / volgende kop |
| Shift+PageUp / Shift+PageDown | Vorige / volgende kop van hetzelfde of hoger niveau |
| Ctrl+PageUp / Ctrl+PageDown | Vorige / volgende pagina |
| Alt+Pijl links / Alt+Pijl rechts | Tijdsprong terug / vooruit (30 seconden–5 minuten) |
| `B` | Handmatige bladwijzer toevoegen |
| `F` | Tekst volgen aan/uit |
| `[` / `]` | Snelheid lager / hoger |
| `M` | Geluid dempen / aan |
| `Escape` | Terug naar de bibliotheek |
| `F1` | Sneltoetsenoverzicht |
| `Ctrl+1` / `Ctrl+2` / `Ctrl+3` | Bibliotheek / Lezer / Online bibliotheek |

Sneltoetsen zijn uitgeschakeld wanneer een tekstveld, keuzelijst, knop, lijst of de
browser focus heeft, en wanneer een modaal venster open is.

## Gegevensopslag

- Catalogus: `QStandardPaths::AppDataLocation` (`catalog.sqlite`), met boeken onder
  `books/`, covers onder `covers/` en het aparte browserprofiel onder `browser-profile/`.
- Caches en tijdelijke bestanden: `QStandardPaths::CacheLocation` (`import-staging/`,
  `browser-staging/`, `downloads/`, `browser-cache/`, `startpage.html`).
- Op Linux is dit doorgaans `~/.local/share/DaisyLinux/daisyplayer` en
  `~/.cache/DaisyLinux/daisyplayer`.

## Documentatie

- [`docs/status.md`](docs/status.md) — uitvoeringsstatus, verificatie, afwijkingen en beperkingen
- [`docs/gebruikershandleiding.md`](docs/gebruikershandleiding.md) — Nederlandstalige handleiding
- [`docs/toegankelijkheid-testlijst.md`](docs/toegankelijkheid-testlijst.md) — Orca-, toetsenbord-, contrast- en schaalchecklist
- [`docs/platformnotities.md`](docs/platformnotities.md) — Linux-audio, WebEngine, paden, desktopintegratie en Flatpak
- [`packaging/appimage/`](packaging/appimage/) — AppImage-bouwscript (hostroute en `--runtime`), AppRun, excludelist en buildinstructies
- [`packaging/deb/`](packaging/deb/) — Debian/Ubuntu-pakketscripts, draagbare runtime en buildinstructies
- [`packaging/flatpak/`](packaging/flatpak/) — Flatpak-manifest en buildinstructies

## Beveiliging en privacy

- Alle DAISY-bestanden, covers en ZIP's worden als niet-vertrouwd behandeld.
- Boektekst wordt gesaneerd (scripts, formulieren, frames, externe bronnen en
  gebeurtenisattributen verwijderd) en kan geen netwerkverzoeken doen.
- De interne browser gebruikt een eigen persistent profiel, weigert toestemmingsverzoeken
  voor camera/microfoon/locatie/meldingen, accepteert alleen `http`, `https` en de eigen
  startpagina en omzeilt nooit certificaatfouten.
- Er worden geen wachtwoorden opgeslagen en formuliergegevens worden niet meegelesen.
- Logboeken en diagnostiek bevatten geen cookies, wachtwoorden of volledige boektekst.

## Bekende beperkingen

Zie [`docs/status.md`](docs/status.md). Kort samengevat: echte audiohardware, Orca/AT-SPI,
accounts op Passend Lezen/ABC, echte Google-pagina's en legaal verkregen echte
DAISY-boeken zijn in deze omgeving niet handmatig getest; de bijbehorende code en
automatische tests zijn wel aanwezig.
