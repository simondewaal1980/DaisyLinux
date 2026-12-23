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

## Debian/Ubuntu-pakket

`packaging/deb/` bouwt het pakket `daisylinux` (x86_64). Het releasepakket
`DaisyLinux-0.2.0-amd64.deb` (circa 106 MB) is gebouwd in Ubuntu 22.04 en installeert de
runtime onder `/usr/lib/daisylinux`; `/usr/bin/daisyplayer` is een relatieve symlink naar
`/usr/lib/daisylinux/daisyplayer-launcher`. De launcher zet dezelfde zoekpaden als
`AppRun` en start `bin/daisyplayer`. De runtime is opgebouwd uit de officiële Qt
6.8.3-binaries, FFmpeg 7.1.1 en libarchive 3.8.5 (beide uit bron in Ubuntu 22.04).

Van het systeem komen glibc (≥ 2.35), `libstdc++6` (≥ 12), `libgcc-s1`, de GPU-stack
(Mesa/OpenGL/EGL/GBM/libdrm) en de Wayland-bibliotheken. De runtime bundelt daarnaast
Qt, FFmpeg, libarchive, X11/xcb, xkbcommon, Fontconfig/FreeType, D-Bus, NSS, OpenSSL,
ICU, PulseAudio en overige afhankelijkheden. X11/xkbcommon, `xkb-data` en Mesa staan
daarnaast in `Depends` (voor de host-GPU-stack en toetsenbordgegevens);
`fonts-dejavu-core` is aanbevolen. Een belangrijke reden
om `libstdc++` en de Wayland-bibliotheken niet mee te bundelen: de Mesa-stack van een
nieuwere distributie (Ubuntu 26.04) is tegen de nieuwere systeemversies gebouwd; een
oudere meegebundelde `libstdc++` of `libwayland-client` laat EGL/GLX daar mislukken.
Met de uitsluitlijst in `packaging/deb/stage-runtime.sh` werkt zowel Wayland-EGL als
X11/GLX met de host-GPU-stack.

Het pakket is getest op Debian 12/13 en Ubuntu 22.04/24.04/26.04 (schone containers,
offscreen GUI-testsuite) en op Ubuntu 26.04 in een echte Wayland- en XCB-sessie. Zie
[`packaging/deb/README.md`](../packaging/deb/README.md).

## AppImage

`packaging/appimage/build-appimage.sh` verpakt een runtime als zelfstandige x86_64-
AppImage. De release-AppImage (`DaisyLinux-0.2.0-x86_64.AppImage`, circa 148 MB) wordt
met `--runtime` gebouwd uit dezelfde draagbare Ubuntu 22.04-runtime als het `.deb`-pakket
(Qt 6.8.3, FFmpeg 7.1.1, libarchive 3.8.5, glibc 2.35). Daardoor werkt de release-AppImage
op Debian 12/13 en Ubuntu 22.04/24.04/26.04, mits de host-GPU-stack en de
basisbibliotheken aanwezig zijn. Zonder `--runtime` bouwt het script op de klassieke
hostroute: het gebruikt dan de applicatie en Qt-installatie van de bouwhost en de
standaard AppImage-`excludelist` (glibc, `libstdc++`, OpenGL/EGL, X11/Wayland-basis,
fontconfig/freetype en `libasound` komen van de host). Die hostroute erft de glibc-versie
van de bouwhost.

`AppRun` zet de relatieve zoekpaden (`LD_LIBRARY_PATH`, `QT_PLUGIN_PATH`,
`QT_QPA_PLATFORM_PLUGIN_PATH`, `QTWEBENGINEPROCESS_PATH`,
`QTWEBENGINE_RESOURCES_PATH`, `QTWEBENGINE_LOCALES_PATH`) naar de gemounte AppDir en
start daarna `usr/bin/daisyplayer`. De RPATH's van de meegebundelde ELF-bestanden staan
op `$ORIGIN`. De applicatie schakelt de Chromium-sandbox niet uit. De release-AppImage is
getest via FUSE en `--appimage-extract-and-run`, in een Wayland-sessie (Wayland-EGL,
GPU-versnelling) en onder XCB (GLX), en de volledige `test_gui`-suite slaagde tegen
dezelfde runtime. Zie [`packaging/appimage/README.md`](../packaging/appimage/README.md).

## Flatpak

Het manifest staat in `packaging/flatpak/nl.daisylinux.DaisyLinux.yml` met
buildinstructies in `packaging/flatpak/README.md`. Het is een reproduceerbaar opgezet
manifest (KDE Qt6-runtime, FFmpeg- en libarchive-modules, audio-/netwerk-/display-
toestemmingen), maar is in deze omgeving niet gebouwd of getest omdat de vereiste
Flatpak-runtime/remote niet beschikbaar was. Zie `docs/status.md`.
