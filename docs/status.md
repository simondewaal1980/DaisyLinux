# Uitvoeringsstatus DaisyLinux

Datum: 24 december 2026.

## Stabiliteitsronde 1.0.0

- **Willekeurig stoppende boeken:** Qt's `UnderrunError` bij een kort lege
  audiobuffer werd als fatale uitgangsfout behandeld, waardoor de weergave na
  enkele seconden kon pauzeren. Underruns zijn nu herstelbaar en de uitgang
  wordt alleen bij echte fouten of een onverwacht gestopte stream heropend.
- **Afspeelklok:** schommelingen of sprongen van `processedUSecs` (pauzeren,
  hervatten, zoeken, snelheidswijziging, backend-reset) worden opgevangen; de
  klok blijft monotoon en kan het boek niet meer voortijdig laten eindigen.
  Een midden in een clip hervatte passage of snelheidswijziging speelt de
  resterende clips volledig af (de clipoffset werd eerder dubbel geteld).
- **Crash- en freeze-hardening:** decodeer-excepties in de werkthread beëindigen
  de applicatie niet meer; audio- en klokwaarden zijn begrensd; downloads,
  actieve WebEngine-verzoeken en catalogusverbindingen worden veiliger
  opgeruimd; de navigatieboom en omslagdetectie vermijden zware
  kwadratische/hele-bestandsscans bij grote boeken. Alle tests slagen ook
  onder AddressSanitizer/UBSan (Qt WebEngine's eigen new/delete-melding
  uitgezonderd) en de echte `QAudioSink`-keten is met Qt 6.8.3 gecontroleerd.
- **Sneller ZIP's en grote boeken laden:** bij import worden WAV-, MP2- en
  MP3-bestanden via een snelle headercontrole gevalideerd; FFmpeg wordt alleen
  nog gebruikt voor onbekende of afwijkende bestanden en voor de
  Sigtuna-ADPCM2-diagnostiek. De ingesloten-omslagdetectie opent geen
  ID3-bestanden meer zonder echte afbeeldingsmarkering (APIC/PIC/PICT/COVR).
  ZIP-uitpakken hergebruikt buffers en mapcontroles, de pakketanalyse slaat
  een volledige boomscan over wanneer `ncc.html` in de hoofdmap staat, en
  NCC/SMIL-URI's worden per documentpad gecachet in plaats van per fragment.
  Op de ontwikkelmachine ging het importeren van een synthetisch DAISY-ZIP
  met 4.000 unieke audiobestanden van 3,8 s naar 1,0 s, het echte ZIP-bestand
  van circa 642 MB van 1,2 s naar 0,7 s en het openen van een boek met 8.000
  passages van 217 ms naar 146 ms. De stabiliteitsverbeteringen uit de vorige
  ronde blijven ongewijzigd aanwezig.
- **Eenmalig ZIP uitpakken en bron opruimen:** na een geslaagde import van
  een ZIP-bestand vraagt de bibliotheek of het oorspronkelijke archief
  verwijderd mag worden (standaard **Bewaren**). Het boek staat dan al
  uitgepakt in de bibliotheek, zodat het archief niet bij een volgende keer
  openen opnieuw hoeft te worden uitgepakt. Bij een gedeeltelijke keuze uit
  een archief met meerdere boeken of bij fouten wordt niet om verwijdering
  gevraagd.

## Samenvatting

De fasen 0 tot en met 5 uit `PLAN.md` zijn in broncode uitgewerkt. De applicatie bouwt
als `daisyplayer`, de kernbibliotheek `daisy_core` en de GUI-bibliotheek `daisy_ui`
bouwen schoon met de beschikbare toolchain. Alle zes automatische testreeksen slagen
(70 testfuncties, inclusief offscreen GUI- en echte WebEngine-tests). Daarnaast zijn een
zelfstandige x86_64-AppImage en een Debian/Ubuntu-pakket gebouwd:
`dist/DaisyLinux-1.0.0-x86_64.AppImage` en `dist/DaisyLinux-1.0.0-amd64.deb`. Beide
delen dezelfde draagbare runtime (officiële Qt 6.8.3, FFmpeg 7.1.1 en libarchive 3.8.5,
gebouwd op Ubuntu 22.04/glibc 2.35) met de app-brede donkere modus, de tijdsprong van
30 seconden tot 5 minuten, de slaaptimer met aftelling en handmatige/automatische
bladwijzers. Het `.deb`-pakket en de AppImage zijn getest op Debian 12/13 en Ubuntu
22.04/24.04/26.04 (x86_64).

Wat in deze omgeving **niet** handmatig geverifieerd kon worden, staat hieronder bij
"NIET geverifieerd". Er worden geen claims gedaan over volledige compatibiliteit met
echte Passend Lezen-, ABC- of willekeurige commerciële DAISY-producties.

## Omgeving en toolchain

| Onderdeel | Bevinding |
|---|---|
| Besturingssysteem | Ubuntu 26.04.1 LTS (host); bouw- en testcontainers Ubuntu 22.04, 24.04, 26.04 en Debian 12, 13 (x86_64) |
| Compiler | Host: GCC 15.2.0; draagbare runtime: GCC 11.4.0 (Ubuntu 22.04) |
| CMake / Ninja | CMake 4.2.3 (host), 3.22.1 (Ubuntu 22.04-container), Ninja |
| Qt | Host: 6.10.2; draagbare runtime: officiële Qt 6.8.3 voor Linux x86_64 |
| FFmpeg | Host: 8.0.1; draagbare runtime: 7.1.1 (uit bron gebouwd, gedeelde LGPL-bibliotheken) |
| libarchive | Host: 3.8.5; draagbare runtime: 3.8.5 (uit bron gebouwd zonder libxml2/ICU) |
| AppImage | `patchelf` 0.18.0 en `appimagetool` continuous (5735cc5) in `/tmp/opencode`; release-AppImage via `build-appimage.sh --runtime` |
| Debian-pakket | `dpkg-deb` 1.22; gebouwd met `packaging/deb/build-portable-deb.sh` in een Ubuntu 22.04-container; getest in vijf schone distributiecontainers |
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
  - `test_library`: 10 testfuncties
  - `test_audio`: 16 testfuncties
  - `test_browser`: 7 testfuncties
  - `test_gui`: 15 testfuncties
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
  een ander geldig boek, multi-boekkeuze, mappen/ZIP's, eenmalig uitpakken met de vraag
  om het bron-ZIP-bestand te verwijderen (bewaren of verwijderen), EPUB/DAISY 3-weigering,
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
- **AppImage:** `packaging/appimage/build-appimage.sh --runtime` bouwt
  `dist/DaisyLinux-1.0.0-x86_64.AppImage` (148 MB) uit de draagbare runtime met Qt 6.8.3,
  FFmpeg 7.1.1 en libarchive 3.8.5. De AppImage bevat de themakeuze, tijdsprong,
  slaaptimer-aftelling en handmatige/automatische bladwijzers. `--version` werkt via de
  FUSE-mount en via `--appimage-extract-and-run`. In de echte Wayland-sessie gebruikt de
  AppImage Wayland-EGL met GPU-versnelling (`Chromium GL Backend: desktop`,
  `Using EGL: yes`); onder XCB werkt GLX (`Using GLX: yes`). De volledige `test_gui`-suite
  (15 testfuncties) slaagde tegen dezelfde runtime in de echte Wayland-sessie, onder XCB
  en offscreen; er zijn geen onresolveerbare bibliotheekafhankelijkheden.
- **Debian/Ubuntu-pakket:** `packaging/deb/build-portable-deb.sh` bouwt
  `dist/DaisyLinux-1.0.0-amd64.deb` (107 MB, geïnstalleerd 376 MB) vanaf nul in een
  Ubuntu 22.04-container: FFmpeg 7.1.1 en libarchive 3.8.5 uit bron, `daisyplayer` met
  Qt 6.8.3, `ctest` 6/6 geslaagd in de container, runtime gebundeld onder
  `/usr/lib/daisylinux` en verpakt met `dpkg-deb --root-owner-group -Zxz`. Het pakket is
  met `apt-get install` geïnstalleerd in schone `debian:12-slim`, `debian:13-slim`,
  `ubuntu:22.04`, `ubuntu:24.04` en `ubuntu:26.04`-containers; alle afhankelijkheden
  werden automatisch gevonden en `daisyplayer --version` gaf `daisyplayer 1.0.0`.
  In elke container slaagde de volledige `test_gui`-suite (15/15 testfuncties) tegen de
  geïnstalleerde runtime (offscreen, WebEngine-sandbox uit). Op de Ubuntu 26.04-host
  slaagde `test_gui` (15/15) tegen de uitgepakte pakketruntime in de echte Wayland-sessie
  én onder `QT_QPA_PLATFORM=xcb`, met host-GPU en sandbox aan. Desktopbestand,
  pictogrammen, documentatie, relatieve symlink `/usr/bin/daisyplayer` en `ldd`-
  afhankelijkheden zijn gecontroleerd; van buiten de bundel worden alleen glibc,
  `libstdc++`/`libgcc_s`, de GPU-stack en de Wayland-bibliotheken gebruikt.
  De NSS-modules uit de `nss/`-submap (Ubuntu 22.04/24.04) worden meegebundeld en
  gecontroleerd; een HTTPS-test naar `https://www.passendlezen.nl/` initieert NSS,
  volgt de doorverwijzing naar `https://nieuw.passendlezen.nl/` en rondt af met
  status 0 (voorheen stopte Chromium hier met een NSS-bibliotheekfout).
- **Qt 6.8.3-compatibiliteit:** de build met officiële Qt 6.8.3 (voor de draagbare runtime)
  liet twee punten zien die daarna zijn opgelost: `QAudioSink::setBufferFrameCount`
  bestaat pas sinds Qt 6.10 en is met een `QT_VERSION`-guard vervangen door
  `setBufferSize` op oudere Qt-versies; bij het opnieuw inschakelen van **Tekst volgen**
  of expliciete navigatie wordt de huidige passage nu gecentreerd in beeld gebracht, ook
  als die aan de rand van de viewport nog zichtbaar was. Alle 6 testreeksen (70
  testfuncties) slagen zowel met Qt 6.10.2 (host) als met Qt 6.8.3 (Ubuntu 22.04-container
  en Debian 12-container).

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
- **Debian-pakket en AppImage op andere distributies/architecturen:** de `.deb` is in
  schone containers op Debian 12/13 en Ubuntu 22.04/24.04/26.04 offscreen getest; de
  echte grafische sessie (Wayland en XCB) is alleen op de Ubuntu 26.04-host getest. Een
  grafische sessie op Debian zelf, andere architecturen dan x86_64 en distributies met
  glibc < 2.35 (zoals Debian 11) zijn niet getest of ondersteund. Automatische
  desktopintegratie (AppImageLauncher), `.zsync` en ingebouwde updates zijn niet
  ingericht. De sandbox van WebEngine is in de containertests uitgeschakeld (offscreen);
  op de Ubuntu 26.04-host slaagde de WebEngine-test met sandbox aan.
- **Flatpak-build:** manifest en instructies zijn aanwezig, maar niet gebouwd omdat de
  Flatpak-runtime/remote niet beschikbaar/gecontroleerd is.
- **Prestaties bij zeer grote boeken:** er zijn limieten en efficiënte paden
  (gesampelde hash, tekstindex, snelle audioheadervalidatie en URI-caches);
  gemeten op synthetische boeken met 4.000–8.000 passages en een echt
  ZIP-bestand van circa 642 MB. Een algemene benchmark over allerlei
  opslagmedia en zeer grote producties is niet uitgevoerd.

## Afwijkingen en gemaakte keuzes

- **Draagbare runtime voor `.deb` en AppImage:** beide release-assets delen een in
  Ubuntu 22.04 gebouwde runtime met officiële Qt 6.8.3, FFmpeg 7.1.1 en libarchive 3.8.5.
  Daardoor vragen ze `GLIBC_2.35` in plaats van de `GLIBC_2.43` van de Ubuntu
  26.04-hostbuild. Het `.deb` installeert de runtime als privébestanden onder
  `/usr/lib/daisylinux` (conform Debian-beleid voor architectuurafhankelijke privédelen);
  `/usr/bin/daisyplayer` is een relatieve symlink naar de launcher. Glibc, `libstdc++`,
  `libgcc_s`, de GPU-stack (Mesa/EGL/GLX/GBM/libdrm) en de Wayland-bibliotheken komen
  van het systeem. Het mee-bundelen van een oudere `libstdc++` of Wayland-client bleek
  op nieuwere hosts EGL/GLX te breken; de uitsluitlijst in `stage-runtime.sh` en de
  `Depends` van het pakket zijn daarop afgestemd. Zie `packaging/deb/README.md`.
- **AppImage-release:** de release-AppImage wordt met
  `packaging/appimage/build-appimage.sh --runtime` uit dezelfde draagbare runtime gebouwd
  (148 MB in plaats van de eerdere 224 MB hostbuild). De klassieke hostroute blijft
  beschikbaar zonder `--runtime` en gebruikt dan de Qt- en glibc-versie van de bouwhost.
- **Bladwijzers (handmatig en automatisch):** bestaande databases worden met
  schemaversie 3 uitgebreid met een `kind`-kolom (`manual` of `automatic`); bestaande
  bladwijzers blijven als handmatig bewaard. De handmatige functie (`B` of de knop)
  voegt altijd een bladwijzer toe. De automatische functie luistert naar
  afspeelgebeurtenissen van `PlaybackSession` en maakt een bladwijzer met reden bij
  starten, pauzeren, stoppen, slaaptimer (na huidige passage of na afloop van de tijd)
  en het einde van het boek. Alleen automatische bladwijzers op exact dezelfde positie
  (binnen 0,05 seconde) worden overgeslagen om ruis bij direct play/pauzeren of sluiten
  te voorkomen. Per boek worden maximaal 5 automatische bladwijzers bewaard; bij een
  nieuwe automatische bladwijzer vervallen de oudste. Beide soorten staan herkenbaar
  gelabeld in hetzelfde tabblad en kunnen worden geopend en verwijderd.
- **Slaaptimer:** de keuzelijst in de bedieningsbalk biedt naast de huidige passage
  timers van 5, 15, 30, 60, 90 en 120 minuten; de resterende tijd wordt elke 250 ms bijgewerkt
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
- **Qt-versie:** CMake vraagt Qt 6.5 of nieuwer; gebouwd en getest met Qt 6.8.3
  (draagbare runtime) en Qt 6.10.2 (host). De WebEngine-permissie-API en
  `QAudioSink::setBufferSize`/`setBufferFrameCount` zijn met `QT_VERSION`-guards
  afgeschermd voor verschillende Qt-versies.
