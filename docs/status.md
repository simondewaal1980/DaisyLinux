# Uitvoeringsstatus DaisyLinux

Datum: 23 december 2026.

## Samenvatting

De fasen 0 tot en met 5 uit `PLAN.md` zijn in broncode uitgewerkt. De applicatie bouwt
als `daisyplayer`, de kernbibliotheek `daisy_core` en de GUI-bibliotheek `daisy_ui`
bouwen schoon met de beschikbare toolchain. Alle zes automatische testreeksen slagen
(64 testfuncties, inclusief offscreen GUI- en echte WebEngine-tests). Daarnaast is een
zelfstandige x86_64-AppImage met de app-brede donkere modus, de tijdsprong van
30 seconden tot 5 minuten, de slaaptimer met aftelling en handmatige/automatische
bladwijzers gebouwd en getest: `dist/DaisyLinux-0.1.0-x86_64.AppImage`.

Wat in deze omgeving **niet** handmatig geverifieerd kon worden, staat hieronder bij
"NIET geverifieerd". Er worden geen claims gedaan over volledige compatibiliteit met
echte Passend Lezen-, ABC- of willekeurige commerciële DAISY-producties.

## Omgeving en toolchain

| Onderdeel | Bevinding |
|---|---|
| Besturingssysteem | Ubuntu 26.04.1 LTS |
| Compiler | GCC 15.2.0 |
| CMake / Ninja | CMake 4.2.3, Ninja |
| Qt | 6.10.2 (runtimebibliotheken aanwezig) |
| FFmpeg | 8.0.1 (libavformat 62, libavcodec 62, libavfilter 11, libswresample 6) |
| libarchive | 3.8.5 |
| AppImage | `patchelf` 0.18.0 en `appimagetool` continuous (5735cc5) opgehaald in `/tmp`; AppImage gebouwd en getest |
| Flatpak | binary aanwezig; geen runtime/remote gecontroleerd en niet gebouwd |

De ontwikkelpakketten van Qt, FFmpeg en libarchive waren in het systeem niet
geïnstalleerd en `sudo` was niet beschikbaar. Daarom zijn de bijbehorende Ubuntu `.deb`-
pakketten met `apt-get download` opgehaald en uitgepakt in een privé-sysroot onder
`/tmp/opencode/sysroot`; CMake is met `CMAKE_PREFIX_PATH`, `PKG_CONFIG_PATH` en
`PKG_CONFIG_SYSROOT_DIR` naar die sysroot gewezen. Dit is een omgevingsworkaround en
geen onderdeel van de projectbroncode: de CMake-bestanden bevatten geen sysroot-paden.
Op een normale ontwikkelmachine met de in de README genoemde `-dev`-pakketten volstaat
`cmake -S . -B build -G Ninja`.

## Fasestatus

| Fase | Status | Toelichting |
|---|---|---|
| 0 — Omgeving en projectskelet | Afgerond | CMake-project, `daisyplayer`, `daisy_core`, `daisy_ui`, testdoel, `.gitignore`, desktopbestand, pictogram, README. Qt-missende modules geven een duidelijke CMake-fout. |
| 1 — DAISY-kern, import en tijdlijn | Afgerond | Modellen, pakketresolver, veilige ZIP-import, NCC/SMIL-parsers, encoderingdetectie, tekstindex met positiemarkeringen, tijdlijn, diagnostiek, staging/import, synthetische fixtures voor alle zes typen. |
| 2 — Speler, lezer en navigatie | Afgerond (audiohardware niet handmatig getest) | FFmpeg-decoder met exact trimmen en `atempo`, `QAudioSink`-uitvoer, werkthread met vooruitbuffer, klok uit werkelijk afgespeelde frames, snelheid, volume, dempen, tijdsprong van 30 seconden tot 5 minuten, slaaptimers met aftelling, foutherstel, lezer met thema/markering/meescrollen/klikken, navigatieboom, transport, handmatige en automatische bladwijzers, voortgang/hervatten, waarschuwingsoverzicht. |
| 3 — Bibliotheek, catalogus en cover art | Afgerond | SQLite-catalogus met migraties, import via knop/drag-and-drop/opdrachtregel, raster/lijst, zoeken, sorteren, "verder lezen", detail, verwijderen met bevestiging, coverdetectie volgens prioriteit, gegenereerde fallback, bijsnijden/positioneren, herstellen. |
| 4 — Online bibliotheek, browser, downloads en Google | Afgerond (echte sites/accounts niet getest) | Interne browser met persistent profiel, startpagina met de drie centrale koppelingen, adresbalk/navigatie, permissiebeleid, schema-beperking, downloadbeheer met staging/voortgang/annuleren, automatische DAISY-ZIP-import, covermodus met privacy melding, contextmenu-acties, bronafbeelding openen, thumbnailwaarschuwing, download via browsersessie, voorbeeld/bijsnijden en toepassen. Getest tegen lokale HTTP-server en offscreen WebEngine. |
| 5 — Afronding, toegankelijkheid en distributie | Afgerond voor zover in deze omgeving mogelijk | Programmatische toegankelijkheidscontroles, toetsenbordflows, contrastthema, foutscenario's, staging-opruiming, desktopintegratie, documentatie, werkende AppImage (`packaging/appimage/`), Flatpak-manifest (template, niet gebouwd), Orca/toetsenbordchecklists. |

## Geverifieerd

- **Build:** `cmake -S . -B build -G Ninja` en `cmake --build build` slagen; ook een
  schone build vanaf nul is uitgevoerd.
- **Tests:** `ctest --output-on-failure` — 6/6 reeksen geslaagd:
  - `test_daisy_core`: 14 testfuncties
  - `test_security`: 8 testfuncties
  - `test_library`: 9 testfuncties
  - `test_audio`: 13 testfuncties
  - `test_browser`: 7 testfuncties
  - `test_gui`: 13 testfuncties
- **DAISY-inhoudstypen:** synthetische fixtures voor `audioOnly`, `audioNcc`,
  `audioPartText`, `audioFullText`, `textPartAudio` en `textNcc` worden ingelezen met de
  verwachte navigatie, phrases, tekstverwijzingen en audio.
- **Tekstindex:** geneste elementen, lege elementen, tabellen, lijsten en niet-ASCII
  tekens leveren betrouwbare tekenbereiken op; sanitering verwijdert scripts,
  formulieren, frames, externe stijlen/afbeeldingen en gebeurtenisattributen.
- **Encoderingen:** UTF-8 (BOM/declaratie), ISO-8859-1, Windows-1252 (declaratie en
  fallback) en oude NCC-schrijfwijzen (`ncc:totaltime`, `ncc:page-front`, `ncc:format`).
- **URI's:** procentcodering, spaties, backslashes, `.`/`..`, query's, fragmenten,
  ontbrekende `./` en hoofdletterongevoelige lookup; paden buiten de boekmap worden
  geweigerd.
- **Veiligheid:** ZIP-slip (absoluut, `..`, backslash, schijfletter), symlinks, dubbele
  entries, te veel entries, te grote entries, uitpaklimiet, zipbom-compressieverhouding,
  externe XML-entiteiten, XHTML-injecties, te grote/ongeldige/SVG-afbeeldingen en
  kwaadaardige downloadbestandsnamen.
- **Audio (gesimuleerd):** WAV/MP2/MP3-decodering, exacte clipgrenzen (met tolerantie voor
  codec-vertraging), `atempo` 1,5×/2×/2,5× met behoud van toonhoogte (ook onder een
  Nederlandse locale met komma-decimalen), afspeelklok uit afgespeelde frames,
  pauzeren/hervatten, zoeken, relatieve tijdsprong (vooruit/terug en klemmen op
  begin/einde van de bekende audiotijdlijn), clipwissels, snelheid, volume, dempen,
  slaaptimers (inclusief afspeelgebeurtenissen voor automatische bladwijzers),
  overgeslagen defecte onderdelen en apparaatverlies.
- **Bibliotheek/import:** atomaire import, deduplicatie op inhoudshash zonder verlies van
  een ander geldig boek, multi-boekkeuze, mappen/ZIP's, EPUB/DAISY 3-weigering,
  codec-diagnostiek (Sigtuna), verwijderen en opruimen van staging; catalogusmigraties
  v1→v2→v3 en persistentie van handmatige versus automatische bladwijzers.
- **Browser/downloads:** startpagina-links in echte WebEngine-DOM, navigatie naar lokale
  HTTP-pagina via adresbalk, download via WebEngine-profiel met automatische import,
  stagingsimulatie, coverdoel zonder boekimport, ongeldige bestanden met duidelijke
  melding, 404/annuleren en opruiming.
- **GUI (offscreen):** importeren, zoeken, raster/lijst, sorteren, "verder lezen",
  openen, markering, navigatieboom, klikken in tekst, interne voetnootlink, toetsenbord
  (spatie, pijlen, PageUp/PageDown, Shift+PageUp/PageDown, B, Ctrl+PageUp/Down,
  Alt+Pijl links/rechts), tijdsprongkeuzelijst (30 seconden–5 minuten), knoppen
  terug/vooruit, statusmelding en onthouden van de gekozen spronggrootte,
  handmatige bladwijzer (`B`/knop) en automatische bladwijzers bij afspelen, pauzeren,
  stoppen, slaaptimer en boekuit, slaaptimer-aftelling in de bedieningsbalk,
  voortgang/hervatten met bevestigingsvraag, thema/hoog contrast,
  app-brede donkere modus (contrast, persistentie, lezer, WebEngine-instelling,
  hoog contrast als override),
  coverdialog en directe bijwerking in bibliotheek/detail/lezer, keuzedialoog,
  sneltoetsenoverzicht, waarschuwingsbanner, browser-covermodus en verwijderen met
  bevestiging.
- **Toegankelijkheid (programmatisch):** knoppen, invoervelden, keuzelijsten, schuiven,
  lijsten/bomen, tekstweergave en statusregel hebben toegankelijke namen; statustekst
  wordt bijgewerkt en als toegankelijkheidsgebeurtenis gemeld.
- **AppImage:** `packaging/appimage/build-appimage.sh` bouwt
  `dist/DaisyLinux-0.1.0-x86_64.AppImage` (224 MB, 550 MB uitgepakt, 234.243.264 bytes)
  met de themakeuze, tijdsprong van 30 seconden tot 5 minuten, slaaptimer-aftelling en
  handmatige/automatische bladwijzers. De AppDir is gecontroleerd op ontbrekende
  bibliotheekafhankelijkheden en de ingesloten `daisyplayer` bevat de nieuwe
  functionaliteit (`Tijdsprong`, `Tijdspronggrootte`,
  `Spring %1 terug (Alt+pijl links)`, `Automatische bladwijzer`,
  `Handmatige bladwijzer toevoegen`, `Slaaptimer: afspelen gepauzeerd`). `--version` en
  `--help` werken via de FUSE-mount en via `--appimage-extract-and-run`. Een offscreen
  start met automatische ZIP-import via de opdrachtregel werkte in de AppImage
  (catalogus en omslag aangemaakt). De applicatie start in de echte Wayland-sessie (met
  de meegeleverde `libqwayland.so` en shellintegratie) en onder XCB; de interne browser
  werkte in de echte XCB-sessie met WebEngine-renderer en sandbox, inclusief het laden
  van `https://example.com/` (TLS). De volledige `test_gui`-suite (13 testfuncties,
  inclusief `readerTimeJumpControlsAndPersistence`, `appDarkModeSwitchesAndPersists`,
  `readerSleepTimerAndAutomaticBookmarks` en `readerPlaybackKeyboardBookmarksAndProgress`)
  slaagde tegen de AppDir-bibliotheken, -plugins en WebEngine-resources (offscreen,
  `QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu`).

## NIET geverifieerd (handmatig nodig)

- **Echte audio-uitgang via `QAudioSink`:** in deze headless omgeving is geen
  audioapparaat beschikbaar. De `QAudioSinkOutput`-klasse is geïmplementeerd en
  compileert, maar de volledige keten decodeerthread → `QAudioSink` → luidspreker is niet
  op echte hardware beluisterd. Alle afspeellogica en klokcorrectie zijn met
  `FakeAudioOutput` getest.
- **Orca/AT-SPI-schermlezercontrole:** geen grafische sessie/Orca beschikbaar. Een
  headless poging onder `dbus-run-session` met `QT_QPA_PLATFORM=offscreen` en
  `QT_LINUX_ACCESSIBILITY_ALWAYS_ON=1` leverde geen Qt-app in de AT-SPI-boom op (de
  offscreen-platformplugin exporteert de bridge niet); alleen de portal-app was
  zichtbaar. De handmatige checklist staat in `docs/toegankelijkheid-testlijst.md`.
- **Echte Passend Lezen- en ABC-accounts/sites:** inloggen en daadwerkelijk downloaden
  zijn afhankelijk van accounts en niet geautomatiseerd getest. De startpagina en
  koppelingen zijn in WebEngine geverifieerd; downloads zijn tegen een lokale
  HTTP-server getest.
- **Echte Google Afbeeldingen-pagina's:** zoekURL, privacy melding, query-opbouw,
  thumbnaildetectie en contextmenucode zijn getest; het daadwerkelijk openen van een
  Google-resultaat, captcha/consent en het handmatig kiezen van een afbeelding via het
  contextmenu vereisen handmatige controle op een grafisch systeem.
- **Echte DAISY 2.02-producties:** alleen synthetische fixtures gebruikt. Fabrikant-
  specifieke eigenaardigheden in echte boeken kunnen extra tolerantie vereisen.
- **WAV-ADPCM:** ondersteuning hangt af van de FFmpeg-build; niet met een echte
  ADPCM-fixture getest. Sigtuna-ADPCM2 wordt gedetecteerd en overgeslagen.
- **AppImage op andere distributies:** alleen getest op Ubuntu 26.04 x86_64 (KDE,
  Wayland en XCB). De Qt 6.10.2-bibliotheken vragen `GLIBC_2.43`; uitvoering op
  distributies met een oudere glibc of een andere architectuur is niet getest en vergt
  een aparte build. Automatische desktopintegratie (AppImageLauncher) en
  update-informatie zijn niet ingericht.
- **Flatpak-build:** manifest en instructies zijn aanwezig, maar niet gebouwd omdat de
  Flatpak-runtime/remote niet beschikbaar/gecontroleerd is.
- **Prestaties bij zeer grote boeken:** er zijn limieten en efficiënte paden
  (gesampelde hash, tekstindex), maar geen grootschalige benchmark uitgevoerd.

## Afwijkingen en gemaakte keuzes

- **Bladwijzers (handmatig en automatisch):** bestaande databases worden met
  schemaversie 3 uitgebreid met een `kind`-kolom (`manual` of `automatic`); bestaande
  bladwijzers blijven als handmatig bewaard. De handmatige functie (`B` of de knop)
  voegt altijd een bladwijzer toe. De automatische functie luistert naar
  afspeelgebeurtenissen van `PlaybackSession` en maakt een bladwijzer met reden bij
  starten, pauzeren, stoppen, slaaptimer (na huidige passage of na afloop van de tijd)
  en het einde van het boek. Alleen automatische bladwijzers op exact dezelfde positie
  (binnen 0,05 seconde) worden overgeslagen om ruis bij direct play/pauzeren of sluiten
  te voorkomen. Beide soorten staan herkenbaar gelabeld in hetzelfde tabblad en kunnen
  worden geopend en verwijderd.
- **Slaaptimer:** de keuzelijst in de bedieningsbalk biedt naast de huidige passage
  timers van 5, 15, 30 en 60 minuten; de resterende tijd wordt elke 250 ms bijgewerkt
  zolang er wordt afgespeeld. Bij pauzeren of wegvallen van de audio-uitgang blijft de
  resterende tijd bevroren. Bij aflopen wordt het afspelen gepauzeerd en volgt een
  automatische bladwijzer met reden `Slaaptimer`.
- **Tijdsprong:** de bedieningsbalk biedt een keuzelijst met 30 seconden en 1, 2, 3,
  4 of 5 minuten, knoppen terug/vooruit en de sneltoetsen `Alt+Pijl links` /
  `Alt+Pijl rechts`. `PlaybackSession::seekByTime()` telt de gekozen seconden op bij de
  huidige globale audiotijd en klemt op het begin of einde van de bekende audiotijdlijn;
  bij een sprong voorbij het einde landt de positie op het einde van de laatste
  afspeelbare clip. De gekozen grootte wordt direct bewaard in
  `playback/jumpSeconds` (30–300 seconden). Bij boeken zonder afspeelbare audio of
  zonder bekende tijdlijn zijn de bedieningselementen uitgeschakeld met uitleg in de
  knopinfo.
- **Thema en donkere modus:** onder **Weergave → Thema** kiest de gebruiker
  systeemthema volgen, licht of donker; de keuze staat in `appearance/theme`. Een
  expliciet thema of een donker systeemthema gebruikt Qt's Fusion-stijl met een
  toegankelijk `QPalette`. De interne browser schakelt Qt's `ForceDarkMode` (Qt 6.8+)
  in, de startpagina heeft eigen donkere CSS en het standaard lezersthema volgt de
  donkere modus. Eigen lezerkleuren en hoog contrast blijven leidend.
- **Startpagina:** de startpagina wordt gegenereerd uit `src/browser/start_page.cpp`
  (centrale koppelingen) en bij openen als lokaal HTML-bestand in de cache geplaatst en
  geladen. De WebEngine-pagina staat alleen exact dat lokale bestand, `http`, `https` en
  `about:blank` toe.
- **Meerkeuze bij meerdere boeken:** de keuzedialoog gebruikt aanvinkvakjes en staat
  meervoudige selectie toe; zonder keuze wordt de import geannuleerd.
- **Niet-bruikbare downloads:** een gedownload bestand dat geen bruikbaar DAISY
  2.02-pakket is, wordt met een duidelijke melding als gewoon bestand bewaard onder de
  downloadmap in de cache. Gebruikers kunnen het daar vinden of verwijderen.
- **Coverdialog:** bijsnijden/positioneren gebeurt met zoomen en verschuiven binnen een
  vierkant kader (sluiven, muis, toetsen), niet met vrij sleepbare snijranden.
- **Codec-diagnostiek:** bij import worden unieke audiobestanden gecontroleerd op
  niet-ondersteunde codecs (waaronder Sigtuna-ADPCM2) en vastgelegd in
  `.daisy/diagnostics.json` en de boekwaarschuwingen. Tijdens afspelen worden
  decodeerfouten daarnaast als waarschuwing gemeld en overgeslagen.
- **Extra navigatie:** naast de gevraagde mogelijkheden zijn een "Ga naar..."-dialoog
  (pagina, percentage, tijd) en sneltoetsen Shift+PageUp/PageDown voor koppen van
  hetzelfde of hoger niveau toegevoegd.
- **Qt-versie:** CMake vraagt Qt 6.5 of nieuwer; gebouwd en getest met Qt 6.10.2. De
  WebEngine-permissie-API is met `QT_VERSION`-guards afgeschermd voor nieuwere Qt.
