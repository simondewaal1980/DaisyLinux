# Plan: DaisyLinux — DAISY 2.02-speler voor Linux

Status: vastgesteld na ontwerpgessie, 23 december 2026.

## 1. Doel

Een toegankelijke offline DAISY 2.02-speler voor Linux met:

- afspelen van alle zes DAISY 2.02-inhoudstypen;
- tekst volgen wanneer het boek gesynchroniseerde tekst en audio bevat;
- navigatie op hoofdstuk, kopniveau, pagina, fragment, tijd en percentage;
- een bibliotheek met cover art, voortgang en bladwijzers;
- importeren van uitgepakte DAISY-boeken, gemounte media en ZIP-bestanden;
- een interne browser met koppelingen naar Passend Lezen en de ABC Global Book Service;
- downloaden en importeren van daadwerkelijk als DAISY 2.02 aangeboden bestanden;
- cover art automatisch gebruiken wanneer die in het boek aanwezig is;
- een ingebouwde Google Afbeeldingen-zoekmodus om optioneel een omslag te vinden, te downloaden en als omslag in te stellen.

De applicatie is in de eerste plaats bedoeld voor mensen met een leesbeperking. Toetsenbordbediening, schermlezerondersteuning, contrast en schaalbare tekst zijn daarom kernvereisten, geen afwerkingspunt.

## 2. Scope

### Binnen scope

- DAISY 2.02: `audioOnly`, `audioNcc`, `audioPartText`, `audioFullText`, `textPartAudio` en `textNcc`.
- Enkelvoudige boeken uit een map, gemounte cd/dvd of één ZIP. Een ZIP met meerdere boeken levert een keuzelijst op.
- PCM-WAV en MP2/MP3 via FFmpeg; WAV-ADPCM voor zover de gebruikte FFmpeg-build dit ondersteunt.
- Lezen van NCC-metadata, waaronder verouderde schrijfwijzen zoals `ncc:totaltime`, `ncc:page-front` en `ncc:format`.
- Navigatie, bladwijzers, voortgang, snelheid met behoud van stemhoogte, volume en slaaptimer.
- Bibliotheekcatalogus, zoeken, sorteren, coverbeheer en "verder lezen".
- Interne browser voor online bibliotheken en voor Google Afbeeldingen bij coverbeheer.
- Veilige verwerking van niet-vertrouwde archieven, XML, XHTML en afbeeldingen.

### Buiten de eerste versie

- DAISY 3/DTBook, EPUB, NIMAS en PDF.
- Eigen tekst-naar-spraak (TTS). Alleen-tekstboeken worden getoond en genavigeerd, niet voorgelezen.
- DRM-omzeiling, het scrapen van online bibliotheken of het geautomatiseerd binnenhalen van Google-afbeeldingen.
- Het verouderde Sigtuna-ADPCM2-formaat. Zulke clips worden gedetecteerd en met een duidelijke melding overgeslagen.
- Volautomatische ondersteuning voor meerdelige setboeken over meerdere schijven. `ncc:setInfo` en `rel="k van n"` worden wel herkend en gemeld; een hulpstroom voor het wisselen tussen geïmporteerde delen is een latere uitbreiding.

### Aannames en afhankelijkheden van derden

- Passend Lezen vereist lidmaatschap. Inloggen gebeurt op de officiële website in de interne browser.
- De ABC Global Book Service is geen openbare bibliotheek. Toegang verloopt via `abcglobalbooks.org` met een account dat een erkende instelling verstrekt. De startpagina linkt naar zowel de informatiefpagina als de beneficiary-app.
- Alleen bestanden die de diensten zelf als downloadbare, bruikbare DAISY 2.02-bestanden aanbieden kunnen automatisch worden geïmporteerd. Streaming, beveiligde app-downloads of andere formaten vallen buiten de import.
- Google kan toestemmings-, cookie- of captchapagina's tonen. De gebruiker handelt die in de browser af. De applicatie omzeilt geen blokkades en doet geen geautomatiseerd zoeken.

## 3. Technische uitgangspunten

- **Taal en bouw:** C++20, CMake, Qt 6 LTS.
- **GUI:** Qt Widgets vanwege de betrouwbaarheid van toetsenbordfocus, native bediening en AT-SPI-toegankelijkheid op Linux.
- **Boektekst:** `QTextBrowser`/`QTextDocument`, zonder JavaScript. Eigen opmaak van de uitgever wordt vervangen of aangevuld door een toegankelijk lezersthema.
- **Interne browser:** `QWebEngineView` met een eigen persistent profiel, uitsluitend voor online bibliotheken en de Google Afbeeldingen-zoekmodus.
- **Audio:** eigen afspeeltijdlijn; decoderen met FFmpeg (`libavformat`, `libavcodec`, `libswresample`, `libavfilter`) en uitvoer via `QAudioSink` uit Qt Multimedia. `QMediaPlayer` wordt niet gebruikt omdat clipgrenzen, naadloze overgangen en de synchronisatieklok nauwkeurig beheerst moeten worden.
- **Archieven:** libarchive voor veilig uitlezen van ZIP.
- **Opslag:** SQLite via Qt SQL voor catalogus, voortgang en bladwijzers; afbeeldingen en uitgepakte boeken als gewone bestanden.
- **Werknaam applicatie:** DaisyLinux; uitvoerbare naam `daisyplayer`.

## 4. Architectuur

De DAISY-kern mag niet van widgets of WebEngine afhangen, zodat parsers, import en tijdlijn zelfstandig te testen zijn.

```text
Qt Widgets GUI
  Bibliotheekvenster   Lezer + navigatie + speler   Online bibliotheek / browser
          |                       |                              |
   Catalogus & import       PlaybackSession              Downloadbeheer
          |                       |                              |
          +--------------+--------+------------------------------+
                         |
              DAISY-kern en gedeelde modellen
   Pakketresolver | NCC/SMIL-parser | Tekstindex | Tijdlijn | Coveranalyse
                         |
         Bestandssysteem, SQLite, FFmpeg, QAudioSink
```

### Beoogde indeling

```text
CMakeLists.txt
src/
  core/        modellen: Book, NavNode, Phrase, AudioClip, TextRef, TimeRange
  daisy/       importer, pakketresolver, NCC-parser, SMIL-parser, tekstindex, tijdlijn
  audio/       decoder, PCM-buffer, AudioOutput(QAudioSink), snelheidsregeling, klok
  playback/    PlaybackSession, planner, voortgang, bladwijzers
  library/     SQLite-catalogus, coverbeheer, importservice, instellingen
  browser/     webprofiel, startpagina, downloadbeheer, coverzoeker
  ui/          hoofdvenster, bibliotheek, lezer, navigatieboom, transportbalk, dialogen
tests/         unit-, integratie- en securitytests plus synthetische DAISY-fixtures
packaging/     desktopbestand, iconen, Flatpak-manifest en buildinstructies
docs/          gebruikershandleiding en platformnotities
```

### Datamodel (hoofdlijnen)

- `Book`: stabiele ID, titel, auteur(s), taal, uitgever, narrator, duur, DTB-type, bibliotheekmap, importdatum, coverpad, coverbron en eventueel oorspronkelijk coverpad.
- `NavNode`: label, niveau, soort (kop, pagina, bijzonder onderdeel), doel `(smil-bestand, fragment-ID)`, optioneel volumelabel.
- `Phrase`: tekstverwijzing (document + element-ID), opeenvolgende audioclips en de positie in de globale afspeelvolgorde.
- `AudioClip`: bronbestand, begin- en eindtijd, of "tot einde bestand".
- `PlaybackPosition`: phrase-index, clip-index, offset in samples/seconden.
- `TextIndex`: document, element-ID naar tekenbereik, en omgekeerd bereik naar navigatieknooppunt.

## 5. Functionele specificaties

### 5.1 Import en pakketresolver

1. Importeer een map, ZIP of gemount pad. Voor een ZIP wordt eerst gecontroleerd en daarna veilig uitgepakt naar een stagingmap.
2. Beveilig tegen absolute paden, `..`, symlinks, hardlinks, te veel entries, extreme compressieverhoudingen en een configureerbare totale uitpaklimiet. Bij twijfel: weigeren zonder de bibliotheek te wijzigen.
3. Zoek hoofdletterongevoelig naar `NCC.HTML`/`ncc.html`, bij voorkeur in de root en anders in één omhullende map. Negeer `__MACOSX` en verborgen metadata.
4. Ondersteun een ZIP met meerdere DTB-mappen: toon de titels en laat de gebruiker kiezen welke geïmporteerd worden.
5. Valideer dat het om DAISY 2.02 gaat. Niet-DAISY-archieven, waaronder gewone EPUB's en DAISY 3, krijgen een begrijpelijke melding en worden niet in de catalogus opgenomen.
6. Los URI's op ten opzichte van het verwijzende document. Ondersteun procentcodering, spaties, backslashes, `.`/`..`, query's, fragmenten, ontbrekende leidende `./`, en bestandsnamen die op Linux alleen qua hoofdletters afwijken. Een boek mag nooit buiten de uitgepakte boekmap kunnen lezen.
7. Bepaal tekencodering uit BOM, XML-declaratie, `http-equiv`, `ncc:charset` en `dc:language`; val terug op Windows-1252 voor oude producties en UTF-8 als moderne standaard. Ondersteun in ieder geval UTF-8, ISO-8859-1 en Windows-1252.
8. Importeer atomair: volledig uitpakken en indexeren in staging, daarna pas verplaatsen en in SQLite registreren. Ruim mislukte stagingmappen op. Dedupliceer op inhoudskenmerken zonder de gebruiker een geldig ander boek te laten verliezen.
9. Een boek met ontbrekende of beschadigde onderdelen wordt geopend met een waarschuwingsoverzicht. Niet-afspeelbare onderdelen worden overgeslagen; de rest blijft bruikbaar.

### 5.2 NCC- en SMIL-parser

- Gebruik een niet-netwerkende XML-parser (`QXmlStreamReader` of gelijkwaardig) zonder externe entiteiten of DTD-opvraging. Vang veelvoorkomende HTML-oneffenheden op met een tolerante fallback.
- Lees alle benodigde NCC-metadata en alle kop-/paginanavigatie. Bewaar de hiërarchie van `h1`–`h6`, paginamarkeringen (`span`) en klassen zoals `page`, `footnote`, `endnote`, `sidebar`, `note`, `title`, `chapter`.
- Behoud de oorspronkelijke volgorde van navigatieknooppunten. Herken `rel="k van n"` en `ncc:setInfo` en markeer niet-lokale delen.
- Lees SMIL `seq`, `par`, `text`, `audio`, `clip-begin`, `clip-end` en ID's. Ondersteun klokwaarden als `npt=12.345s`, `npt=1:02:03`, `hh:mm:ss.mmm` en kale seconden.
- Bepaal de globale afspeelvolgorde: bij voorkeur via `master.smil`, anders via de eerste verwijzingen in de NCC, en voeg daarna nog niet opgenomen SMIL-bestanden in natuurlijke sorteervolgorde toe. Een SMIL wordt nooit dubbel in de tijdlijn opgenomen.
- Maak per `<par>` een `Phrase`. Verzamel alle onderliggende audioclips in documentvolgorde. Een `<audio>` buiten een `<par>` wordt een phrase zonder tekstverwijzing. Een ontbrekende `clip-end` betekent: tot het einde van het audiobestand.
- Koppel NCC-doelen en `<text src="...">` aan phrase en tekstbereik. Een SMIL-ID kan op een `<par>`, `<text>`, `<audio>` of omhullende `<seq>` staan; alle moeten naar de juiste phrase wijzen.
- Bewaar diagnostiek per boek: ontbrekende bestanden, ongeldige tijden, onbekende ID's, niet-ondersteunde codecs, ontbrekende tekst en volumeverwijzingen.

### 5.3 Tekstindex en weergave

- Laad de XHTML-documenten waarnaar SMIL verwijst, plus `ncc.html` wanneer daar tekstfragmenten in staan.
- Saniteer vóór weergave: verwijder scripts, formulieren, frames, externe stylesheets, externe afbeeldingen en gebeurtenisattributen. Netwerkverzoeken vanuit boektekst zijn verboden.
- Bouw een betrouwbare index van element-ID naar tekenbereik. Injecteer daarvoor vóór het renderen interne positiemarkeringen, omdat `QTextDocument` HTML-ID's niet rechtstreeks als opvraagbaar anker bewaart. Test dit met geneste elementen, lege elementen, tabellen, lijsten en niet-ASCII-tekst.
- Toon de boektekst met een rustig, aanpasbaar lezersthema. Ondersteun ten minste lettergrootte, regelhoogte, letterafstand, kolombreedte, achtergrond-/tekstkleur en een hoog-contrastthema.
- Interne tekstlinks (voetnoten, verwijzingen) navigeren binnen het boek. Externe http(s)-links vragen eerst bevestiging en openen daarna in de interne browser, nooit stil op de achtergrond.
- Voor alleen-tekstboeken is de tijdlijn een opeenvolging van tekstfragmenten zonder audio; navigatie en leesweergave werken volledig.

### 5.4 Audio, tijdlijn en synchronisatie

- Decodeer streamend in een werkthread naar PCM en speel af via `QAudioSink`. Houd een vooruitbuffer en laad de volgende clip vooraf.
- Wissel clips op samplegrenzen zonder hoorbaar gat. Zoek exact naar de opgegeven begintijd en stop exact op de eindtijd. Houd rekening met codec-vertraging en padding, vooral bij MP3.
- Ondersteun pauzeren, hervatten, zoeken binnen de huidige of een andere phrase, en naadloos doorlopen over SMIL- en hoofdstukgrenzen.
- De visuele klok wordt afgeleid van daadwerkelijk afgespeelde frames, gecorrigeerd voor de bufferinhoud, niet van de decodeersnelheid.
- Snelheid 0,5×–3× met behoud van stemhoogte via FFmpeg's `atempo`-filter (zo nodig in ketens). Als snelheidsregeling niet beschikbaar is, blijft 1× werken en wordt de knop met uitleg uitgeschakeld.
- Ondersteun ten minste PCM-WAV, MP2 en MP3. Detecteer niet-ondersteunde codecs, log ze en bied een knop "volgende afspeelbare passage" aan.
- Volume, dempen, slaaptimer (na huidige passage of na een ingestelde tijd) en een foutherstelpad wanneer het audioapparaat verdwijnt of wisselt.
- De afspeelklok en het wisselen van phrase moeten deterministisch testbaar zijn met een gesimuleerde audio-uitgang.

### 5.5 Volgen, markeren en navigeren

- Markeer bij het starten van een phrase het bijbehorende tekstbereik en scroll het alleen in beeld wanneer het buiten het zichtbare gebied valt. Handmatig scrollen schakelt automatisch volgen tijdelijk uit; een knop en sneltoets zetten het weer aan.
- Volgen staat standaard aan voor boeken met gesynchroniseerde tekst en is uitschakelbaar.
- Bij een phrase met meerdere audioclips blijft dezelfde tekst gemarkeerd tot de phrase eindigt.
- Klikken op een tekstblok met bekend ID springt naar de bijbehorende phrase. Een klik op een voetnootlink navigeert naar de voetnoottekst.
- Navigatieboom toont kopniveaus, paginamarkeringen en bijzondere onderdelen, met een duidelijke tekstuele aanduiding naast eventuele iconen.
- Ondersteun: volgende/vorige phrase, volgende/vorige kop, volgende/vorige kop van hetzelfde of hoger niveau, volgende/vorige pagina, direct naar pagina, percentage, tijd, bladwijzer en hoofdstuk.
- Toetsenbord: spatie play/pauze; pijlen voor phrase-stappen; PageUp/PageDown voor grotere sprongen; sneltoetsen voor hoofdstuk, bladwijzer, volgen, snelheid en terug naar bibliotheek. Toon een sneltoetsenoverzicht. Sneltoetsen zijn gedeactiveerd wanneer een tekstveld of de browser focus heeft.
- Sla voortgang regelmatig, bij pauzeren, bij wisselen van hoofdstuk en bij sluiten op als phrase + clip + offset. Bij heropenen wordt de laatste positie aangeboden.

### 5.6 Bibliotheek en coverbeheer

- Bibliotheekweergave met coverraster en lijstweergave, zoeken op titel/auteur, sorteren en "verder lezen".
- Boekdetail met metadata, inhoudstype, duur, importdatum, cover en acties (openen, omslag wijzigen, verwijderen).
- Coverdetectie bij import in deze prioriteit:
  1. duidelijke coverafbeelding in het pakket (naam zoals `cover`, `omslag`, `front` in JPEG/PNG/WebP);
  2. afbeelding die in de titel-XHTML of NCC als omslag naar voren komt;
  3. ingesloten afbeelding in audiometadata (bijvoorbeeld ID3 APIC);
  4. een door de gebruiker gekozen afbeelding;
  5. een lokaal gegenereerde typografische kaart met titel en auteur.
- Toon aanwezige cover art automatisch in bibliotheekraster, detailweergave, info in de lezer en als grote afbeelding bij alleen-audioboeken.
- Bewaar een gekozen omslag als lokale kopie, bij voorkeur vierkant bijgesneden en verkleind voor de bibliotheek. De oorspronkelijke ingebedde omslag blijft herstelbaar via "Oorspronkelijke omslag herstellen".
- Valideer afbeeldingen met `QImageReader`: alleen JPEG, PNG en WebP, met een maximale bestandsgrootte en pixellimiet. SVG wordt niet als omslag geaccepteerd. Hercodeer naar een schoon lokaal formaat, zodat metadata en actieve inhoud verdwijnen.
- Sluit bij verwijderen van een boek de bijbehorende bestanden, notities en cache op; vraag altijd om bevestiging.
- Catalogus, coverpaden, voortgang en bladwijzers staan in SQLite onder `QStandardPaths::AppDataLocation`; tijdelijke downloads en caches onder de cachemap. Gebruik transactionele updates en een schemaversie voor latere migraties.

### 5.7 Interne browser en online bibliotheken

- Eigen sectie "Online bibliotheek" met een `QWebEngineView`, adresbalk, terug, vooruit, vernieuwen, stop en startpagina.
- Startpagina (lokale resource) met duidelijke koppelingen:
  - Passend Lezen: `https://www.passendlezen.nl/`
  - ABC Global Book Service, informatie: `https://www.accessiblebooksconsortium.org/en/globalbooks`
  - ABC Beneficiary Application: `https://www.abcglobalbooks.org/`
- Koppelingen staan centraal en zijn eenvoudig aan te passen wanneer sites van URL veranderen.
- Apart persistent profiel met eigen cookieopslag, zodat de gebruiker bij de officiële site kan inloggen. Sla geen wachtwoorden op in de applicatie en lees geen formuliergegevens mee.
- Sta alleen `http`, `https` en de eigen startpagina toe. Open onbekende schemes niet automatisch. `target=_blank` en nieuwe vensters worden in dezelfde view geopend of netjes geweigerd.
- Weiger cameramicrofoon, locatie, notificaties en andere niet-benodigde permissies. Negeer certificaatfouten nooit.
- Onderschep downloads via het WebEngine-profiel. Bewaar ze eerst in een stagingmap met zichtbare voortgang, breek af en ruim op bij annuleren/fout.
- Bepaal na ontvangst het werkelijke bestandstype aan de hand van inhoud, niet alleen de extensie. Een geldige DAISY 2.02-ZIP wordt geïmporteerd; een ander bestand krijgt een duidelijke melding (bijvoorbeeld "geen bruikbaar DAISY 2.02-bestand") en blijft desgewenst als gewoon bestand bewaard.
- Een download die expliciet voor coverbeheer is gestart, krijgt doel "omslag" en wordt nooit als boek geïmporteerd.
- Test de download- en importstroom tegen een lokale HTTP-testserver; echte toegang tot Passend Lezen en ABC is afhankelijk van accounts en wordt niet geautomatiseerd getest.

### 5.8 Google Afbeeldingen voor cover art

- Vanuit boekdetail en omslagbewerking opent "Omslag zoeken" de interne browser in coverzoekmodus, bij voorkeur als zijpaneel of apart tabblad naast het boek.
- Stel een zoekterm samen uit titel, auteur en taal, bijvoorbeeld `"titel" auteur boekomslag` of `book cover`, en open Google Afbeeldingen met die query. De query wordt pas uitgevoerd na een expliciete gebruikersactie.
- In deze modus biedt het contextmenu op een afbeelding "Als omslag gebruiken" aan. De download loopt via dezelfde browsersessie (cookies en verwijzing), waarna het resultaat als omslagkandidaat wordt behandeld.
- Het contextmenu biedt ook "Bronafbeelding openen". Bij een zichtbare Google-thumbnail waarschuwt de applicatie voor lage resolutie en moedigt zij aan eerst de bronafbeelding te openen.
- Na download volgt een voorbeelddialoog met bijsnijden/positioneren, een knop Opslaan en Annuleren. Opslaan werkt bibliotheek, detail en lezer direct bij.
- Als downloaden via de applicatie door de bronsite wordt geweigerd, kan de gebruiker de afbeelding via normale browserfuncties opslaan en in dezelfde dialoog als lokaal bestand kiezen.
- Meld vóór de eerste zoekactie dat titel en auteur naar Google worden verstuurd. Geen zoekacties of coverdownloads op de achtergrond.
- Respecteer toestemmings- en captchapagina's; er is geen scraping, geen omzeiling en geen automatisch downloaden van zoekresultaten. Verwijder geen watermerken.

## 6. Toegankelijkheid en beveiliging

### Toegankelijkheid

- Elke bediening is met het toetsenbord bereikbaar, met logische tabvolgorde en zichtbare focus.
- Alle knoppen, invoervelden, covers en statusmeldingen hebben toegankelijke namen en rollen. Kleur of een icoon is nooit de enige informatiedrager.
- Volg systeemthema, systeemfont en schaalinstellingen; ondersteun daarnaast hoog contrast en vergrote tekst.
- Schermlezercontrole met Orca/AT-SPI voor de kernscenario's: importeren, boek openen, navigeren, afspelen, markering volgen, omslag wijzigen, browser gebruiken, downloaden en verwijderen.
- De lezer en browser gebruiken gescheiden widgets en logging; de boektekst bevat geen actieve inhoud.
- Een korte, patrolleerbare statusregel kondigt wijzigingen aan zoals "hoofdstuk 3", "gepauzeerd" of "omslag opgeslagen".

### Beveiliging en privacy

- Alle DAISY-bestanden, covers en ZIP's worden als niet-vertrouwd behandeld.
- XML zonder externe resolutie; HTML gesaneerd; boektekst zonder netwerktoegang; afbeeldingen met pixellimiet en veilige formaten.
- WebEngine draait in het eigen Chromium-sandboxproces met gescheiden profiel en minimale permissies. Gebruikersgegevens en catalogus blijven lokaal.
- Logboeken bevatten geen cookies, wachtwoorden of volledige boektekst. Diagnostiek is lokaal en deelbaar zonder gevoelige gegevens.
- Downloadpaden worden binnen staging of een expliciet gekozen map gehouden; geen bestandsnamen uit HTTP-headers vertrouwen.

## 7. Teststrategie

- **Unit:** metadatavelden en verouderde aliassen, klokparser, URI-resolutie, hoofdletterongevoelige lookup, tekstindex, hiërarchie, phrase-tijdlijn, clipplanning, samenstellen zoekterm, coverprioriteit en database-migraties.
- **Integratie:** synthetische DAISY-fixtures voor alle zes typen, meerdere XHTML-documenten, ISO-8859-1/Windows-1252/UTF-8, geneste mappen, backslashes, ontbrekende `clip-end`, meerdere clips per phrase, tekst in `ncc.html`, tekst-only en gedeeltelijke audio, MP2/MP3/WAV, beschadigde bestanden en ZIP's met meerdere boeken.
- **Audioklok:** deterministische tests met een nep-audio-uitgang voor afspelen, pauzeren, zoeken, clipwissels, rate-wijziging en klokcorrectie.
- **Beveiliging:** ZIP-slip, symlinks, zipbom, dubbele entries, externe XML-entiteiten, scriptinjectie in XHTML, netwerkverwijzingen in boektekst, te grote en niet-ondersteunde afbeeldingen, kwaadaardige downloadbestandsnamen.
- **Browser/downloads:** lokale HTTP-server die een geldige DAISY-ZIP, een ongeldige ZIP en afbeeldingen serveert; test downloadannulering, fout, doel "boek" versus "omslag" en automatische import.
- **GUI/accessibiliteit:** Qt Test voor kernflows, handmatige Orca-testlijst en toetsenbord-only testlijst. Offscreen-tests waar WebEngine dat toelaat; anders de browserflows geïsoleerd testen.
- **Echte boeken:** test met legaal verkregen DAISY 2.02-boeken van verschillende producenten zodra de gebruiker die aanlevert. Zonder die bestanden geen claims over volledige dekking van Passend Lezen of ABC-downloads.
- CMake-opties voor tests; alle tests moeten zonder netwerk en zonder echte audiohardware kunnen draaien, met uitzondering van de lokale testserver.

## 8. Fasering en acceptatiecriteria

### Fase 0 — Omgeving en projectskelet

- Controleer beschikbare Qt 6-modules (Widgets, Multimedia, WebEngineWidgets, Sql, Test), CMake, compiler, FFmpeg-ontwikkelbibliotheken en libarchive.
- Leg een minimal bouwbare applicatie en testdoel neer, met duidelijke CMake-foutmeldingen voor ontbrekende verplichte modules.
- Voeg `.gitignore`, README met bouw- en testinstructies en een basisdesktopbestand toe.

**Klaar wanneer:** het project schoon bouwt met de beschikbare toolchain en een minimale Qt Test slaagt.

### Fase 1 — DAISY-kern, import en tijdlijn

- Modellen, pakketresolver, veilige ZIP-import, NCC/SMIL-parser, tekstindex en tijdlijn.
- Diagnostiek per boek en importeren in staging/bibliotheekmap.
- Synthetische fixtures en unit-/securitytests.
- Optioneel een tijdelijke diagnostische CLI of testhelper om een boek samen te vatten; geen tijdelijke code in de eindarchitectuur laten staan.

**Klaar wanneer:** fixtureboeken van alle zes typen worden ingelezen, de juiste navigatie en phrases opleveren en kwaadaardige archieven veilig worden geweigerd.

### Fase 2 — Speler, lezer en navigatie

- FFmpeg-decoder en `QAudioSink`-uitvoer, tijdlijnplanner, klok, vooruitbuffer, naadloze wissels, snelheid, volume en slaaptimer.
- Hoofdvenster met bibliotheek-, lezer- en online-sectie; lezer met tekstweergave, markering, auto-scroll, klik-naar-afspelen, navigatieboom, transport en bladwijzers.
- Voortgang opslaan en hervatten.
- Alle inhoudstypen bruikbaar; duidelijke meldingen voor ontbrekende audio, tekst of niet-ondersteunde codecs.

**Klaar wanneer:** een volledig DAISY 2.02-boek met tekst en audio kan worden afgespeeld, de juiste passage gemarkeerd blijft en navigatie en hervatten betrouwbaar werken. Alleen-tekst en alleen-audio werken eveneens.

### Fase 3 — Bibliotheek, catalogus en cover art

- SQLite-catalogus, import via knop, drag-and-drop, opdrachtregel en "Openen met".
- Bibliotheekraster/-lijst, zoeken, sorteren, detailweergave en verwijderen.
- Automatische coverdetectie, gegenereerde fallback, lokaal gekozen omslag, bijsnijden en herstellen.
- Cover zichtbaar in alle relevante weergaven.

**Klaar wanneer:** boeken en ZIP's te importeren en te beheren zijn, aanwezige covers automatisch verschijnen en een gekozen cover direct in bibliotheek en lezer wordt getoond.

### Fase 4 — Online bibliotheek, browser, downloads en Google Afbeeldingen

- Interne browser met startpagina, adresbalk, navigatie, profiel, permissiebeleid en downloadbeheer.
- Automatische import van geldige DAISY-ZIP-downloads met staging en foutmeldingen.
- Coverzoekmodus met Google Afbeeldingen, contextmenu-actie, bronafbeelding openen, download via browsersessie, voorbeeld/bijsnijden en toepassen.
- Lokale HTTP-testserver voor downloadtests.

**Klaar wanneer:** links naar Passend Lezen en ABC in de app te openen zijn, een via de browser gedownloade DAISY-ZIP automatisch in de bibliotheek belandt en een via Google Afbeeldingen gekozen afbeelding als omslag kan worden opgeslagen. De echte sites blijven afhankelijk van accounts en handmatige controle.

### Fase 5 — Afronding, toegankelijkheid en distributie

- Orca-test, toetsenbord-only test, contrast- en schaalcontrole.
- Foutscenario's, prestaties bij grote boeken, opruimen van staging/cache.
- Desktopintegratie, pictogram, documentatie voor gebruikers en bouwers.
- Flatpak-manifest en buildinstructies; AppImage of distropakketten alleen als de omgeving dat praktisch maakt.

**Klaar wanneer:** de kernscenario's aantoonbaar werken, de testsuite slaagt en een deelbare build of ten minste een reproduceerbare verpakking en handleiding aanwezig is.

## 9. Werkafspraken voor de uitvoering

- Werk per fase en houd de applicatie na iedere fase bouwbaar en testbaar.
- Los eerst echte blokkades in de beschikbare omgeving op; laat ontbrekende optionele tools zoals Flatpak geen blokkade zijn voor de broncode en tests.
- Geen functionaliteit nabootsen met alleen een scherm: parsers, audio, browserdownloads en coverflow moeten echt werken of duidelijk als niet-beschikbaar worden gemeld.
- Leg afwijkingen van dit plan en bekende beperkingen vast in de README of een kort statusdocument.
- Claim geen volledige compatibiliteit met Passend Lezen, ABC of alle DAISY 2.02-producties zonder testmateriaal en handmatige verificatie.
