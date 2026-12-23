# Toegankelijkheidstestlijst

Deze checklist hoort bij fase 5 van `PLAN.md`. De automatische tests controleren
programmatisch toegankelijke namen, tabvolgorde, toetsenbordflows, statusaanroepen en
contrastinstellingen (zie `test_gui` en `test_library`). Een handmatige controle met
Orca/AT-SPI op een echte grafische sessie is in de headless ontwikkelomgeving niet
uitgevoerd en moet op een desktop worden afgerond.

## Automatisch afgedekt (offscreen Qt Test)

- [x] Alle zichtbare knoppen hebben tekst of een toegankelijke naam.
- [x] Invoervelden (`Zoeken`, `Adres`), keuzelijsten (`Sorteren`, `Weergave`,
      `Snelheid`, `Tijdsprong`, `Slaaptimer`), schuiven (`Volume`, `Voortgang`,
      coverzoom/positie), lijsten/bomen (`Boeken`, `Navigatie`, `Bladwijzers`,
      `Downloads`, `Waarschuwingen`, `Sneltoetsen`) en tekstweergaven hebben
      toegankelijke namen.
- [x] Omslagen (bibliotheekdetail, kleine lezeromslag, grote alleen-audio-omslag) hebben
      toegankelijke namen en beschrijvingen.
- [x] De statusregel heeft een toegankelijke naam, wordt bijgewerkt en stuurt een
      `NameChanged`-toegankelijkheidsgebeurtenis.
- [x] Toetsenbord: Spatie, pijlen, PageUp/PageDown, Shift+PageUp/PageDown,
      Ctrl+PageUp/PageDown, Alt+Pijl links/rechts (tijdsprong), `B`, `F`, `[`/`]`,
      `M`, `Escape` en `F1` zijn aangesloten; sneltoetsen zijn uitgeschakeld bij focus
      in bewerkbare velden, knoppen, lijsten, keuzelijsten of de browser.
- [x] Tijdsprong: keuzelijst van 30 seconden tot 5 minuten, knoppen `−`/`+` met
      toegankelijke namen en knopinfo, statusmelding, klemmen op begin/einde en
      onthouden van de gekozen grootte.
- [x] Hoog-contrastthema levert zwarte achtergrond, witte tekst en gele koppelingen;
      de tekstweergave gebruikt die kleuren.
- [x] **Weergave → Thema** biedt systeemthema volgen, licht thema en donkere modus;
      de keuze wordt onthouden. Donkere modus haalt ≥ 7:1 contrast voor venster- en
      veldtekst, past dialogen, lezer (standaardkleuren), startpagina en WebEngine aan
      en wordt overschreven door hoog contrast in de lezer.
- [x] Alle dialogen zijn met toetsenbord te bedienen en hebben benoemde knoppen
      (Opslaan/Annuleren, Importeren/Annuleren, Ga/Annuleren, Sluiten).

## Handmatige Orca/AT-SPI-testlijst (uit te voeren op desktop)

Start Orca (`orca`) en DaisyLinux (`./build/daisyplayer`). Controleer per scenario dat
Orca de rol, naam en status voorleest en dat de focus zichtbaar blijft.

1. **Importeren**
   - Activeer **Bestand importeren...** of **Map importeren...**.
   - Verwacht: dialoog met toegankelijke naam; na succes kondigt de statusregel
     "Boek geïmporteerd..." aan; het nieuwe boek is in de lijst focusbaar en wordt met
     titel, auteur en type voorgelezen.
   - Test ook een ongeldig archief: de foutmelding moet voorgelezen worden en de
     bibliotheek mag niet wijzigen.

2. **Boek openen**
   - Selecteer een boek en druk op Enter of gebruik **Openen**.
   - Verwacht: tab **Lezer** wordt actief; titel, auteur en gegevens zijn bereikbaar;
     de statusregel meldt "Boek geopend" en de eerste kop; de boektekst heeft rol
     tekst/documen en de huidige passage is gemarkeerd.

3. **Navigeren**
   - Gebruik de navigatieboom (pijlen + Enter) en de knoppen **Vorige/Volgende passage**,
     **Vorige/Volgende kop**, **Ga naar...** en de paginakeuzelijst.
   - Verwacht: Orca leest onderdeel en soort ("Kop niveau 1 (hoofdstuk)", "Pagina",
     "Bijzonder onderdeel"); bij wisselen van kop kondigt de statusregel
     "Hoofdstuk: \<label\>" aan; de tekstweergave scrollt alleen bij volgen aan.

4. **Afspelen en markering volgen**
   - Druk op Spatie; controleer dat de knop van "Afspelen" naar "Pauzeren" wisselt en de
     status een automatische bladwijzer met reden **Afspelen** meldt. Druk nogmaals:
     "Gepauzeerd." met een automatische bladwijzer met reden **Pauzeren**.
   - Test pijlen en PageUp/PageDown; test `B` voor een handmatige bladwijzer (status
     "Handmatige bladwijzer toegevoegd: ...") en activeren/verwijderen in het tabblad
     **Bladwijzers**.
   - Stel de **Slaaptimer** in en controleer dat de resterende tijd afloopt; bij
     aflopen pauzeert het afspelen, keert de keuzelijst terug op "Uit" en verschijnt een
     automatische bladwijzer met reden **Slaaptimer**.
   - Test `F`: volgen uit/aan; handmatig scrollen kondigt "Handmatig gescrold: tekst
     volgen tijdelijk uit..." aan.
   - Kies in de bedieningsbalk een **Tijdsprong** van 30 seconden tot 5 minuten en test
     de knoppen `−`/`+` en `Alt+Pijl links`/`Alt+Pijl rechts`; de statusregel meldt de
     sprong en de gekozen grootte blijft na herstart behouden.

5. **Weergave**
   - Open **Weergave...**, wijzig lettergrootte, regelhoogte, letterafstand,
     kolombreedte, hoog contrast; tab door alle velden en labels.
   - Verwacht: alle velden hebben labels/namen; na Toepassen meldt de status
     "Weergave aangepast."; tekst is direct aangepast en blijft leesbaar.
   - Kies daarna **Weergave → Thema → Donkere modus** (en terug via **Licht thema**
     of **Systeemthema volgen**). Verwacht: alle vensters en dialogen wisselen direct
     van kleurenschema, de keuze blijft na herstart behouden en de statusregel meldt
     de wijziging.

6. **Omslag wijzigen**
   - Kies **Omslag wijzigen...**, selecteer een afbeelding, bedien zoom/positie met
     toetsenbord (schuiven of pijlen in het voorbeeld), kies **Opslaan**.
   - Verwacht: status "Omslag opgeslagen."; omslag in bibliotheekdetail en lezer is
     bijgewerkt; **Oorspronkelijke omslag herstellen** is focusbaar en meldt succes.
   - Test **Omslag zoeken...**: het paneel heeft een privacy melding, de zoekknop is
     expliciet en de eerste zoekactie vraagt bevestiging. Sluit het paneel met
     **Omslag zoeken sluiten**.

7. **Browser gebruiken**
   - Ga naar **Online bibliotheek**; controleer dat de startpagina laadt en de drie
     koppelingen (Passend Lezen, ABC-informatie, ABC Beneficiary Application) met naam
     en URL worden voorgelezen.
   - Voer een ongeldig schema in (bijv. `file:///etc/passwd`): status meldt dat alleen
     http/https zijn toegestaan; er gebeurt niets.
   - Controleer dat adresbalk, Terug, Vooruit, Vernieuwen, Stoppen en Startpagina
     benoemd en focusbaar zijn.

8. **Downloaden**
   - Start een download (of gebruik de lokale testserver); controleer dat het
     downloadpaneel verschijnt, voortgang wordt voorgelezen bij focus en annuleren werkt.
   - Na een geldige DAISY-ZIP: status "Boek geïmporteerd..." en het boek staat in de
     bibliotheek. Na een ongeldig bestand: duidelijke melding "Geen bruikbaar DAISY
     2.02-bestand..." en het bestand is bewaard.

9. **Verwijderen**
   - Kies **Verwijderen...**; controleer dat de bevestigingsvraag titel en gevolgen
     noemt, dat Nee niets doet en Ja het boek verwijdert met status "Boek verwijderd".
   - Open daarna de lezer: er is geen boek meer geopend.

## Toetsenbord-only testlijst

Voer de hele lijst uit zonder muis (alleen Tab, Shift+Tab, pijlen, Enter, Spatie,
Escape en de sneltoetsen):

- [ ] Opstarten, tabbladen wisselen (`Ctrl+1/2/3`), menu's bedienen (Alt).
- [ ] Bibliotheek: zoekveld, sorteerkeuzelijst, weergavekeuzelijst, lijst, detailknoppen;
      focus is overal zichtbaar.
- [ ] Importeren via menu (`Ctrl+O` / `Ctrl+Shift+O`); dialoog volledig met toetsenbord.
- [ ] Boek openen, navigatieboom doorlopen, tekstweergave focus geven en met
      Spatie/pijlen/PageUp/PageDown/Shift+PageUp/PageDown/Ctrl+PageUp/PageDown navigeren.
- [ ] `B` handmatige bladwijzer toevoegen, tabblad Bladwijzers met toetsenbord bereiken
      (automatische en handmatige bladwijzers zijn herkenbaar), Enter om te springen,
      Verwijderen. Slaaptimer instellen en controleren dat de aftelling en status
      voorleesbaar zijn.
- [ ] `F` volgen, `[`/`]` snelheid, `M` dempen, `Alt+Pijl links`/`Alt+Pijl rechts`
      tijdsprong; keuzelijsten (waaronder Tijdsprong) in de transportbalk met Tab en
      pijlen.
- [ ] **Ga naar...**: pagina, percentage en tijd invoeren en bevestigen; ongeldige tijd
      geeft een dialoog met OK.
- [ ] **Weergave...**: alle velden, hoog contrast en Toepassen/Annuleren.
- [ ] Omslag wijzigen: bestandsdialoog, zoom/positie, Opslaan/Annuleren.
- [ ] Online bibliotheek: adresbalk, knoppen, startpagina, coverpaneel; `F1` opent en
      sluit het sneltoetsenoverzicht.
- [ ] Verwijderen: bevestigingsdialoog met Ja/Nee.

## Contrast- en schaalcontrole

- [ ] Donker thema via **Weergave → Thema → Donkere modus** en donker
      systeemthema: alle labels, knoppen, lijsten, covers, startpagina en focusringen
      blijven leesbaar; contrast is minstens 7:1 voor gewone tekst.
- [ ] Licht thema via **Weergave → Thema → Licht thema** en licht systeemthema: idem.
- [ ] Hoog contrast in de lezer: achtergrond `#000000`, tekst `#ffffff`, koppelingen
      `#ffff00`, markering geel met zwarte tekst; dialogen blijven bedienbaar.
- [ ] Systeemschaal 125% en 200% (bijv. `QT_SCALE_FACTOR=1.5` / `2`): geen afgeknipte
      knoppen, kolombreedte en tekst blijven bruikbaar, cover en dialoog schalen mee.
- [ ] Grote lettergrootte (48 pt) en smalle kolombreedte: geen horizontale scrollbalk
      voor gewone tekst; dialoogknoppen blijven bereikbaar.
