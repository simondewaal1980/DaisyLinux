# Gebruikershandleiding DaisyLinux

DaisyLinux speelt DAISY 2.02-boeken af op Linux. De applicatie werkt offline, met
uitzondering van de interne browser die u zelf gebruikt voor online bibliotheken en het
optioneel zoeken naar omslagen.

De applicatie heeft drie secties: **Bibliotheek**, **Lezer** en **Online bibliotheek**.
Wissel met de tabbladen of met `Ctrl+1`, `Ctrl+2` en `Ctrl+3`.

**Starten:** gebruik de AppImage `DaisyLinux-1.0.0-x86_64.AppImage` (`chmod +x` en
daarna dubbelklikken of uitvoeren in een terminal), of installeer op Ubuntu/Debian het
pakket met `sudo apt install ./DaisyLinux-1.0.0-amd64.deb` en start daarna
`daisyplayer`. Een boek of ZIP kunt u direct meegeven:
`./DaisyLinux-1.0.0-x86_64.AppImage /pad/naar/boek.zip` of
`daisyplayer /pad/naar/boek.zip`.

## 1. Boeken importeren

U kunt een uitgepakte DAISY-map, een gemount cd/dvd-map of een ZIP-bestand importeren.

- **Bibliotheek → Bestand importeren...** (`Ctrl+O`): kies een ZIP-bestand.
- **Bibliotheek → Map importeren...** (`Ctrl+Shift+O`): kies een map of gemount medium.
- **Drag-and-drop:** sleep een map of ZIP naar de bibliotheeklijst of het venster.
- **Opdrachtregel / "Openen met":** `daisyplayer /pad/naar/boek /pad/naar/archief.zip`.
- **Bestand → Importeren...** in het menu werkt hetzelfde.

Wat gebeurt er bij het importeren?

1. Het pakket wordt eerst veilig in een tijdelijke stagingmap uitgepakt en gecontroleerd.
   Onveilige archieven (paden buiten de map, symlinks, dubbele entries, te grote
   archieven of extreme compressie) worden geweigerd zonder de bibliotheek te wijzigen.
2. Alleen DAISY 2.02-pakketten met een geldig `ncc.html` worden geïmporteerd. EPUB,
   DAISY 3 en andere archieven krijgen een duidelijke melding.
3. Bevat een ZIP meerdere DAISY-boeken, dan verschijnt een keuzelijst waarin u één of
   meer boeken kunt aanvinken.
4. Het boek wordt atomair naar de bibliotheekmap verplaatst, voorzien van een omslag en
   in de catalogus opgenomen. Een boek dat al aanwezig is (zelfde inhoud) wordt niet
   opnieuw geïmporteerd; een ander boek met dezelfde titel blijft gewoon mogelijk.
5. Na een geslaagde import van een ZIP-bestand vraagt DaisyLinux of het
   oorspronkelijke ZIP-bestand mag worden verwijderd. Het boek is dan al eenmalig
   uitgepakt en naar de bibliotheekmap verplaatst; ook na verwijderen van de ZIP
   blijft het boek beschikbaar in de bibliotheek. Kies **Bewaren** om het archief te
   houden.
6. Een boek met ontbrekende of beschadigde onderdelen wordt geopend met een
   waarschuwingsbalk en een knop **Bekijk waarschuwingen**. Niet-afspeelbare passages
   worden overgeslagen; de rest blijft bruikbaar.

## 2. Bibliotheek

- **Raster/Lijst:** kies de weergave rechtsboven; de keuze wordt onthouden.
- **Zoeken:** typ in het zoekveld om te filteren op titel of auteur.
- **Sorteren:** op titel, auteur, recent geïmporteerd of laatst gelezen.
- **Verder lezen:** na het openen van een boek verschijnt bovenaan een knop
  **Verder lezen: \<titel\>** die direct op de laatst opgeslagen positie verdergaat.
- **Detailpaneel:** toont omslag, titel, auteur, inhoudstype, duur, taal, uitgever,
  voorlezer, datum, importdatum, omslagbron, eventuele set-/deelinfo en waarschuwingen.
- **Openen:** dubbelklikken, Enter of de knop **Openen**. Als er een opgeslagen positie
  is, wordt gevraagd of u verder wilt lezen of opnieuw wilt beginnen.
- **Verwijderen:** de knop **Verwijderen...** vraagt altijd om bevestiging. Daarna
  worden het boek, de bestanden, omslag en bijbehorende voortgang/bladwijzers verwijderd.
  Staat het boek open in de lezer, dan wordt de lezer gesloten.

## 3. Lezen en luisteren

De lezer bevat:

- **Kop** met omslag, titel, auteur, gegevens en knoppen voor tekst volgen,
  lettergrootte (`A−`/`A+`), **Ga naar...**, **Weergave...** en **Bibliotheek**.
- **Waarschuwingsbalk** als het boek gedeeltelijk beschadigd is.
- **Zijpaneel** met tabbladen **Navigatie** (koppen, pagina's en bijzondere onderdelen,
  met tekstuele aanduiding zoals "Kop niveau 1 (hoofdstuk)", "Pagina" of "Bijzonder
  onderdeel") en **Bladwijzers**.
- **Boektekst** met markering van de huidige passage. Alleen-audioboeken tonen een grote
  omslag en een uitleg in plaats van tekst.
- **Bedieningsbalk** onderaan met vorige/volgende passage, afspelen/pauzeren, stoppen,
  vorige/volgende kop, tijdlijn, tijdsprong (terug/vooruit met een instelbare sprong van
  30 seconden tot 5 minuten), **Volgende afspeelbare passage**, snelheid, volume, dempen
  en slaaptimer (met aflopende tijd).

### Volgen en klikken

- Bij gesynchroniseerde boeken staat **Tekst volgen** standaard aan. De huidige passage
  wordt gemarkeerd en alleen meegescrold wanneer die buiten beeld valt.
- Zodra u handmatig scrolt, schakelt volgen tijdelijk uit. Druk op `F` of klik op
  **Tekst volgen** om het weer aan te zetten; de huidige passage wordt dan weer in het
  midden van de leesweergave geplaatst.
- Bij een passage met meerdere audioclips blijft dezelfde tekst gemarkeerd tot de
  passage voorbij is.
- Klik op een tekstblok met bekend ID om naar de bijbehorende passage te springen.
- Interne koppelingen (voetnoten, verwijzingen) navigeren binnen het boek.
- Externe `http`/`https`-koppelingen vragen eerst om bevestiging en openen daarna in de
  interne browser; ze openen nooit stil op de achtergrond.

### Alleen-tekstboeken en alleen-audioboeken

- **Alleen tekst:** de tekst wordt getoond en u kunt navigeren via de navigatieboom,
  pijltjes, PageUp/PageDown, **Ga naar...** en bladwijzers. Afspelen is uitgeschakeld;
  DaisyLinux leest niet zelf voor (geen TTS).
- **Alleen audio:** de grote omslag en navigatie zijn beschikbaar; gebruik de
  navigatieboom en bedieningsbalk. Er is geen tekst om te markeren.

### Snelheid, volume, tijdsprong en slaaptimer

- **Snelheid:** 0,5× tot 3× met behoud van stemhoogte via FFmpeg `atempo`. Ontbreekt het
  `atempo`-filter in de FFmpeg-build, dan blijft 1× werken en is de keuzelijst
  uitgeschakeld met uitleg in de knopinfo.
- **Volume/dempen:** met de schuif en de knop **Dempen** (of toets `M`).
- **Tijdsprong:** kies in de keuzelijst **Tijdsprong** een spronggrootte van
  30 seconden, 1, 2, 3, 4 of 5 minuten. Gebruik daarna de knoppen links en rechts van de
  keuzelijst (bijvoorbeeld `−30 s` en `+30 s`, of `−5 min` en `+5 min`) of de toetsen
  `Alt+Pijl links` en `Alt+Pijl rechts` om terug of vooruit te springen. De gekozen
  grootte wordt onthouden tussen sessies. Bij het begin of einde van het boek stopt de
  sprong op de grens; bij alleen-tekstboeken is de tijdsprong uitgeschakeld.
- **Slaaptimer:** kies in de keuzelijst **Slaaptimer** "Na huidige passage", "5 minuten",
  "15 minuten", "30 minuten", "60 minuten", "90 minuten" of "120 minuten". Naast de keuzelijst loopt de resterende
  tijd mee (bijvoorbeeld "nog 4:37"); de timer loopt alleen tijdens afspelen en pauzeert
  het boek bij aflopen of aan het einde van de huidige passage. Kies **Uit** om de timer
  te annuleren. Bij aflopen wordt automatisch een bladwijzer met reden **Slaaptimer**
  opgeslagen.

### Sneltoetsen

Zie het overzicht in de applicatie via `F1` of Help → Sneltoetsen. De belangrijkste:

| Sneltoets | Actie |
|---|---|
| Spatie | Afspelen/pauzeren |
| Pijlen links/rechts (en omlaag/omhoog) | Vorige/volgende passage |
| PageUp/PageDown | Vorige/volgende kop |
| Shift+PageUp/PageDown | Vorige/volgende kop van hetzelfde of hoger niveau |
| Ctrl+PageUp/PageDown | Vorige/volgende pagina |
| Alt+Pijl links / Alt+Pijl rechts | Tijdsprong terug / vooruit (gekozen grootte) |
| `B` | Handmatige bladwijzer toevoegen |
| `F` | Tekst volgen aan/uit |
| `[` / `]` | Snelheid lager/hoger |
| `M` | Dempen aan/uit |
| `Escape` | Terug naar de bibliotheek |
| `F1` | Sneltoetsenoverzicht |

Sneltoetsen werken niet wanneer een tekstveld, knop, lijst, keuzelijst of de browser
focus heeft, of wanneer een dialoog open is.

### Ga naar...

Via **Ga naar...** in de lezer springt u direct naar:

- een **pagina** uit de paginamarkeringen;
- een **percentage** van het boek;
- een **tijd** (bijvoorbeeld `1:23` of `83` seconden).

### Bladwijzers en voortgang

Er zijn twee soorten bladwijzers, die in het tabblad **Bladwijzers** duidelijk van
elkaar te onderscheiden zijn:

- **Handmatig** (`Handmatig — ...`): klik op **Bladwijzer toevoegen** of druk op `B` om
  zelf een bladwijzer op de huidige passage, clip en positie te bewaren. Een handmatige
  bladwijzer krijgt een herkenbaar label met plaats en tijd.
- **Automatisch** (`Automatisch — ...`): DaisyLinux maakt zelf een bladwijzer wanneer u
  gaat afspelen, pauzeert, stopt, het boek uitluistert of wanneer de slaaptimer het
  afspelen pauzeert. Het label noemt de reden (bijvoorbeeld **Afspelen**, **Pauzeren**,
  **Stoppen**, **Slaaptimer** of **Einde boek**), de plaats en de tijd. Staat er al een
  automatische bladwijzer op exact dezelfde positie, dan wordt geen dubbele automatische
  bladwijzer toegevoegd. Er worden maximaal 5 automatische bladwijzers per boek bewaard;
  bij een nieuwe automatische bladwijzer vervalt de oudste.

Dubbelklik of druk op Enter op een bladwijzer om ernaar te springen; met **Verwijderen**
haalt u de geselecteerde bladwijzer weg (handmatig of automatisch).

- De voortgang wordt regelmatig, bij pauzeren, bij het wisselen van passage en bij
  sluiten opgeslagen. Bij heropenen wordt aangeboden verder te lezen vanaf die positie.
- Automatische bladwijzers blijven na het sluiten van de applicatie bewaard in de
  catalogus.

## 4. Weergave en toegankelijkheid

- **A− / A+** past de lettergrootte direct aan.
- **Weergave...** opent instellingen voor lettergrootte, regelhoogte, letterafstand,
  kolombreedte (of onbeperkt), tekstkleur, achtergrondkleur en **Hoog contrast**
  (zwarte achtergrond, witte tekst, gele koppelingen). Instellingen gelden voor alle
  boeken en worden onthouden.
- **Thema (hele applicatie):** kies **Weergave → Thema** en daarna
  **Systeemthema volgen** (standaard), **Licht thema** of **Donkere modus**. De keuze
  wordt onthouden. In donkere modus krijgen alle vensters, dialogen, het standaard
  lezersthema, de startpagina van de online bibliotheek en de interne browser een
  donker kleurenschema. Heeft u in **Weergave...** eigen tekst- of achtergrondkleuren
  gekozen of staat **Hoog contrast** aan, dan blijven die leidend voor de boektekst.
- Standaard volgt de applicatie het systeemthema, systeemfont en schaalinstellingen.
  Alle bediening is met het toetsenbord bereikbaar; knoppen, velden, covers en lijsten
  hebben toegankelijke namen.
- Onderaan het venster staat een korte statusregel die wijzigingen aankondigt, zoals
  "Hoofdstuk: ...", "Gepauzeerd." of "Omslag opgeslagen.".

## 5. Omslagen beheren

- Bij import wordt automatisch een omslag gezocht in deze volgorde:
  1. een duidelijke coverafbeelding in het pakket (namen zoals `cover`, `omslag`,
     `front` in JPEG/PNG/WebP);
  2. een afbeelding die in de titel-XHTML of NCC als omslag voorkomt;
  3. een ingesloten afbeelding in de audiometadata (bijvoorbeeld ID3 APIC).
  Als er niets wordt gevonden, wordt een typografische kaart met titel en auteur
  gemaakt.
- **Omslag wijzigen...**: kies een lokaal JPEG-, PNG- of WebP-bestand. In het
  voorbeeldvenster kunt u zoomen en verschuiven (met schuiven, muis of toetsenbord);
  **Opslaan** snijdt vierkant bij (600×600) en werkt bibliotheek, detail en lezer direct
  bij. **Annuleren** doet niets. Alleen JPEG, PNG en WebP worden geaccepteerd; SVG en
  te grote of beschadigde afbeeldingen worden geweigerd. De afbeelding wordt schoon
  hercodeerd (zonder metadata).
- **Oorspronkelijke omslag herstellen** is beschikbaar als er een oorspronkelijke
  omslag (uit het pakket, de titelpagina of audiometadata) is bewaard.

### Omslag zoeken via Google Afbeeldingen

1. Selecteer een boek en klik op **Omslag zoeken...**. De online bibliotheek opent in
   de modus "Omslag zoeken" met een paneel voor dit boek.
2. Lees de privacy melding: bij zoeken worden titel en auteur als zoekterm naar Google
   verstuurd. Er wordt pas gezocht nadat u op **Zoek op Google Afbeeldingen** klikt en
   de eerste keer bevestigt.
3. In de browser heeft het contextmenu op een afbeelding (rechtermuisknop of
   Shift+F10) de acties **Als omslag gebruiken** en **Bronafbeelding openen**.
4. Bij een Google-thumbnail waarschuwt de applicatie voor lage resolutie en raadt aan
   eerst de bronafbeelding te openen. U kunt toch doorgaan of de bronafbeelding openen
   en die als omslag gebruiken.
5. De download loopt via dezelfde browsersessie (cookies en verwijzing). Daarna
   verschijnt een voorbeeldvenster met bijsnijden/positioneren en **Opslaan** /
   **Annuleren**. Opslaan werkt de omslag overal direct bij.
6. Weigert de bronsite de download, sla de afbeelding dan via de normale browserfuncties
   op en kies **Lokaal bestand kiezen...** in het omslagpaneel; u krijgt hetzelfde
   voorbeeldvenster.
7. DaisyLinux omzeilt geen toestemmings-, cookie- of captchapagina's, scrapet geen
   zoekresultaten, downloadt niets automatisch en verwijdert geen watermerken.

## 6. Online bibliotheek en downloads

De sectie **Online bibliotheek** bevat een eigen browser met adresbalk, Terug, Vooruit,
Vernieuwen, Stoppen en Startpagina. De startpagina linkt naar:

- Passend Lezen: <https://www.passendlezen.nl/>
- ABC Global Book Service (informatie):
  <https://www.accessiblebooksconsortium.org/en/globalbooks>
- ABC Beneficiary Application: <https://www.abcglobalbooks.org/>

Inloggen gebeurt op de officiële website; DaisyLinux bewaart geen wachtwoorden en leest
geen formuliergegevens mee. De browser heeft een apart persistent profiel voor cookies
en sessies. Alleen `http`, `https` en de eigen startpagina zijn toegestaan; andere
schema's worden geweigerd. Nieuwe vensters (`target=_blank`) worden in dezelfde weergave
geopend of netjes geweigerd. Verzoeken om camera, microfoon, locatie, meldingen en
dergelijke worden altijd geweigerd. Certificaatfouten worden nooit genegeerd.

### Downloads

- Een download wordt eerst in een stagingmap opgevangen. Onderaan de browser verschijnt
  een downloadpaneel met zichtbare voortgang en een knop om de geselecteerde download te
  annuleren. Bij annuleren of een fout wordt de staging opgeruimd.
- Het werkelijke bestandstype wordt aan de inhoud bepaald, niet aan de extensie. Een
  geldige DAISY 2.02-ZIP wordt automatisch geïmporteerd in de bibliotheek.
- Een ander bestand krijgt een duidelijke melding ("Geen bruikbaar DAISY
  2.02-bestand...") en wordt als gewoon bestand bewaard in de downloadmap van de
  applicatie (het pad staat in de melding).
- Een download die expliciet voor omslagbeheer is gestart, wordt nooit als boek
  geïmporteerd.

## 7. Bestandslocaties en back-up

Onder Linux staan gegevens doorgaans in:

- `~/.local/share/DaisyLinux/daisyplayer/`
  - `catalog.sqlite` — catalogus, voortgang en bladwijzers
  - `books/` — geïmporteerde boeken
  - `covers/` — omslagen en oorspronkelijke omslagen
  - `browser-profile/` — cookies en sessie van de interne browser
- `~/.cache/DaisyLinux/daisyplayer/`
  - tijdelijke importstaging, browserstaging, bewaarde niet-boekdownloads,
    browsercache en de lokale startpagina

## 8. Problemen oplossen

- **"Geen bruikbaar DAISY 2.02-pakket"**: het archief bevat geen `ncc.html` of is
  bijvoorbeeld een EPUB/DAISY 3-pakket. Controleer of het om een uitgepakt DAISY
  2.02-boek of een geldige ZIP daarvan gaat.
- **Waarschuwingen bij een boek**: open **Bekijk waarschuwingen** voor ontbrekende
  bestanden, ongeldige tijden, onbekende SMIL-ID's of niet-ondersteunde codecs. Gebruik
  in de speler **Volgende afspeelbare passage** om defecte delen over te slaan.
- **Geen geluid**: controleer de audio-uitgang van het systeem (PulseAudio/PipeWire) en
  het volume in de bedieningsbalk. Bij een wegvallende uitgang probeert DaisyLinux het
  afspelen te hervatten en anders wordt gepauzeerd met een melding.
- **Geen WebP-covers**: installeer de Qt imageformats-plugin met WebP-ondersteuning.
- **Browser toont een toestemmings- of captchapagina**: handel deze zelf af in de
  browser. DaisyLinux omzeilt die niet.
