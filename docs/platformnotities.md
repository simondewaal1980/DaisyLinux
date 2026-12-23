# Platformnotities (Linux)

## Qt en venstersysteem

- De GUI gebruikt Qt Widgets (geen QML) voor betrouwbare toetsenbordfocus, native
  bediening en AT-SPI-toegankelijkheid.
- Standaard volgt de applicatie systeemthema, systeemfont en schaalinstellingen (X11,
  Wayland, `QT_SCALE_FACTOR`). Daarnaast biedt **Weergave → Thema** een expliciete,
  onthouden keuze voor **Systeemthema volgen**, **Licht thema** of **Donkere modus**.
  Voor een expliciet thema of een donker systeemthema gebruikt de applicatie Qt's
  Fusion-stijl met een toegankelijk `QPalette`, zodat alle widgets en dialogen dezelfde
  kleuren volgen. De interne browser schakelt Qt's `ForceDarkMode` (Qt 6.8+) in en de
  lokale startpagina heeft eigen lichte/donkere CSS. Het lezersthema staat apart in de
  instellingen: standaardkleuren volgen de donkere modus en hoog contrast blijft
  leidend.
- Op Wayland en X11 werkt de applicatie via Qt's standaard platformplugins. Voor
  schermlezergebruik is AT-SPI-brugondersteuning van de Qt-platformplugin nodig
  (`QT_LINUX_ACCESSIBILITY_ALWAYS_ON=1` kan helpen als een desktop de brug niet
  automatisch activeert).

## Audio

- Decoderen gebeurt met FFmpeg (`libavformat`, `libavcodec`, `libswresample`,
  `libavfilter`) naar canonieke PCM: 44,1 kHz, stereo, signed 16-bit.
- `QAudioSink` (Qt Multimedia) stuurt PCM naar de standaard audio-uitgang. Op Linux loopt
  dat via de Qt Multimedia-backend naar PulseAudio of PipeWire (pulse-compatibiliteit).
  De applicatie gebruikt bewust niet `QMediaPlayer`, omdat clipgrenzen, naadloze
  overgangen en de synchronisatieklok zelf beheerst moeten worden.
- De afspeelklok gebruikt de door de uitgang verwerkte frames (`processedUSecs`) en
  corrigeert voor bufferinhoud; bij pauzeren wordt de klok bevroren en bij hervatten
  gecompenseerd.
- Snelheid met behoud van stemhoogte gebruikt FFmpeg's `atempo`. De tempo-optie wordt
  als integer-fractie doorgegeven (`tempo=N/1000000`), omdat FFmpeg's expressieparser de
  numerieke locale volgt (in `nl_NL` faalt een decimale punt). Bij een FFmpeg-build
  zonder `atempo` wordt de snelheidskeuze uitgeschakeld met uitleg.
- WAV-ADPCM wordt ondersteund voor zover de FFmpeg-build de codec bevat. Sigtuna-ADPCM2
  wordt herkend aan bestandsinhoud en overgeslagen met een duidelijke melding.
- Als het audioapparaat verdwijnt of wisselt, bewaart de sessie de positie, probeert de
  uitgang opnieuw te starten en pauzeert met een melding als dat niet lukt.

## WebEngine en interne browser

- De interne browser gebruikt `QWebEngineView` met een eigen persistent profiel:
  opslag in `<AppDataLocation>/browser-profile/`, cache in
  `<CacheLocation>/browser-cache/`. Cookies worden persistent bewaard zodat de gebruiker
  op de officiële bibliotheeksite kan inloggen.
- Alleen `http`, `https`, `about:blank` en exact het lokale startpagina-bestand
  (`<CacheLocation>/startpage.html`) zijn toegestaan. Andere schema's (`file:`,
  `javascript:`, `mailto:`, `data:`, custom schemes) worden geweigerd.
- Toestemmingsverzoeken (camera, microfoon, locatie, meldingen, klembord, enz.) worden
  automatisch geweigerd. Certificaatfouten worden niet afgehandeld of geaccepteerd; de
  standaard afwijzing van WebEngine blijft actief.
- Nieuwe vensters (`target=_blank`/`window.open`) worden via `newWindowRequested` in
  dezelfde weergave geopend als het een http(s)-adres is, anders geweigerd.
- Downloads lopen via `QWebEngineProfile::downloadRequested` naar een stagingmap met
  opgeschoonde bestandsnamen; voortgang, annuleren en opruimen verlopen via
  `DownloadManager`. In normale desktopomgevingen draait Chromium in zijn eigen sandbox.
- In headless testomgevingen moet de sandbox soms worden uitgeschakeld
  (`QTWEBENGINE_DISABLE_SANDBOX=1`, `QTWEBENGINE_CHROMIUM_FLAGS="--no-sandbox --disable-gpu"`)
  en `QT_QPA_PLATFORM=offscreen` worden gebruikt. De applicatie zelf zet deze opties niet.

## Bestanden, archieven en encoderingen

- ZIP-archieven worden alleen via libarchive als ZIP-formaat gelezen (geen tar/rar);
  archiefentries worden op type, pad, duplicaten, aantal en uitpakgrootte/compressie
  gecontroleerd voordat ze in staging worden geschreven.
- Boekpaden worden ten opzichte van het verwijzende document opgelost en mogen de
  boekmap nooit verlaten; op Linux worden bestandsnamen hoofdletterongevoelig opgezocht
  wanneer de exacte schrijfwijze niet bestaat.
- Tekencodering wordt bepaald uit BOM, XML-declaratie, `http-equiv`/`meta charset`,
  `ncc:charset`, een overgeërfde hint en anders via UTF-8-geldigheid (modern) of
  Windows-1252 (oude producties). UTF-8, ISO-8859-1 en Windows-1252 worden ondersteund.
- XML (SMIL/NCC) wordt zonder netwerktoegang en zonder externe entiteiten gelezen;
  DOCTYPE-declaraties worden verwijderd. NCC gebruikt een tolerante HTML-tokenizer voor
  veelvoorkomende oneffenheden.

## Gegevens- en cachemappen

Linux gebruikt `QStandardPaths::AppDataLocation` en `QStandardPaths::CacheLocation`:

- Gegevens: `~/.local/share/DaisyLinux/daisyplayer/` (catalogus, boeken, covers,
  browserprofiel)
- Cache: `~/.cache/DaisyLinux/daisyplayer/` (importstaging, browserstaging,
  bewaarde niet-boekdownloads, browsercache, startpagina)

Bij het starten worden achtergebleven `import-*`-stagingmappen en oude
browserstagingmappen opgeruimd. Niet-bruikbare downloads blijven bewust als gewoon
bestand in de downloadmap staan.

## Desktopintegratie

- `packaging/daisyplayer.desktop` installeert `daisyplayer` met `%F` voor "Openen met",
  met categorieën Audio/Video, Player en Accessibility en MIME-typen voor ZIP en mappen.
- `packaging/icons/daisyplayer.svg` is het pictogram en wordt ook in de applicatie via
  Qt-resources geladen.
- `cmake --install build` installeert het programma, desktopbestand en pictogram onder
  de gekozen prefix.

## AppImage

`packaging/appimage/build-appimage.sh` verpakt de Release-build als zelfstandige
x86_64-AppImage in `dist/`. De AppDir bevat `daisyplayer`, `QtWebEngineProcess`, de
Qt-bibliotheken en -plugins voor X11, Wayland, offscreen, afbeeldingen, SQLite,
multimedia en TLS, de WebEngine-resources en -locales, FFmpeg, libarchive en de
benodigde NSS-modules. De standaard AppImage-`excludelist` blijft van toepassing:
glibc, `libstdc++`, OpenGL/EGL, X11/Wayland-basis, fontconfig/freetype en
`libasound` komen van het hostsysteem.

`AppRun` zet de relatieve zoekpaden (`LD_LIBRARY_PATH`, `QT_PLUGIN_PATH`,
`QT_QPA_PLATFORM_PLUGIN_PATH`, `QTWEBENGINEPROCESS_PATH`,
`QTWEBENGINE_RESOURCES_PATH`, `QTWEBENGINE_LOCALES_PATH`) naar de gemounte AppDir en
start daarna `usr/bin/daisyplayer`. De RPATH's van de meegebundelde ELF-bestanden
staan op `$ORIGIN`. De applicatie schakelt de Chromium-sandbox niet uit. In de geteste
Ubuntu 26.04-sessie werkte de interne browser met sandbox onder XCB; de Wayland-start
met de meegeleverde platformplugin en WebEngine-processen is apart gecontroleerd.

De gebouwde AppImage (`DaisyLinux-0.1.0-x86_64.AppImage`) is ongeveer 224 MB en is
op Ubuntu 26.04 getest. Omdat de Qt 6.10.2-bibliotheken `GLIBC_2.43` vragen, is deze
build niet bedoeld voor distributies met een oudere glibc; bouw daar opnieuw met
`packaging/appimage/build-appimage.sh`. Zonder FUSE kan de AppImage met
`--appimage-extract-and-run` worden gestart. Zie
[`packaging/appimage/README.md`](../packaging/appimage/README.md).

## Flatpak

Het manifest staat in `packaging/flatpak/nl.daisylinux.DaisyLinux.yml` met
buildinstructies in `packaging/flatpak/README.md`. Het is een reproduceerbaar opgezet
manifest (KDE Qt6-runtime, FFmpeg- en libarchive-modules, audio-/netwerk-/display-
toestemmingen), maar is in deze omgeving niet gebouwd of getest omdat de vereiste
Flatpak-runtime/remote niet beschikbaar was. Zie `docs/status.md`.
