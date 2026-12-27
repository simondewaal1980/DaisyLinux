import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import QtWebEngine
import org.daisylinux 1.0

ApplicationWindow {
    id: root
    visible: true
    width: 1280
    height: 860
    minimumWidth: 960
    minimumHeight: 640
    title: (backend.windowTitle && backend.windowTitle.length > 0)
           ? backend.windowTitle : "DaisyLinux — DAISY 2.02-speler"
    color: Theme.window

    palette.window: Theme.window
    palette.windowText: Theme.ink
    palette.base: Theme.inputBg
    palette.alternateBase: Theme.surfaceSoft
    palette.text: Theme.ink
    palette.button: Theme.inputBg
    palette.buttonText: Theme.ink
    palette.light: Theme.surfaceSoft
    palette.midlight: Theme.surfaceSoft
    palette.mid: Theme.border
    palette.dark: Theme.inkSoft
    palette.shadow: "#000000"
    palette.highlight: Theme.highlight
    palette.highlightedText: Theme.onAccentText
    palette.toolTipBase: Theme.surface
    palette.toolTipText: Theme.ink
    palette.placeholderText: Theme.muted
    palette.link: Theme.accent
    palette.linkVisited: Theme.accent

    Backend { id: backend }
    Binding { target: Theme; property: "mode"; value: backend.theme }

    // ------------------------------------------------------------------
    // Data model state (parsed from backend JSON properties)
    // ------------------------------------------------------------------
    property var libraryBooks: []
    property var shownBooks: []
    property string selectedBookId: ""
    property var selectedBook: ({})
    property var readerMeta: ({ open: false })
    property var navNodes: []
    property var bookmarks: []
    property var playback: ({})
    property var coverState: ({})
    property var downloads: []
    property int sleepSelection: 0
    property var browserProfile: null
    property bool pendingCoverDownload: false
    property bool smokeOpened: false
    property var choiceTitles: []
    property var choiceSelected: []
    property string deleteBookId: ""
    property bool anyModal: alertDialog.opened || choiceDialog.opened || deleteSourceDialog.opened
                             || progressDialog.opened || coverPreviewDialog.opened
                             || coverNoticeDialog.opened || deleteBookDialog.opened
                             || readerSettingsDialog.opened || warningsDialog.opened
                             || shortcutsDialog.opened || aboutDialog.opened
                             || externalLinkDialog.opened

    function safeParse(text, fallback) {
        try {
            var value = JSON.parse(text || "");
            return (value === undefined || value === null) ? fallback : value;
        } catch (e) {
            return fallback;
        }
    }

    function urlToPath(value) {
        var s = String(value);
        if (s.indexOf("file://") === 0) {
            try { return decodeURIComponent(s.substring(7)); } catch (e) { return s.substring(7); }
        }
        return s;
    }

    function isHttpBrowserUrl(value) {
        var s = String(value || "");
        return s.indexOf("http://") === 0 || s.indexOf("https://") === 0;
    }

    function isDataImageUrl(value) {
        var s = String(value || "").toLowerCase();
        return s.indexOf("data:image/") === 0;
    }

    function isCoverImageUrl(value) {
        return isHttpBrowserUrl(value) || isDataImageUrl(value);
    }

    function isAllowedBrowserUrl(value) {
        var s = String(value || "");
        if (s === "about:blank" || s.indexOf("daisy-start://home") === 0) return true;
        if (s.indexOf("http://") === 0 || s.indexOf("https://") === 0) return true;
        var start = String(backend.startPageFileUrl || "");
        if (start.length > 0) {
            var baseUrl = s.split("#")[0].split("?")[0];
            var baseStart = start.split("#")[0].split("?")[0];
            if (baseUrl === baseStart) return true;
        }
        return false;
    }

    function openCoverSourceImage(mediaUrl, linkUrl) {
        var source = backend.resolveSourceImageUrl(linkUrl || "", mediaUrl || "");
        if (source && source.length > 0 && isHttpBrowserUrl(source)) {
            webView.url = source;
            backend.reportBrowserMessage("Bronafbeelding geopend.");
        } else {
            backend.reportBrowserMessage("Geen bronafbeelding gevonden. Open de afbeelding via Google of gebruik de afbeelding als omslag.");
        }
    }

    function startBrowserCoverDownload(mediaUrl) {
        if (!isCoverImageUrl(mediaUrl)) {
            backend.reportBrowserMessage("Deze afbeeldingskoppeling is niet toegestaan (alleen afbeeldingen via http, https of data).");
            return;
        }
        pendingCoverDownload = true;
        coverDownloadPurposeTimer.restart();
        webView.triggerWebAction(WebEngineView.DownloadImageToDisk);
    }

    function requestCoverFromBrowser(mediaUrl, linkUrl) {
        if (!isCoverImageUrl(mediaUrl)) {
            backend.reportBrowserMessage("Deze afbeeldingskoppeling is niet toegestaan (alleen afbeeldingen via http, https of data).");
            return;
        }
        if (backend.isLikelyGoogleThumbnail(mediaUrl)) {
            coverLowResDialog.mediaUrl = mediaUrl;
            coverLowResDialog.linkUrl = isHttpBrowserUrl(linkUrl) ? linkUrl : "";
            coverLowResDialog.open();
        } else {
            startBrowserCoverDownload(mediaUrl);
        }
    }

    function findBook(id) {
        for (var i = 0; i < libraryBooks.length; ++i) {
            if (libraryBooks[i].id === id) return libraryBooks[i];
        }
        return null;
    }

    function selectBook(id) {
        selectedBookId = id;
        var found = findBook(id);
        selectedBook = found ? found : {};
    }

    function reloadLibrary() {
        libraryBooks = safeParse(backend.libraryJson, []);
        var found = findBook(selectedBookId);
        if (found) {
            selectedBook = found;
        } else if (libraryBooks.length > 0) {
            selectBook(libraryBooks[0].id);
        } else {
            selectBook("");
        }
        refreshShown();
    }

    function refreshShown() {
        var q = searchField ? (searchField.text || "").toLowerCase() : "";
        var arr = [];
        for (var i = 0; i < libraryBooks.length; ++i) {
            var b = libraryBooks[i];
            if (q === "" || String(b.title).toLowerCase().indexOf(q) >= 0
                || String(b.author).toLowerCase().indexOf(q) >= 0
                || String(b.meta).toLowerCase().indexOf(q) >= 0) {
                arr.push(b);
            }
        }
        var sortMode = sortCombo ? sortCombo.currentIndex : 0;
        arr.sort(function(a, b) {
            var x, y;
            if (sortMode === 1) { x = a.author; y = b.author; }
            else if (sortMode === 2) { x = a.type; y = b.type; }
            else if (sortMode === 3) { x = a.id; y = b.id; }
            else { x = a.title; y = b.title; }
            return String(x).localeCompare(String(y), "nl", { numeric: true, sensitivity: "base" });
        });
        shownBooks = arr;
    }

    property string lastReaderBookId: ""
    function reloadReaderMeta() {
        readerMeta = safeParse(backend.readerMetaJson, { open: false });
        var id = readerMeta.open ? (readerMeta.bookId || "") : "";
        if (id !== lastReaderBookId) {
            lastReaderBookId = id;
            sleepSelection = 0;
            if (id.length > 0) Qt.callLater(scrollToHighlight);
        }
    }

    function reloadNav() {
        navNodes = safeParse(backend.readerNavJson, []);
    }

    function reloadBookmarks() {
        bookmarks = safeParse(backend.readerBookmarksJson, []);
    }

    function reloadPlayback() {
        var previous = playback || {};
        playback = safeParse(backend.playbackJson, {});
        if (playback.sleepAfterPhrase === true) {
            if (sleepSelection !== 1) sleepSelection = 1;
        } else if (!playback.sleepStatus || playback.sleepStatus.length === 0) {
            if (sleepSelection !== 0) sleepSelection = 0;
        }
        if (readerMeta.open && playback.phraseIndex !== previous.phraseIndex
            && readerMeta.followEnabled) {
            scrollToHighlight();
        }
    }

    function scrollToHighlight() {
        if (!readerMeta.open || !readerMeta.hasText || !playback.hasHighlight) return;
        if (!textScroll.contentItem || !readerText) return;
        var contentHeight = Math.max(readerText.contentHeight, 1);
        var target = playback.highlightFraction * contentHeight - textScroll.height * 0.35;
        textScroll.contentItem.contentY = Math.max(0, Math.min(target, Math.max(0, contentHeight - textScroll.height)));
    }

    function focusReaderRange(start, end, select) {
        if (!readerText || !textScroll || !textScroll.contentItem) return;
        var len = readerText.length;
        var s = Math.max(0, Math.min(start, len));
        var e = Math.max(s, Math.min(end, len));
        if (select) {
            if (e > s) readerText.select(s, e); else readerText.deselect();
        } else {
            readerText.deselect();
        }
        if (len <= 0) return;
        var rect = readerText.positionToRectangle(Math.min(s, Math.max(0, len - 1)));
        var contentHeight = Math.max(readerText.contentHeight, 1);
        var target = rect.y - textScroll.height * 0.35;
        textScroll.contentItem.contentY = Math.max(0, Math.min(target, Math.max(0, contentHeight - textScroll.height)));
    }

    function reloadCoverState() {
        coverState = safeParse(backend.coverJson, {});
        if (coverState.previewVisible && !coverPreviewDialog.opened) {
            coverZoomSlider.value = 1.0;
            coverPanXSlider.value = 0.0;
            coverPanYSlider.value = 0.0;
            coverPreviewDialog.open();
        } else if (!coverState.previewVisible && coverPreviewDialog.opened) {
            coverPreviewDialog.close();
        }
        if (coverState.noticePending && !coverNoticeDialog.opened) {
            coverNoticeDialog.open();
        } else if (!coverState.noticePending && coverNoticeDialog.opened) {
            coverNoticeDialog.close();
        }
        if (coverState.active !== true && coverLowResDialog.opened) {
            coverLowResDialog.close();
        }
    }

    function reloadDownloads() {
        downloads = safeParse(backend.downloadsJson, []);
    }

    function warningCountFor(book) {
        return (book && book.warnings) ? book.warnings.length : 0;
    }

    function stateLabel(state) {
        if (state === "active") return "Bezig";
        if (state === "completed") return "Voltooid";
        if (state === "cancelled") return "Geannuleerd";
        if (state === "failed") return "Mislukt";
        return state;
    }

    function openCoverFileDialog(bookId) {
        coverFileDialog.bookId = bookId;
        coverFileDialog.open();
    }

    // ------------------------------------------------------------------
    // Dialogs (declared early so shortcuts can reference them)
    // ------------------------------------------------------------------
    FileDialog {
        id: zipImportDialog
        title: "ZIP-archief importeren"
        nameFilters: ["ZIP-archieven (*.zip)", "Alle bestanden (*)"]
        onAccepted: backend.importPaths([urlToPath(selectedFile)])
    }

    FolderDialog {
        id: directoryImportDialog
        title: "Map of gemount medium importeren"
        onAccepted: backend.importPaths([urlToPath(selectedFolder)])
    }

    FileDialog {
        id: coverFileDialog
        property string bookId: ""
        title: "Omslagafbeelding kiezen"
        nameFilters: ["Afbeeldingen (*.png *.jpg *.jpeg *.webp)", "Alle bestanden (*)"]
        onAccepted: backend.previewCoverFile(coverFileDialog.bookId, urlToPath(selectedFile))
    }

    Dialog {
        id: alertDialog
        modal: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(540, root.width - 60)
        title: backend.alertTitle
        onAccepted: backend.closeAlert()
        onRejected: backend.closeAlert()
        footer: DialogButtonBox {
            Button {
                text: "Oké"
                highlighted: true
                onClicked: alertDialog.accept()
            }
        }
        contentItem: Label {
            text: backend.alertText
            wrapMode: Text.Wrap
            color: Theme.ink
            padding: 12
            Accessible.name: backend.alertText
        }
    }

    Dialog {
        id: externalLinkDialog
        modal: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(560, root.width - 60)
        title: "Externe koppeling openen"
        footer: DialogButtonBox {
            Button {
                text: "Annuleren"
                Accessible.name: "Externe koppeling niet openen"
                onClicked: { externalLinkDialog.close(); backend.answerExternalLinkPrompt(false); }
            }
            Button {
                text: "Openen"
                highlighted: true
                Accessible.name: "Externe koppeling in de interne browser openen"
                onClicked: { externalLinkDialog.close(); backend.answerExternalLinkPrompt(true); }
            }
        }
        contentItem: Label {
            text: "Deze tekst bevat een koppeling naar een externe website:\n\n"
                  + backend.externalLinkUrl
                  + "\n\nWilt u deze koppeling openen in de interne browser?"
            wrapMode: Text.Wrap
            color: Theme.ink
            padding: 12
        }
    }

    Dialog {
        id: deleteBookDialog
        modal: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(480, root.width - 60)
        title: "Boek verwijderen"
        onAccepted: {
            if (deleteBookId.length > 0) backend.deleteBook(deleteBookId);
        }
        footer: DialogButtonBox {
            Button {
                text: "Annuleren"
                onClicked: deleteBookDialog.reject()
            }
            Button {
                text: "Verwijderen"
                onClicked: deleteBookDialog.accept()
            }
        }
        contentItem: Label {
            text: "Weet u zeker dat u dit boek en de bijbehorende bestanden en omslag wilt verwijderen?"
            wrapMode: Text.Wrap
            color: Theme.ink
            padding: 12
        }
    }

    Dialog {
        id: deleteSourceDialog
        modal: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(560, root.width - 60)
        title: "Bronarchief verwijderen?"
        footer: DialogButtonBox {
            Button {
                text: "Bewaren"
                Accessible.name: "Bronarchief bewaren"
                onClicked: { deleteSourceDialog.close(); backend.answerDeleteSourceZip(false); }
            }
            Button {
                text: "Verwijderen"
                Accessible.name: "Bronarchief verwijderen"
                onClicked: { deleteSourceDialog.close(); backend.answerDeleteSourceZip(true); }
            }
        }
        contentItem: Label {
            text: "Het boek is geïmporteerd en uitgepakt in de bibliotheek.\n\nBronarchief:\n"
                  + backend.deletePromptPath + "\n\nMag dit oorspronkelijke ZIP-bestand verwijderd worden?"
            wrapMode: Text.Wrap
            color: Theme.ink
            padding: 12
        }
    }

    Dialog {
        id: progressDialog
        modal: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(560, root.width - 60)
        title: "Verder lezen?"
        footer: DialogButtonBox {
            Button {
                text: "Begin opnieuw"
                Accessible.name: "Boek vanaf het begin openen"
                onClicked: { progressDialog.close(); backend.answerProgressPrompt(false); }
            }
            Button {
                text: "Verder lezen"
                highlighted: true
                Accessible.name: "Verder lezen vanaf bewaarde positie"
                onClicked: { progressDialog.close(); backend.answerProgressPrompt(true); }
            }
        }
        contentItem: Label {
            text: backend.progressPromptText
            wrapMode: Text.Wrap
            color: Theme.ink
            padding: 12
        }
    }

    Dialog {
        id: choiceDialog
        modal: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(560, root.width - 60)
        title: "Meerdere boeken gevonden"
        footer: DialogButtonBox {
            Button {
                text: "Annuleren"
                onClicked: { choiceDialog.close(); backend.cancelImportChoice(); }
            }
            Button {
                text: "Importeren"
                highlighted: true
                enabled: choiceSelected.length > 0
                onClicked: {
                    choiceDialog.close();
                    backend.confirmImportChoice(choiceSelected.join(","));
                }
            }
        }
        contentItem: ColumnLayout {
            spacing: 8
            Label {
                Layout.fillWidth: true
                text: "Kies welk boek of welke boeken u wilt importeren:"
                color: Theme.ink
                wrapMode: Text.Wrap
            }
            ScrollView {
                id: choiceScroll
                Layout.fillWidth: true
                implicitHeight: Math.min(300, Math.max(40, choiceColumn.implicitHeight))
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ColumnLayout {
                    id: choiceColumn
                    width: choiceScroll.availableWidth
                    spacing: 4
                    Repeater {
                        model: choiceTitles
                        CheckBox {
                            Layout.fillWidth: true
                            text: modelData
                            checked: choiceSelected.indexOf(index) >= 0
                            Accessible.name: modelData
                            onToggled: {
                                var arr = choiceSelected.slice();
                                var pos = arr.indexOf(index);
                                if (checked && pos < 0) arr.push(index);
                                if (!checked && pos >= 0) arr.splice(pos, 1);
                                arr.sort(function(a, b) { return a - b; });
                                choiceSelected = arr;
                            }
                        }
                    }
                }
            }
        }
    }

    Dialog {
        id: coverNoticeDialog
        modal: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(600, root.width - 60)
        title: "Omslag zoeken via Google Afbeeldingen"
        footer: DialogButtonBox {
            Button {
                text: "Annuleren"
                onClicked: { coverNoticeDialog.close(); backend.stopCoverSearch(); }
            }
            Button {
                text: "Akkoord en zoeken"
                highlighted: true
                onClicked: { coverNoticeDialog.close(); backend.confirmCoverSearchNotice(); }
            }
        }
        contentItem: Label {
            text: coverState.noticeText || ""
            wrapMode: Text.Wrap
            color: Theme.ink
            padding: 12
        }
    }

    Dialog {
        id: coverLowResDialog
        property string mediaUrl: ""
        property string linkUrl: ""
        modal: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(560, root.width - 60)
        title: "Lage resolutie"
        footer: DialogButtonBox {
            Button {
                text: "Bronafbeelding openen"
                highlighted: true
                onClicked: {
                    coverLowResDialog.close();
                    root.openCoverSourceImage(coverLowResDialog.mediaUrl, coverLowResDialog.linkUrl);
                }
            }
            Button {
                text: "Toch gebruiken"
                onClicked: {
                    coverLowResDialog.close();
                    root.startBrowserCoverDownload(coverLowResDialog.mediaUrl);
                }
            }
            Button {
                text: "Annuleren"
                onClicked: coverLowResDialog.close()
            }
        }
        contentItem: Label {
            text: "Dit is waarschijnlijk een lage-resolutie Google-thumbnail. Voor een scherpe omslag kunt u beter eerst de bronafbeelding openen en die als omslag gebruiken."
            wrapMode: Text.Wrap
            color: Theme.ink
            padding: 12
        }
    }

    Dialog {
        id: coverPreviewDialog
        modal: true
        anchors.centerIn: Overlay.overlay
        width: 520
        title: "Omslag aanpassen" + ((coverState.previewTitle && coverState.previewTitle.length > 0)
                                     ? " — " + coverState.previewTitle : "")
        footer: DialogButtonBox {
            Button {
                text: "Centreren"
                onClicked: { coverZoomSlider.value = 1.0; coverPanXSlider.value = 0.0; coverPanYSlider.value = 0.0; }
            }
            Button {
                text: "Annuleren"
                onClicked: { coverPreviewDialog.close(); backend.cancelCoverPreview(); }
            }
            Button {
                text: "Toepassen"
                highlighted: true
                onClicked: {
                    backend.applyCoverPreview(coverZoomSlider.value, coverPanXSlider.value, coverPanYSlider.value);
                }
            }
        }
        contentItem: ColumnLayout {
            spacing: 10
            Item {
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredWidth: 360
                Layout.preferredHeight: 360
                clip: true
                Rectangle { anchors.fill: parent; color: Theme.surfaceSoft; radius: 6 }
                Image {
                    id: coverPreviewImage
                    anchors.fill: parent
                    source: coverState.previewSourceUrl || ""
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                    scale: coverZoomSlider.value
                    transformOrigin: Item.Center
                    x: coverPanXSlider.value * (width * (Math.max(1, coverZoomSlider.value) - 1) * 0.5 + 40)
                    y: coverPanYSlider.value * (height * (Math.max(1, coverZoomSlider.value) - 1) * 0.5 + 40)
                    Accessible.name: "Voorbeeld van de omslag"
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: "Zoom"; color: Theme.ink; Layout.preferredWidth: 86 }
                Slider { id: coverZoomSlider; Layout.fillWidth: true; from: 1.0; to: 3.0; stepSize: 0.05; value: 1.0 }
                Label { text: Math.round(coverZoomSlider.value * 100) + "%"; color: Theme.ink; Layout.preferredWidth: 56 }
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: "Horizontaal"; color: Theme.ink; Layout.preferredWidth: 86 }
                Slider { id: coverPanXSlider; Layout.fillWidth: true; from: -1.0; to: 1.0; stepSize: 0.05; value: 0.0 }
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: "Verticaal"; color: Theme.ink; Layout.preferredWidth: 86 }
                Slider { id: coverPanYSlider; Layout.fillWidth: true; from: -1.0; to: 1.0; stepSize: 0.05; value: 0.0 }
            }
        }
    }

    Dialog {
        id: readerSettingsDialog
        modal: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(520, root.width - 60)
        title: "Lezerinstellingen"
        footer: DialogButtonBox {
            Button {
                text: "Sluiten"
                highlighted: true
                onClicked: readerSettingsDialog.accept()
            }
        }
        contentItem: ColumnLayout {
            spacing: 8
            Label {
                text: "Lettergrootte: " + Math.round(readerMeta.theme ? readerMeta.theme.fontSize : 18) + " pt"
                color: Theme.ink
            }
            Slider {
                id: fontSizeSlider
                Layout.fillWidth: true
                from: 9; to: 48; stepSize: 1
                onMoved: backend.setReaderFontSize(Math.round(value))
            }
            Binding {
                target: fontSizeSlider
                property: "value"
                value: readerMeta.theme ? readerMeta.theme.fontSize : 18
                when: !fontSizeSlider.pressed
                restoreMode: Binding.RestoreBindingOrValue
            }
            Label {
                text: "Regelhoogte: " + (readerMeta.theme ? Number(readerMeta.theme.lineHeight).toFixed(2) : "1.50")
                color: Theme.ink
            }
            Slider {
                id: lineHeightSlider
                Layout.fillWidth: true
                from: 1.0; to: 3.0; stepSize: 0.05
                onMoved: backend.setReaderLineHeight(value)
            }
            Binding {
                target: lineHeightSlider
                property: "value"
                value: readerMeta.theme ? readerMeta.theme.lineHeight : 1.5
                when: !lineHeightSlider.pressed
                restoreMode: Binding.RestoreBindingOrValue
            }
            Label {
                text: "Kolombreedte: " + (readerMeta.theme ? readerMeta.theme.columnWidth : 720) + " px"
                color: Theme.ink
            }
            Slider {
                id: columnWidthSlider
                Layout.fillWidth: true
                from: 300; to: 2000; stepSize: 20
                onMoved: backend.setReaderColumnWidth(Math.round(value))
            }
            Binding {
                target: columnWidthSlider
                property: "value"
                value: readerMeta.theme ? Math.max(300, readerMeta.theme.columnWidth) : 720
                when: !columnWidthSlider.pressed
                restoreMode: Binding.RestoreBindingOrValue
            }
            RowLayout {
                Label { text: "Tekstkleur"; color: Theme.ink }
                TextField {
                    id: readerTextColorField
                    Layout.preferredWidth: 130
                    text: readerMeta.theme ? readerMeta.theme.textColor : "#111111"
                    onEditingFinished: backend.setReaderColors(readerTextColorField.text, readerBgColorField.text)
                }
                Label { text: "Achtergrond"; color: Theme.ink }
                TextField {
                    id: readerBgColorField
                    Layout.preferredWidth: 130
                    text: readerMeta.theme ? readerMeta.theme.backgroundColor : "#faf8f3"
                    onEditingFinished: backend.setReaderColors(readerTextColorField.text, readerBgColorField.text)
                }
            }
            CheckBox {
                text: "Hoog contrast"
                checked: readerMeta.theme ? readerMeta.theme.highContrast : false
                onToggled: backend.setReaderHighContrast(checked)
            }
            Button {
                text: "Standaardwaarden herstellen"
                onClicked: backend.resetReaderTheme()
            }
        }
    }

    Dialog {
        id: warningsDialog
        modal: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(640, root.width - 60)
        title: "Waarschuwingen bij dit boek"
        footer: DialogButtonBox {
            Button {
                text: "Sluiten"
                highlighted: true
                onClicked: warningsDialog.accept()
            }
        }
        contentItem: ScrollView {
            id: warningsScroll
            implicitWidth: 560
            implicitHeight: 320
            clip: true
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            Label {
                width: warningsScroll.availableWidth
                text: readerMeta.warningText || ""
                wrapMode: Text.Wrap
                color: Theme.ink
                Accessible.name: readerMeta.warningText || ""
            }
        }
    }

    Dialog {
        id: shortcutsDialog
        modal: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(620, root.width - 60)
        title: "Sneltoetsen in de lezer"
        footer: DialogButtonBox {
            Button {
                text: "Sluiten"
                highlighted: true
                onClicked: shortcutsDialog.accept()
            }
        }
        contentItem: ColumnLayout {
            spacing: 4
            Repeater {
                model: [
                    ["Spatie", "Afspelen / pauzeren"],
                    ["Pijlen links/rechts (en omlaag/omhoog)", "Vorige / volgende passage"],
                    ["PageUp / PageDown", "Vorige / volgende kop"],
                    ["Ctrl+PageUp / Ctrl+PageDown", "Vorige / volgende pagina"],
                    ["Shift+PageUp / Shift+PageDown", "Kop van hetzelfde of hoger niveau"],
                    ["Alt+Pijl links / Alt+Pijl rechts", "Tijdsprong terug / vooruit"],
                    ["B", "Handmatige bladwijzer toevoegen"],
                    ["F", "Tekst volgen aan/uit"],
                    ["[ en ]", "Snelheid verlagen / verhogen"],
                    ["M", "Dempen aan/uit"],
                    ["Escape", "Terug naar de bibliotheek"],
                    ["Ctrl+1 / Ctrl+2 / Ctrl+3", "Bibliotheek / Lezer / Online bibliotheek"],
                    ["F1", "Dit overzicht"]
                ]
                RowLayout {
                    Layout.fillWidth: true
                    Label { text: modelData[0]; color: Theme.ink; font.bold: true; Layout.preferredWidth: 250 }
                    Label { text: modelData[1]; color: Theme.inkSoft; Layout.fillWidth: true; wrapMode: Text.Wrap }
                }
            }
        }
    }

    Dialog {
        id: aboutDialog
        modal: true
        anchors.centerIn: Overlay.overlay
        width: Math.min(560, root.width - 60)
        title: "Over DaisyLinux"
        footer: DialogButtonBox {
            Button {
                text: "Sluiten"
                highlighted: true
                onClicked: aboutDialog.accept()
            }
        }
        contentItem: Label {
            text: "<h3>DaisyLinux 1.0.0</h3><p>Toegankelijke offline DAISY 2.02-speler voor Linux, geschreven in Rust met Qt 6/CXX-Qt en QML.</p><p>Ondersteunt alle zes DAISY 2.02-inhoudstypen, gesynchroniseerde tekst, navigatie, bladwijzers, een bibliotheek met omslagen, een interne browser voor online bibliotheken en optioneel zoeken naar omslagen via Google Afbeeldingen.</p><p>Boektekst bevat geen actieve inhoud en boekbestanden worden als niet-vertrouwd verwerkt. De applicatie omzeilt geen DRM of blokkades en bewaart geen wachtwoorden.</p>"
            textFormat: Text.RichText
            wrapMode: Text.Wrap
            color: Theme.ink
            padding: 12
        }
    }

    // ------------------------------------------------------------------
    // Menubalk, tabs en statusbalk
    // ------------------------------------------------------------------
    menuBar: MenuBar {
        Menu {
            title: "&Bestand"
            MenuItem { text: "Importeer bestand (ZIP)..."; onTriggered: zipImportDialog.open() }
            MenuItem { text: "Importeer map of gemount medium..."; onTriggered: directoryImportDialog.open() }
            MenuSeparator {}
            MenuItem { text: "Afsluiten"; onTriggered: Qt.quit() }
        }
        Menu {
            title: "&Weergave"
            MenuItem { text: "Bibliotheek"; onTriggered: tabBar.currentIndex = 0 }
            MenuItem { text: "Lezer"; onTriggered: tabBar.currentIndex = 1 }
            MenuItem { text: "Online bibliotheek"; onTriggered: tabBar.currentIndex = 2 }
            MenuSeparator {}
            Menu {
                title: "Thema"
                MenuItem { text: "Systeemthema volgen"; checkable: true; checked: backend.theme === "system"; onTriggered: backend.applyTheme("system") }
                MenuItem { text: "Licht thema"; checkable: true; checked: backend.theme === "light"; onTriggered: backend.applyTheme("light") }
                MenuItem { text: "Donkere modus"; checkable: true; checked: backend.theme === "dark"; onTriggered: backend.applyTheme("dark") }
            }
            MenuItem { text: "Lezerinstellingen..."; onTriggered: readerSettingsDialog.open() }
        }
        Menu {
            title: "&Help"
            MenuItem { text: "Sneltoetsen"; onTriggered: shortcutsDialog.open() }
            MenuItem { text: "Over DaisyLinux"; onTriggered: aboutDialog.open() }
        }
    }

    header: TabBar {
        id: tabBar
        width: parent.width
        currentIndex: 0
        onCurrentIndexChanged: backend.tabChanged(currentIndex)
        TabButton { text: "Bibliotheek"; width: 220; Accessible.name: "Bibliotheek" }
        TabButton { text: "Lezer"; width: 220; Accessible.name: "Lezer" }
        TabButton { text: "Online bibliotheek"; width: 240; Accessible.name: "Online bibliotheek" }
    }

    footer: Rectangle {
        height: 30
        color: Theme.surfaceSoft
        Label {
            anchors.fill: parent
            anchors.leftMargin: 10
            anchors.rightMargin: 10
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
            text: backend.statusMessage
            color: Theme.ink
            Accessible.role: Accessible.StatusBar
            Accessible.name: "Status: " + backend.statusMessage
        }
    }

    // ------------------------------------------------------------------
    // Hoofdinhoud
    // ------------------------------------------------------------------
    StackLayout {
        anchors.fill: parent
        currentIndex: tabBar.currentIndex

        // ============================ BIBLIOTHEEK ============================
        Item {
            id: libraryPage
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 12
                spacing: 10

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Button {
                        text: "Importeer bestand (ZIP)..."
                        Accessible.name: "ZIP-archief importeren"
                        onClicked: zipImportDialog.open()
                    }
                    Button {
                        text: "Importeer map..."
                        Accessible.name: "Map of gemount medium importeren"
                        onClicked: directoryImportDialog.open()
                    }
                    Button {
                        text: "Verder lezen"
                        visible: backend.lastBookId.length > 0
                        enabled: backend.lastBookId.length > 0 && findBook(backend.lastBookId) !== null
                        Accessible.name: "Verder lezen in laatst gelezen boek"
                        onClicked: backend.openBook(backend.lastBookId, true)
                    }
                    TextField {
                        id: searchField
                        Layout.fillWidth: true
                        placeholderText: "Zoeken op titel, auteur of type..."
                        Accessible.name: "Bibliotheek doorzoeken"
                        onTextChanged: refreshShown()
                    }
                    ComboBox {
                        id: sortCombo
                        model: ["Titel", "Auteur", "Type", "ID"]
                        Accessible.name: "Sorteren"
                        onCurrentIndexChanged: refreshShown()
                    }
                    ComboBox {
                        id: viewCombo
                        model: ["Raster", "Lijst"]
                        Accessible.name: "Weergavemodus"
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 12

                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        Label {
                            anchors.centerIn: parent
                            visible: shownBooks.length === 0
                            text: libraryBooks.length === 0
                                  ? "De bibliotheek is leeg. Importeer een DAISY 2.02-boek (map of ZIP) om te beginnen."
                                  : "Geen boeken gevonden voor deze zoekopdracht."
                            color: Theme.muted
                            wrapMode: Text.Wrap
                            width: parent.width * 0.7
                            horizontalAlignment: Text.AlignHCenter
                        }

                        GridView {
                            id: gridView
                            anchors.fill: parent
                            visible: viewCombo.currentIndex === 0
                            clip: true
                            model: shownBooks
                            cellWidth: 196
                            cellHeight: 268
                            focus: true
                            keyNavigationWraps: false
                            Keys.onReturnPressed: function(event) {
                                if (currentIndex >= 0 && currentIndex < shownBooks.length) {
                                    backend.openBook(shownBooks[currentIndex].id, false);
                                }
                                event.accepted = true;
                            }
                            delegate: Item {
                                width: gridView.cellWidth
                                height: gridView.cellHeight
                                property var book: modelData
                                Rectangle {
                                    anchors.fill: parent
                                    anchors.margins: 6
                                    radius: 8
                                    color: (selectedBookId === book.id) ? Theme.accentSoft : Theme.surface
                                    border.color: (selectedBookId === book.id) ? Theme.accent : Theme.border
                                    border.width: (selectedBookId === book.id) ? 2 : 1
                                    ColumnLayout {
                                        anchors.fill: parent
                                        anchors.margins: 8
                                        spacing: 4
                                        Rectangle {
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: 166
                                            color: Theme.surfaceSoft
                                            radius: 4
                                            clip: true
                                            Image {
                                                id: gridCover
                                                anchors.fill: parent
                                                source: book.coverUrl || ""
                                                fillMode: Image.PreserveAspectFit
                                                asynchronous: true
                                                cache: true
                                            }
                                            Label {
                                                anchors.centerIn: parent
                                                visible: gridCover.status !== Image.Ready
                                                text: book.title
                                                width: parent.width - 16
                                                horizontalAlignment: Text.AlignHCenter
                                                wrapMode: Text.Wrap
                                                color: Theme.ink
                                            }
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            text: book.title
                                            font.bold: true
                                            color: Theme.ink
                                            elide: Text.ElideRight
                                            maximumLineCount: 2
                                            wrapMode: Text.Wrap
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            text: book.author
                                            color: Theme.inkSoft
                                            elide: Text.ElideRight
                                            font.pointSize: 9
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            text: book.type + (book.warningCount > 0 ? " · ⚠ " + book.warningCount : "")
                                            color: book.warningCount > 0 ? Theme.danger : Theme.muted
                                            font.pointSize: 8
                                            elide: Text.ElideRight
                                        }
                                    }
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: selectBook(book.id)
                                    onDoubleClicked: backend.openBook(book.id, false)
                                }
                                Accessible.role: Accessible.ListItem
                                Accessible.name: book.title + ", " + book.author
                            }
                        }

                        ListView {
                            id: listView
                            anchors.fill: parent
                            visible: viewCombo.currentIndex === 1
                            clip: true
                            model: shownBooks
                            spacing: 4
                            focus: true
                            Keys.onReturnPressed: function(event) {
                                if (currentIndex >= 0 && currentIndex < shownBooks.length) {
                                    backend.openBook(shownBooks[currentIndex].id, false);
                                }
                                event.accepted = true;
                            }
                            delegate: Rectangle {
                                width: listView.width
                                height: 82
                                radius: 6
                                color: (selectedBookId === book.id) ? Theme.accentSoft : Theme.surface
                                border.color: (selectedBookId === book.id) ? Theme.accent : Theme.border
                                border.width: 1
                                property var book: modelData
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.margins: 6
                                    spacing: 10
                                    Rectangle {
                                        Layout.preferredWidth: 64
                                        Layout.preferredHeight: 64
                                        Layout.alignment: Qt.AlignVCenter
                                        color: Theme.surfaceSoft
                                        radius: 4
                                        clip: true
                                        Image {
                                            id: listCover
                                            anchors.fill: parent
                                            source: book.coverUrl || ""
                                            fillMode: Image.PreserveAspectFit
                                            asynchronous: true
                                            cache: true
                                        }
                                        Label {
                                            anchors.centerIn: parent
                                            visible: listCover.status !== Image.Ready
                                            width: parent.width - 8
                                            text: book.title
                                            font.pointSize: 7
                                            horizontalAlignment: Text.AlignHCenter
                                            wrapMode: Text.Wrap
                                            maximumLineCount: 3
                                            elide: Text.ElideRight
                                            color: Theme.ink
                                        }
                                    }
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        Layout.alignment: Qt.AlignVCenter
                                        spacing: 2
                                        Label { text: book.title; font.bold: true; color: Theme.ink; elide: Text.ElideRight; Layout.fillWidth: true }
                                        Label { text: book.author; color: Theme.inkSoft; elide: Text.ElideRight; Layout.fillWidth: true }
                                        Label { text: book.meta; color: Theme.muted; font.pointSize: 9; elide: Text.ElideRight; Layout.fillWidth: true }
                                    }
                                    Label {
                                        Layout.alignment: Qt.AlignVCenter
                                        visible: book.warningCount > 0
                                        text: "⚠ " + book.warningCount
                                        color: Theme.danger
                                    }
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: selectBook(book.id)
                                    onDoubleClicked: backend.openBook(book.id, false)
                                }
                                Accessible.role: Accessible.ListItem
                                Accessible.name: book.title + ", " + book.author
                            }
                        }
                    }

                    Rectangle {
                        Layout.preferredWidth: 330
                        Layout.fillHeight: true
                        color: Theme.surfaceSoft
                        radius: 8
                        border.color: Theme.border
                        border.width: 1
                        ScrollView {
                            id: detailScroll
                            anchors.fill: parent
                            anchors.margins: 10
                            clip: true
                            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                            ColumnLayout {
                                width: detailScroll.availableWidth
                                spacing: 8
                                Label {
                                    visible: !selectedBook || !selectedBook.id
                                    text: "Selecteer een boek om details te zien."
                                    color: Theme.muted
                                    wrapMode: Text.Wrap
                                    Layout.fillWidth: true
                                }
                                Rectangle {
                                    visible: selectedBook && selectedBook.id !== undefined && selectedBook.id.length > 0
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: 240
                                    color: Theme.surface
                                    radius: 6
                                    clip: true
                                    Image {
                                        id: detailCover
                                        anchors.fill: parent
                                        source: selectedBook.coverUrl || ""
                                        fillMode: Image.PreserveAspectFit
                                        asynchronous: true
                                        cache: true
                                    }
                                    Label {
                                        anchors.centerIn: parent
                                        visible: detailCover.status !== Image.Ready
                                        text: selectedBook.title || ""
                                        width: parent.width - 20
                                        horizontalAlignment: Text.AlignHCenter
                                        wrapMode: Text.Wrap
                                        color: Theme.ink
                                    }
                                }
                                Label {
                                    visible: selectedBook && selectedBook.id !== undefined && selectedBook.id.length > 0
                                    Layout.fillWidth: true
                                    text: selectedBook.title || ""
                                    font.bold: true
                                    font.pointSize: 15
                                    wrapMode: Text.Wrap
                                    color: Theme.ink
                                }
                                Label {
                                    visible: selectedBook && selectedBook.id !== undefined && selectedBook.id.length > 0
                                    Layout.fillWidth: true
                                    text: selectedBook.author || ""
                                    color: Theme.inkSoft
                                    wrapMode: Text.Wrap
                                }
                                Label {
                                    visible: selectedBook && selectedBook.id !== undefined && selectedBook.id.length > 0
                                    Layout.fillWidth: true
                                    text: selectedBook.meta || ""
                                    color: Theme.muted
                                    wrapMode: Text.Wrap
                                }
                                Label {
                                    visible: selectedBook && selectedBook.id !== undefined && selectedBook.coverSourceLabel
                                    Layout.fillWidth: true
                                    text: "Omslag: " + (selectedBook.coverSourceLabel || "")
                                    color: Theme.muted
                                    wrapMode: Text.Wrap
                                }
                                Rectangle {
                                    visible: selectedBook && warningCountFor(selectedBook) > 0
                                    Layout.fillWidth: true
                                    implicitHeight: warningDetail.implicitHeight + 16
                                    color: Theme.warningBg
                                    border.color: Theme.warningBorder
                                    radius: 6
                                    Label {
                                        id: warningDetail
                                        anchors.fill: parent
                                        anchors.margins: 8
                                        text: selectedBook.warnings ? selectedBook.warnings.join("\n") : ""
                                        color: Theme.warningFg
                                        wrapMode: Text.Wrap
                                        font.pointSize: 9
                                    }
                                }
                                Button {
                                    Layout.fillWidth: true
                                    text: "Boek openen"
                                    highlighted: true
                                    enabled: selectedBook && selectedBook.id !== undefined && selectedBook.id.length > 0
                                    Accessible.name: "Geselecteerd boek openen"
                                    onClicked: backend.openBook(selectedBook.id, false)
                                }
                                Button {
                                    Layout.fillWidth: true
                                    text: "Omslag wijzigen..."
                                    enabled: selectedBook && selectedBook.id !== undefined && selectedBook.id.length > 0
                                    onClicked: openCoverFileDialog(selectedBook.id)
                                }
                                Button {
                                    Layout.fillWidth: true
                                    text: "Omslag zoeken..."
                                    enabled: selectedBook && selectedBook.id !== undefined && selectedBook.id.length > 0
                                    onClicked: backend.startCoverSearch(selectedBook.id)
                                }
                                Button {
                                    Layout.fillWidth: true
                                    text: "Oorspronkelijke omslag herstellen"
                                    enabled: selectedBook && selectedBook.hasOriginalCover === true
                                    onClicked: backend.restoreOriginalCover(selectedBook.id)
                                }
                                Button {
                                    Layout.fillWidth: true
                                    text: "Boek verwijderen..."
                                    enabled: selectedBook && selectedBook.id !== undefined && selectedBook.id.length > 0
                                    onClicked: {
                                        deleteBookId = selectedBook.id;
                                        deleteBookDialog.open();
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // ============================== LEZER ==============================
        Item {
            id: readerPage
            Rectangle {
                anchors.centerIn: parent
                visible: !readerMeta.open
                width: Math.min(640, parent.width - 40)
                height: emptyColumn.implicitHeight + 40
                color: Theme.surfaceSoft
                radius: 10
                border.color: Theme.border
                ColumnLayout {
                    id: emptyColumn
                    anchors.centerIn: parent
                    spacing: 12
                    Label {
                        text: "Geen boek geopend in de lezer."
                        font.pointSize: 16
                        color: Theme.ink
                        Layout.alignment: Qt.AlignHCenter
                    }
                    Label {
                        text: "Open een boek vanuit de bibliotheek om te lezen en af te spelen."
                        color: Theme.muted
                        wrapMode: Text.Wrap
                        Layout.maximumWidth: 520
                        horizontalAlignment: Text.AlignHCenter
                        Layout.alignment: Qt.AlignHCenter
                    }
                    Button {
                        text: "Naar bibliotheek"
                        Layout.alignment: Qt.AlignHCenter
                        onClicked: tabBar.currentIndex = 0
                    }
                }
            }

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 10
                spacing: 8
                visible: readerMeta.open === true

                Rectangle {
                    Layout.fillWidth: true
                    color: Theme.surface
                    radius: 8
                    border.color: Theme.border
                    border.width: 1
                    implicitHeight: readerHeader.implicitHeight + 16
                    RowLayout {
                        id: readerHeader
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 10
                        Rectangle {
                            Layout.preferredWidth: 48
                            Layout.preferredHeight: 64
                            Layout.alignment: Qt.AlignVCenter
                            color: Theme.surfaceSoft
                            radius: 4
                            clip: true
                            Image {
                                id: readerCover
                                anchors.fill: parent
                                source: readerMeta.coverUrl || ""
                                fillMode: Image.PreserveAspectFit
                                asynchronous: true
                                cache: true
                            }
                            Label {
                                anchors.centerIn: parent
                                visible: readerCover.status !== Image.Ready
                                width: parent.width - 8
                                text: readerMeta.title || ""
                                font.pointSize: 7
                                horizontalAlignment: Text.AlignHCenter
                                wrapMode: Text.Wrap
                                maximumLineCount: 3
                                elide: Text.ElideRight
                                color: Theme.ink
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Label {
                                Layout.fillWidth: true
                                text: readerMeta.title || ""
                                font.bold: true
                                font.pointSize: 14
                                elide: Text.ElideRight
                                color: Theme.ink
                            }
                            Label {
                                Layout.fillWidth: true
                                text: (readerMeta.author || "") + " · " + (readerMeta.meta || "")
                                elide: Text.ElideRight
                                color: Theme.inkSoft
                            }
                            Label {
                                Layout.fillWidth: true
                                text: playback.headingText || ""
                                elide: Text.ElideRight
                                color: Theme.muted
                                font.pointSize: 9
                            }
                        }
                        Button {
                            text: readerMeta.followEnabled ? "Tekst volgen: aan" : "Tekst volgen: uit"
                            enabled: readerMeta.hasSyncText === true
                            Accessible.name: "Tekst volgen aan of uit"
                            onClicked: backend.toggleFollow()
                        }
                        Button { text: "A−"; Accessible.name: "Lettergrootte verkleinen"; onClicked: backend.setReaderFontSize(Math.max(9, (readerMeta.theme ? readerMeta.theme.fontSize : 18) - 1)) }
                        Button { text: "A+"; Accessible.name: "Lettergrootte vergroten"; onClicked: backend.setReaderFontSize(Math.min(48, (readerMeta.theme ? readerMeta.theme.fontSize : 18) + 1)) }
                        Button { text: "Lezerinstellingen"; onClicked: readerSettingsDialog.open() }
                        Button {
                            text: "Waarschuwingen (" + (readerMeta.warningCount || 0) + ")"
                            visible: (readerMeta.warningCount || 0) > 0
                            onClicked: warningsDialog.open()
                        }
                        Button { text: "Bibliotheek"; Accessible.name: "Terug naar bibliotheek"; onClicked: tabBar.currentIndex = 0 }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    visible: (readerMeta.warningCount || 0) > 0
                    implicitHeight: warningBannerRow.implicitHeight + 12
                    color: Theme.warningBg
                    border.color: Theme.warningBorder
                    radius: 6
                    RowLayout {
                        id: warningBannerRow
                        anchors.fill: parent
                        anchors.margins: 6
                        spacing: 8
                        Label {
                            Layout.fillWidth: true
                            text: (readerMeta.warningCount || 0) + " waarschuwing(en) bij dit boek."
                            color: Theme.warningFg
                            elide: Text.ElideRight
                        }
                        Button {
                            text: "Bekijken"
                            onClicked: warningsDialog.open()
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 10

                    Rectangle {
                        Layout.preferredWidth: 300
                        Layout.fillHeight: true
                        color: Theme.surfaceSoft
                        radius: 8
                        border.color: Theme.border
                        border.width: 1
                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 6
                            spacing: 4
                            TabBar {
                                id: sideTabs
                                Layout.fillWidth: true
                                currentIndex: 0
                                TabButton { text: "Navigatie"; Accessible.name: "Navigatieboom" }
                                TabButton { text: "Bladwijzers"; Accessible.name: "Bladwijzers" }
                            }
                            StackLayout {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                currentIndex: sideTabs.currentIndex

                                ListView {
                                    id: navList
                                    clip: true
                                    model: navNodes
                                    focus: true
                                    Keys.onReturnPressed: function(event) {
                                        if (currentIndex >= 0 && currentIndex < navNodes.length) {
                                            backend.navigateToNavNode(navNodes[currentIndex].id);
                                        }
                                        event.accepted = true;
                                    }
                                    delegate: Rectangle {
                                        property var node: modelData
                                        width: navList.width
                                        height: navDelegateColumn.implicitHeight + 10
                                        radius: 4
                                        color: (node.id === playback.headingNavId) ? Theme.accentSoft
                                               : (navMouse.containsMouse ? Theme.surface : "transparent")
                                        opacity: node.local ? 1.0 : 0.6
                                        ColumnLayout {
                                            id: navDelegateColumn
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.verticalCenter: parent.verticalCenter
                                            anchors.leftMargin: 4 + Math.min(8, Math.max(0, node.level - 1)) * 12
                                            anchors.rightMargin: 4
                                            spacing: 0
                                            Label {
                                                Layout.fillWidth: true
                                                text: node.label
                                                color: Theme.ink
                                                elide: Text.ElideRight
                                                font.bold: node.id === playback.headingNavId
                                            }
                                            Label {
                                                Layout.fillWidth: true
                                                text: node.kind
                                                color: Theme.muted
                                                font.pointSize: 8
                                                elide: Text.ElideRight
                                            }
                                        }
                                        MouseArea {
                                            id: navMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            onClicked: backend.navigateToNavNode(node.id)
                                        }
                                        Accessible.role: Accessible.ListItem
                                        Accessible.name: node.label + ", " + node.kind
                                    }
                                }

                                ColumnLayout {
                                    spacing: 6
                                    Button {
                                        Layout.fillWidth: true
                                        text: "Bladwijzer toevoegen (B)"
                                        Accessible.name: "Handmatige bladwijzer toevoegen"
                                        onClicked: backend.addBookmark()
                                    }
                                    ListView {
                                        id: bookmarkList
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        clip: true
                                        model: bookmarks
                                        spacing: 4
                                        delegate: Rectangle {
                                            property var bookmark: modelData
                                            width: bookmarkList.width
                                            height: bookmarkColumn.implicitHeight + 12
                                            color: Theme.surface
                                            border.color: Theme.border
                                            radius: 5
                                            ColumnLayout {
                                                id: bookmarkColumn
                                                anchors.left: parent.left
                                                anchors.right: parent.right
                                                anchors.top: parent.top
                                                anchors.margins: 6
                                                spacing: 2
                                                Label {
                                                    Layout.fillWidth: true
                                                    text: bookmark.kindLabel + " · " + bookmark.time
                                                    color: Theme.muted
                                                    font.pointSize: 8
                                                }
                                                Label {
                                                    Layout.fillWidth: true
                                                    text: bookmark.label
                                                    color: Theme.ink
                                                    wrapMode: Text.Wrap
                                                    font.pointSize: 9
                                                }
                                                RowLayout {
                                                    spacing: 6
                                                    Button {
                                                        text: "Openen"
                                                        font.pointSize: 9
                                                        onClicked: backend.activateBookmark(Number(bookmark.id))
                                                    }
                                                    Button {
                                                        text: "Verwijderen"
                                                        font.pointSize: 9
                                                        onClicked: backend.removeBookmark(Number(bookmark.id))
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }

                    Rectangle {
                        id: readerContentArea
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        color: Theme.surfaceSoft
                        radius: 8
                        border.color: Theme.border
                        border.width: 1
                        clip: true

                        ScrollView {
                            id: textScroll
                            anchors.fill: parent
                            visible: readerMeta.hasText === true
                            clip: true
                            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                            TextArea {
                                id: readerText
                                readOnly: true
                                textFormat: TextEdit.RichText
                                text: backend.readerHtml
                                wrapMode: TextEdit.Wrap
                                selectByMouse: true
                                padding: 20
                                font.pointSize: readerMeta.theme ? readerMeta.theme.fontSize : 18
                                font.letterSpacing: readerMeta.theme ? readerMeta.theme.letterSpacing : 0
                                color: readerMeta.theme ? readerMeta.theme.effectiveTextColor : Theme.ink
                                palette.link: readerMeta.theme ? readerMeta.theme.effectiveLinkColor : Theme.accent
                                palette.linkVisited: readerMeta.theme ? readerMeta.theme.effectiveLinkColor : Theme.accent
                                selectionColor: Theme.accent
                                selectedTextColor: Theme.onAccentText
                                width: {
                                    var available = textScroll.availableWidth;
                                    if (!readerMeta.theme) return available;
                                    var maxW = readerMeta.theme.columnWidth;
                                    if (maxW > 0) return Math.min(available, maxW + 40);
                                    return available;
                                }
                                x: Math.max(0, (textScroll.availableWidth - width) / 2)
                                height: Math.max(textScroll.availableHeight, contentHeight + topPadding + bottomPadding)
                                background: Rectangle {
                                    color: readerMeta.theme ? readerMeta.theme.effectiveBackgroundColor : Theme.surface
                                }
                                Accessible.role: Accessible.StaticText
                                Accessible.name: "Boektekst"
                                Accessible.description: readerMeta.title || ""
                                onLinkActivated: function(link) { backend.openReaderLink(link) }
                                TapHandler {
                                    acceptedButtons: Qt.LeftButton
                                    onTapped: function(point) {
                                        var pos = readerText.positionAt(point.position.x, point.position.y);
                                        if (pos >= 0) backend.activateReaderPosition(pos);
                                    }
                                }
                            }
                        }

                        ColumnLayout {
                            anchors.centerIn: parent
                            visible: readerMeta.hasText !== true
                            spacing: 12
                            Rectangle {
                                Layout.alignment: Qt.AlignHCenter
                                implicitWidth: Math.min(320, Math.max(160, readerContentArea.height - 80))
                                implicitHeight: implicitWidth
                                color: Theme.surface
                                radius: 8
                                clip: true
                                Image {
                                    id: audioCover
                                    anchors.fill: parent
                                    source: readerMeta.coverUrl || ""
                                    fillMode: Image.PreserveAspectFit
                                    asynchronous: true
                                    cache: true
                                }
                                Label {
                                    anchors.centerIn: parent
                                    visible: audioCover.status !== Image.Ready
                                    text: readerMeta.title || ""
                                    width: parent.width - 24
                                    horizontalAlignment: Text.AlignHCenter
                                    wrapMode: Text.Wrap
                                    color: Theme.ink
                                }
                            }
                            Label {
                                Layout.alignment: Qt.AlignHCenter
                                text: "Alleen audio — gebruik de bedieningsbalk of de navigatieboom om te navigeren."
                                color: Theme.inkSoft
                                wrapMode: Text.Wrap
                                Layout.maximumWidth: 520
                                horizontalAlignment: Text.AlignHCenter
                            }
                        }
                    }
                }

                // Transportbalk
                Rectangle {
                    Layout.fillWidth: true
                    color: Theme.surface
                    radius: 8
                    border.color: Theme.border
                    border.width: 1
                    implicitHeight: transportColumn.implicitHeight + 16
                    ColumnLayout {
                        id: transportColumn
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 4

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Label { text: playback.positionText || "0:00"; color: Theme.ink; Layout.preferredWidth: 70; horizontalAlignment: Text.AlignRight }
                            Slider {
                                id: positionSlider
                                Layout.fillWidth: true
                                from: 0
                                to: Math.max(1, playback.totalSeconds || 1)
                                enabled: (playback.totalSeconds || 0) > 0
                                onMoved: backend.seekToTime(value)
                                onPressedChanged: if (!pressed) backend.seekToTime(value)
                                Accessible.name: "Afspeelpositie"
                            }
                            Binding {
                                target: positionSlider
                                property: "value"
                                value: playback.positionSeconds || 0
                                when: !positionSlider.pressed
                                restoreMode: Binding.RestoreBindingOrValue
                            }
                            Label { text: playback.totalTimeText || "0:00"; color: Theme.ink; Layout.preferredWidth: 70 }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Button { text: "Vorige"; Accessible.name: "Vorige passage"; onClicked: backend.stepPhrase(-1) }
                            Button {
                                text: (playback.state === "playing") ? "Pauzeren" : "Afspelen"
                                highlighted: playback.state !== "playing"
                                Accessible.name: (playback.state === "playing") ? "Pauzeren" : "Afspelen"
                                onClicked: backend.togglePlayPause()
                            }
                            Button { text: "Stop"; Accessible.name: "Stoppen"; onClicked: backend.stopPlayback() }
                            Button { text: "Volgende"; Accessible.name: "Volgende passage"; onClicked: backend.stepPhrase(1) }
                            Button { text: "Sla over"; Accessible.name: "Naar volgende afspeelbare passage"; onClicked: backend.skipToNextPlayable() }
                            Item { Layout.fillWidth: true }
                            Button { text: "Vorige kop"; Accessible.name: "Vorige kop"; onClicked: backend.seekNextHeading(-1) }
                            Button { text: "Volgende kop"; Accessible.name: "Volgende kop"; onClicked: backend.seekNextHeading(1) }
                            Button { text: "Vorige pagina"; Accessible.name: "Vorige pagina"; onClicked: backend.seekNextPage(-1) }
                            Button { text: "Volgende pagina"; Accessible.name: "Volgende pagina"; onClicked: backend.seekNextPage(1) }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Label { text: "Snelheid"; color: Theme.ink }
                            ComboBox {
                                id: speedCombo
                                model: [
                                    { label: "0,50×", value: 0.5 },
                                    { label: "0,75×", value: 0.75 },
                                    { label: "1,00×", value: 1.0 },
                                    { label: "1,25×", value: 1.25 },
                                    { label: "1,50×", value: 1.5 },
                                    { label: "1,75×", value: 1.75 },
                                    { label: "2,00×", value: 2.0 },
                                    { label: "2,50×", value: 2.5 },
                                    { label: "3,00×", value: 3.0 }
                                ]
                                enabled: playback.speedAvailable !== false
                                currentIndex: {
                                    var s = playback.speed || 1.0;
                                    for (var i = 0; i < model.length; ++i)
                                        if (Math.abs(model[i].value - s) < 0.001) return i;
                                    return 2;
                                }
                                textRole: "label"
                                displayText: (playback.speed || 1.0).toFixed(2).replace(".", ",") + "×"
                                onActivated: function(index) { backend.setSpeed(model[index].value); }
                                Accessible.name: "Afspeelsnelheid"
                            }
                            Label { text: "Tijdsprong"; color: Theme.ink }
                            ComboBox {
                                id: jumpCombo
                                model: [
                                    { label: "30 seconden", seconds: 30 },
                                    { label: "1 minuut", seconds: 60 },
                                    { label: "2 minuten", seconds: 120 },
                                    { label: "3 minuten", seconds: 180 },
                                    { label: "4 minuten", seconds: 240 },
                                    { label: "5 minuten", seconds: 300 }
                                ]
                                textRole: "label"
                                currentIndex: {
                                    var s = playback.jumpSeconds || 30;
                                    for (var i = 0; i < model.length; ++i)
                                        if (model[i].seconds === s) return i;
                                    return 0;
                                }
                                onActivated: function(index) { backend.setJumpSeconds(model[index].seconds); }
                                Accessible.name: "Grootte van tijdsprong"
                            }
                            Button { text: "Terug"; Accessible.name: "Tijdsprong terug"; onClicked: backend.jumpTime(-1) }
                            Button { text: "Vooruit"; Accessible.name: "Tijdsprong vooruit"; onClicked: backend.jumpTime(1) }
                            Label { text: "Volume"; color: Theme.ink }
                            Slider {
                                id: volumeSlider
                                Layout.preferredWidth: 150
                                from: 0.0
                                to: 1.0
                                stepSize: 0.05
                                onMoved: backend.setVolume(value)
                                Accessible.name: "Volume"
                            }
                            Binding {
                                target: volumeSlider
                                property: "value"
                                value: playback.volume || 0.0
                                when: !volumeSlider.pressed
                                restoreMode: Binding.RestoreBindingOrValue
                            }
                            Button {
                                text: playback.muted ? "Dempen uit" : "Dempen"
                                Accessible.name: playback.muted ? "Dempen uitschakelen" : "Dempen"
                                onClicked: backend.toggleMute()
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Label { text: "Slaaptimer"; color: Theme.ink }
                            ComboBox {
                                id: sleepCombo
                                model: [
                                    { label: "Uit", seconds: 0 },
                                    { label: "Na huidige passage", seconds: -1 },
                                    { label: "5 minuten", seconds: 300 },
                                    { label: "15 minuten", seconds: 900 },
                                    { label: "30 minuten", seconds: 1800 },
                                    { label: "60 minuten", seconds: 3600 },
                                    { label: "90 minuten", seconds: 5400 },
                                    { label: "120 minuten", seconds: 7200 }
                                ]
                                textRole: "label"
                                currentIndex: sleepSelection
                                onActivated: function(index) {
                                    sleepSelection = index;
                                    var s = model[index].seconds;
                                    if (s < 0) backend.setSleepAfterCurrentPhrase(true);
                                    else backend.setSleepTimerSeconds(s);
                                }
                                Accessible.name: "Slaaptimer"
                            }
                            Label {
                                text: playback.sleepStatus || ""
                                color: Theme.accent
                                font.bold: true
                            }
                            Item { Layout.fillWidth: true }
                            Label {
                                visible: playback.speedAvailable === false
                                text: "Snelheidsregeling niet beschikbaar in deze FFmpeg-build"
                                color: Theme.danger
                                font.pointSize: 8
                            }
                        }
                    }
                }
            }
        }

        // ========================= ONLINE BIBLIOTHEEK =========================
        Item {
            id: browserPage
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 8
                spacing: 6

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Button { text: "←"; enabled: webView.canGoBack; Accessible.name: "Terug"; onClicked: webView.goBack() }
                    Button { text: "→"; enabled: webView.canGoForward; Accessible.name: "Vooruit"; onClicked: webView.goForward() }
                    Button { text: "Herladen"; Accessible.name: "Pagina herladen"; onClicked: webView.reload() }
                    Button { text: "Stop"; Accessible.name: "Laden stoppen"; onClicked: webView.stop() }
                    Button { text: "Startpagina"; Accessible.name: "Naar startpagina"; onClicked: backend.openStartPage() }
                    TextField {
                        id: addressField
                        Layout.fillWidth: true
                        placeholderText: "Adres (https://...)"
                        text: webView.url
                        Accessible.name: "Adresbalk"
                        onAccepted: {
                            var text = addressField.text.trim();
                            if (text.length === 0) return;
                            if (text.indexOf("daisy-start://") === 0) { backend.openStartPage(); return; }
                            if (text.indexOf("://") < 0) text = "https://" + text;
                            webView.url = text;
                        }
                    }
                }
                ProgressBar {
                    Layout.fillWidth: true
                    visible: webView.loading
                    from: 0
                    to: 100
                    value: webView.loadProgress
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 8

                    WebEngineView {
                        id: webView
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        profile: root.browserProfile
                        url: backend.startPageFileUrl
                        Accessible.name: "Interne browser"
                        onPermissionRequested: function(permissionRequest) {
                            permissionRequest.deny();
                        }
                        onNavigationRequested: function(request) {
                            if (!root.isAllowedBrowserUrl(request.url)) {
                                request.action = WebEngineNavigationRequest.IgnoreRequest;
                                backend.reportBrowserMessage("Navigatie naar '" + request.url + "' geweigerd: alleen http- en https-adressen en de startpagina zijn toegestaan.");
                            }
                        }
                        onNewWindowRequested: function(request) {
                            var url = request.requestedUrl ? request.requestedUrl.toString() : "";
                            if (url.indexOf("http://") === 0 || url.indexOf("https://") === 0) {
                                request.openIn(webView);
                                backend.reportBrowserMessage("Nieuw venster geopend in dezelfde weergave.");
                            } else {
                                backend.reportBrowserMessage("Nieuw venster geweigerd: alleen http- en https-koppelingen zijn toegestaan.");
                            }
                        }
                        onContextMenuRequested: function(request) {
                            browserContextRequest = request;
                            var media = request.mediaUrl ? String(request.mediaUrl) : "";
                            var link = request.linkUrl ? String(request.linkUrl) : "";
                            var hasMedia = root.isCoverImageUrl(media);
                            var hasLink = root.isHttpBrowserUrl(link);
                            browserContextMenu.mediaUrl = "";
                            browserContextMenu.linkUrl = "";
                            if (coverState.active === true) {
                                // Zonder accepted=true toont Qt WebEngine daarnaast
                                // zijn eigen menu met "Afbeelding opslaan"; die download
                                // zou als boekdownload worden afgehandeld.
                                request.accepted = true;
                                if (hasMedia) browserContextMenu.mediaUrl = media;
                                if (hasLink) browserContextMenu.linkUrl = link;
                                browserContextMenu.popup();
                            } else if (hasLink) {
                                request.accepted = true;
                                browserContextMenu.linkUrl = link;
                                browserContextMenu.popup();
                            }
                        }
                    }

                    Rectangle {
                        Layout.preferredWidth: 300
                        Layout.fillHeight: true
                        visible: coverState.active === true
                        color: Theme.surfaceSoft
                        radius: 8
                        border.color: Theme.border
                        border.width: 1
                        ScrollView {
                            id: coverSideScroll
                            anchors.fill: parent
                            anchors.margins: 10
                            clip: true
                            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                            ColumnLayout {
                                width: coverSideScroll.availableWidth
                                spacing: 10
                                Label { text: "Omslag zoeken"; font.bold: true; font.pointSize: 15; color: Theme.ink }
                                Label {
                                    Layout.fillWidth: true
                                    text: "Boek: " + (coverState.targetTitle || "")
                                    color: Theme.inkSoft
                                    wrapMode: Text.Wrap
                                }
                                Button {
                                    Layout.fillWidth: true
                                    text: "Zoek via Google Afbeeldingen"
                                    Accessible.name: "Omslag zoeken via Google Afbeeldingen"
                                    onClicked: backend.openCoverSearchInBrowser()
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: "Rechtsklik in de browser op een afbeelding en kies 'Als omslag gebruiken'. Google kan toestemmings-, cookie- of captchapagina's tonen; handel die zelf af."
                                    color: Theme.muted
                                    wrapMode: Text.Wrap
                                    font.pointSize: 9
                                }
                                Button {
                                    Layout.fillWidth: true
                                    text: "Lokaal bestand kiezen..."
                                    onClicked: openCoverFileDialog(coverState.targetBookId || "")
                                }
                                Button {
                                    Layout.fillWidth: true
                                    text: "Omslag zoeken stoppen"
                                    onClicked: backend.stopCoverSearch()
                                }
                            }
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    visible: (downloads.length > 0)
                    Layout.preferredHeight: downloadsColumn.implicitHeight + 20
                    color: Theme.surfaceSoft
                    radius: 8
                    border.color: Theme.border
                    border.width: 1
                    ColumnLayout {
                        id: downloadsColumn
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 4
                        Label { text: "Downloads"; font.bold: true; color: Theme.ink }
                        ListView {
                            id: downloadsList
                            Layout.fillWidth: true
                            Layout.preferredHeight: Math.min(150, Math.max(40, contentHeight))
                            clip: true
                            model: downloads
                            spacing: 4
                            delegate: Rectangle {
                                property var job: modelData
                                width: downloadsList.width
                                height: downloadRow.implicitHeight + 8
                                color: Theme.surface
                                border.color: Theme.border
                                radius: 4
                                RowLayout {
                                    id: downloadRow
                                    anchors.fill: parent
                                    anchors.margins: 4
                                    spacing: 8
                                    Label {
                                        Layout.fillWidth: true
                                        text: job.safeName + " — " + stateLabel(job.state) + (job.message ? ": " + job.message : "")
                                        color: job.state === "failed" ? Theme.danger : Theme.ink
                                        elide: Text.ElideRight
                                        wrapMode: Text.Wrap
                                        maximumLineCount: 2
                                    }
                                    Button {
                                        visible: job.state === "active"
                                        text: "Annuleren"
                                        onClicked: backend.cancelDownload(job.id)
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    WebEngineProfilePrototype {
        id: webProfileProto
        storageName: "daisyplayer"
    }

    Connections {
        target: root.browserProfile
        function onDownloadRequested(download) {
            // Route browser downloads through the backend and import DAISY 2.02 ZIPs.
            var isCover = root.pendingCoverDownload === true;
            root.pendingCoverDownload = false;
            coverDownloadPurposeTimer.stop();
            var suggested = download.suggestedFileName ? String(download.suggestedFileName) : "";
            if (isCover && suggested.trim().length === 0) suggested = "omslag-download";
            backend.reserveWebDownload(suggested, isCover ? "cover" : "book");
            var jobId = backend.webDownloadJobId;
            if (!jobId || jobId.length === 0) {
                download.cancel();
                return;
            }
            download.downloadDirectory = backend.webDownloadDirectory;
            download.downloadFileName = backend.webDownloadFileName;
            download.stateChanged.connect(function(state) {
                if (state === 2) backend.finishWebDownload(jobId, true, "");
                else if (state === 3) backend.finishWebDownload(jobId, false, "Download geannuleerd.");
                else if (state === 4) backend.finishWebDownload(jobId, false, download.interruptReasonString || "Download onderbroken.");
            });
            download.receivedBytesChanged.connect(function() {
                backend.updateWebDownload(jobId, download.receivedBytes, download.totalBytes);
            });
            download.accept();
        }
    }

    Timer {
        id: coverDownloadPurposeTimer
        interval: 6000
        repeat: false
        onTriggered: root.pendingCoverDownload = false
    }

    property var browserContextRequest: null
    Menu {
        id: browserContextMenu
        property string mediaUrl: ""
        property string linkUrl: ""
        property bool coverMode: root.coverState.active === true
        MenuItem {
            text: "Als omslag gebruiken"
            visible: browserContextMenu.coverMode && browserContextMenu.mediaUrl.length > 0
            onTriggered: root.requestCoverFromBrowser(browserContextMenu.mediaUrl, browserContextMenu.linkUrl)
        }
        MenuItem {
            text: "Bronafbeelding openen"
            visible: browserContextMenu.coverMode && browserContextMenu.mediaUrl.length > 0
            onTriggered: root.openCoverSourceImage(browserContextMenu.mediaUrl, browserContextMenu.linkUrl)
        }
        MenuItem {
            text: "Geen afbeelding onder de cursor"
            enabled: false
            visible: browserContextMenu.coverMode && browserContextMenu.mediaUrl.length === 0 && browserContextMenu.linkUrl.length === 0
        }
        MenuItem {
            text: "Koppeling openen"
            visible: browserContextMenu.linkUrl.length > 0
            onTriggered: {
                if (root.isHttpBrowserUrl(browserContextMenu.linkUrl)) webView.url = browserContextMenu.linkUrl;
            }
        }
        MenuSeparator { visible: browserContextMenu.coverMode || browserContextMenu.linkUrl.length > 0 }
        MenuItem { text: "Terug"; enabled: webView.canGoBack; onTriggered: webView.goBack() }
        MenuItem { text: "Vooruit"; enabled: webView.canGoForward; onTriggered: webView.goForward() }
        MenuItem { text: "Vernieuwen"; onTriggered: webView.reload() }
        MenuItem { text: "Startpagina"; onTriggered: backend.openStartPage() }
    }

    // ------------------------------------------------------------------
    // Backend signal koppelingen
    // ------------------------------------------------------------------
    Connections {
        target: backend
        function onLibraryRevisionChanged() { reloadLibrary(); }
        function onReaderMetaRevisionChanged() { reloadReaderMeta(); }
        function onReaderNavRevisionChanged() { reloadNav(); }
        function onReaderBookmarksRevisionChanged() { reloadBookmarks(); }
        function onReaderHtmlRevisionChanged() { /* TextArea is bound to backend.readerHtml */ }
        function onReaderFocusSeqChanged() {
            Qt.callLater(focusReaderRange, backend.readerFocusStart, backend.readerFocusEnd, backend.readerFocusSelect);
        }
        function onExternalLinkPromptVisibleChanged() {
            if (backend.externalLinkPromptVisible) externalLinkDialog.open();
            else externalLinkDialog.close();
        }
        function onPlaybackRevisionChanged() { reloadPlayback(); }
        function onCoverRevisionChanged() { reloadCoverState(); }
        function onDownloadsRevisionChanged() { reloadDownloads(); }
        function onTabRequestSeqChanged() { tabBar.currentIndex = backend.tabRequest; }
        function onBrowserRequestSeqChanged() {
            if (backend.browserRequestUrl.length > 0) webView.url = backend.browserRequestUrl;
        }
        function onStartPageFileUrlChanged() {
            if (webView.url.toString().length === 0 || webView.url.toString().indexOf("start_page.html") >= 0) {
                webView.url = backend.startPageFileUrl;
            }
        }
        function onAlertVisibleChanged() { if (backend.alertVisible) alertDialog.open(); else alertDialog.close(); }
        function onChoiceVisibleChanged() {
            if (backend.choiceVisible) {
                choiceTitles = safeParse(backend.choiceTitlesJson, []);
                choiceSelected = [];
                choiceDialog.open();
            } else {
                choiceDialog.close();
            }
        }
        function onDeletePromptVisibleChanged() { if (backend.deletePromptVisible) deleteSourceDialog.open(); else deleteSourceDialog.close(); }
        function onProgressPromptVisibleChanged() { if (backend.progressPromptVisible) progressDialog.open(); else progressDialog.close(); }
    }

    // ------------------------------------------------------------------
    // Sneltoetsen
    // ------------------------------------------------------------------
    Shortcut { sequence: "Ctrl+O"; onActivated: zipImportDialog.open() }
    Shortcut { sequence: "Ctrl+Shift+O"; onActivated: directoryImportDialog.open() }
    Shortcut { sequence: "Ctrl+Q"; onActivated: Qt.quit() }
    Shortcut { sequence: "Ctrl+1"; onActivated: tabBar.currentIndex = 0 }
    Shortcut { sequence: "Ctrl+2"; onActivated: tabBar.currentIndex = 1 }
    Shortcut { sequence: "Ctrl+3"; onActivated: tabBar.currentIndex = 2 }
    Shortcut { sequence: "F1"; onActivated: shortcutsDialog.open() }
    Shortcut {
        sequence: "Space"
        enabled: tabBar.currentIndex === 1 && readerMeta.open === true && !anyModal
        onActivated: backend.togglePlayPause()
    }
    Shortcut {
        sequence: "Left"
        enabled: tabBar.currentIndex === 1 && readerMeta.open === true && !anyModal
        onActivated: backend.stepPhrase(-1)
    }
    Shortcut {
        sequence: "Down"
        enabled: tabBar.currentIndex === 1 && readerMeta.open === true && !anyModal
        onActivated: backend.stepPhrase(-1)
    }
    Shortcut {
        sequence: "Right"
        enabled: tabBar.currentIndex === 1 && readerMeta.open === true && !anyModal
        onActivated: backend.stepPhrase(1)
    }
    Shortcut {
        sequence: "Up"
        enabled: tabBar.currentIndex === 1 && readerMeta.open === true && !anyModal
        onActivated: backend.stepPhrase(1)
    }
    Shortcut {
        sequence: "PageUp"
        enabled: tabBar.currentIndex === 1 && readerMeta.open === true && !anyModal
        onActivated: backend.seekNextHeading(-1)
    }
    Shortcut {
        sequence: "PageDown"
        enabled: tabBar.currentIndex === 1 && readerMeta.open === true && !anyModal
        onActivated: backend.seekNextHeading(1)
    }
    Shortcut {
        sequence: "Ctrl+PageUp"
        enabled: tabBar.currentIndex === 1 && readerMeta.open === true && !anyModal
        onActivated: backend.seekNextPage(-1)
    }
    Shortcut {
        sequence: "Ctrl+PageDown"
        enabled: tabBar.currentIndex === 1 && readerMeta.open === true && !anyModal
        onActivated: backend.seekNextPage(1)
    }
    Shortcut {
        sequence: "Shift+PageUp"
        enabled: tabBar.currentIndex === 1 && readerMeta.open === true && !anyModal
        onActivated: backend.seekNextHeadingSameOrHigher(-1)
    }
    Shortcut {
        sequence: "Shift+PageDown"
        enabled: tabBar.currentIndex === 1 && readerMeta.open === true && !anyModal
        onActivated: backend.seekNextHeadingSameOrHigher(1)
    }
    Shortcut {
        sequence: "Alt+Left"
        enabled: tabBar.currentIndex === 1 && readerMeta.open === true && !anyModal
        onActivated: backend.jumpTime(-1)
    }
    Shortcut {
        sequence: "Alt+Right"
        enabled: tabBar.currentIndex === 1 && readerMeta.open === true && !anyModal
        onActivated: backend.jumpTime(1)
    }
    Shortcut {
        sequence: "B"
        enabled: tabBar.currentIndex === 1 && readerMeta.open === true && !anyModal
        onActivated: backend.addBookmark()
    }
    Shortcut {
        sequence: "F"
        enabled: tabBar.currentIndex === 1 && readerMeta.open === true && !anyModal
        onActivated: backend.toggleFollow()
    }
    Shortcut {
        sequence: "["
        enabled: tabBar.currentIndex === 1 && readerMeta.open === true && !anyModal
        onActivated: backend.decreaseSpeed()
    }
    Shortcut {
        sequence: "]"
        enabled: tabBar.currentIndex === 1 && readerMeta.open === true && !anyModal
        onActivated: backend.increaseSpeed()
    }
    Shortcut {
        sequence: "M"
        enabled: tabBar.currentIndex === 1 && readerMeta.open === true && !anyModal
        onActivated: backend.toggleMute()
    }
    Shortcut {
        sequence: "Escape"
        enabled: tabBar.currentIndex === 1 && !anyModal
        onActivated: tabBar.currentIndex = 0
    }

    // Drag-and-drop van mappen en ZIP-bestanden.
    DropArea {
        anchors.fill: parent
        onDropped: function(drop) {
            if (drop.hasUrls) {
                var paths = [];
                for (var i = 0; i < drop.urls.length; ++i) {
                    var p = urlToPath(drop.urls[i]);
                    if (p.length > 0) paths.push(p);
                }
                if (paths.length > 0) {
                    backend.importPaths(paths);
                    drop.acceptProposedAction();
                }
            }
        }
    }

    // Periodieke engine-tick en themadetectie.
    Timer {
        interval: 100
        running: true
        repeat: true
        onTriggered: backend.poll()
    }
    Timer {
        interval: 900
        running: true
        repeat: true
        onTriggered: {
            if (Theme.systemDark !== backend.systemDark) {
                backend.updateSystemDark(Theme.systemDark);
            }
        }
    }
    Timer {
        id: smokeTimer
        interval: 1200
        running: backend.smokeTest
        repeat: false
        onTriggered: {
            console.log("DAISY_SMOKE status=" + backend.statusMessage);
            console.log("DAISY_SMOKE library=" + backend.libraryJson);
            if (!smokeOpened && libraryBooks.length > 0) {
                smokeOpened = true;
                backend.openBook(libraryBooks[0].id, false);
                backend.play();
                smokeDoneTimer.restart();
            } else {
                Qt.quit();
            }
        }
    }
    Timer {
        id: smokeDoneTimer
        interval: 1400
        repeat: false
        onTriggered: {
            console.log("DAISY_SMOKE reader=" + backend.readerMetaJson);
            console.log("DAISY_SMOKE playback=" + backend.playbackJson);
            console.log("DAISY_SMOKE bookmarks=" + backend.readerBookmarksJson);
            Qt.quit();
        }
    }

    Component.onCompleted: {
        root.browserProfile = webProfileProto.instance();
        backend.updateSystemDark(Theme.systemDark);
        backend.init();
        reloadLibrary();
        reloadReaderMeta();
        reloadNav();
        reloadBookmarks();
        reloadPlayback();
        reloadCoverState();
        reloadDownloads();
    }
}
