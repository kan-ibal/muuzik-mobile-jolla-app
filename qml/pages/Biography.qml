import QtQuick 2.2
import Sailfish.Silica 1.0
import "../components"

Page {
    id: page
    property bool lastfmok: ConfigService.lastfm
    property int bioApi: ConfigService.bioApi
    property string bioSource: bioApi === 0 ? "deezer" : (bioApi === 2 ? "theaudiodb" : "lastfm")
    property bool areseau: networkwatcher.wifi || (ConfigService.wifi === false && networkwatcher.wcdma)
    property bool done: false
    property string artiste: ""

    property string mbid: ""

    function resetDisplay() {
        done = false;
        mbid = "";
        bioSource = bioApi === 0 ? "deezer" : (bioApi === 2 ? "theaudiodb" : "lastfm");
        titre.title = "";
        contenu.text = "";
        tags.text = "";
        trombi.source = "";
        artistelast.adresse = "";
        similaire_model.clear();
        topalbum_model.clear();
        topalbum.visible = false;
        vph.enabled = false;
        vre.enabled = false;
    }

    function recherche() {
        resetDisplay();

        if (artiste.length === 0) {
            done = true;
            return;
        }

        if (bioApi === 1 && lastfmok === false) {
            return;
        }

        var tmp = (bioApi === 0)
                ? DeezerService.biographie(artiste)
                : (bioApi === 2
                   ? TheAudioDbService.biographie(artiste)
                   : LastfmService.biographie(artiste));

        if (tmp.length > 0) {
            remplirBio(JSON.parse(tmp));
            done = true;
            if (contenu.text.length === 0) {
                vph.enabled = true;
            }
            return;
        }

        if (areseau === false) {
            vre.enabled = true;
            return;
        }
    }

    function remplirBio(d) {
        if (!d || !d.artist) {
            return;
        }

        if (d.source === "deezer" || d.source === "theaudiodb" || d.source === "lastfm") {
            bioSource = d.source;
        } else {
            bioSource = (bioApi === 0) ? "deezer" : ((bioApi === 2) ? "theaudiodb" : "lastfm");
        }
        mbid = d.artist.mbid ? d.artist.mbid : "";
        titre.title = d.artist.name ? d.artist.name : artiste;
        contenu.text = (d.artist.bio && d.artist.bio.content) ? d.artist.bio.content : "";
        trombi.source = d.artist.image ? trouverImg(d.artist.image) : "";
        artistelast.adresse = d.artist.url ? d.artist.url : "";
        tags.text = (d.artist.tags && d.artist.tags.tag) ? tagstr(d.artist.tags.tag) : "";

        similaire_model.clear();
        if (d.artist.similar && d.artist.similar.artist) {
            var t = d.artist.similar.artist;
            for (var i in t) {
                similaire_model.append({
                                           "name": t[i].name,
                                           "url": t[i].url,
                                           "img": trouverImg(t[i].image)
                                       });
            }
        }

        if (d.topalbums && d.topalbums.album) {
            remplirTopAlbum(d);
        } else if (bioSource === "lastfm" && mbid.length > 0) {
            var al = LastfmService.topAlbum(mbid);
            if (al.length > 0) {
                remplirTopAlbum(JSON.parse(al));
            }
        }
    }

    function remplirTopAlbum(d) {
        if (!d || !d.topalbums || !d.topalbums.album) {
            return;
        }
        topalbum_model.clear();
        var t = d.topalbums.album;

        for (var i in t) {
            topalbum_model.append({
                                      "name": t[i].name,
                                      "url": t[i].url,
                                      "img": trouverImg(t[i].image)
                                  });
        }

        topalbum.visible = topalbum_model.count > 0;
    }

    function trouverImg(ar) {
        if (!ar) {
            return "";
        }
        for (var i in ar) {
            if (ar[i].size === "extralarge") {
                return ar[i]["#text"];
            }
        }
        return ar.length > 0 && ar[0]["#text"] ? ar[0]["#text"] : "";
    }

    function tagstr(t) {
        var sep = "";
        var res = "";

        for (var i in t) {
            res = res + sep + t[i].name;
            sep = ", ";
        }

        return res;
    }

    SilicaFlickable {
        anchors.fill: parent
        clip: true
        contentHeight: bio.height
        contentWidth: parent.width

        PullDownMenu {
            MenuItem {
                text: vi18n.get("menu.config")
                onClicked: { pageStack.push(Qt.resolvedUrl("Configuration.qml")); }
            }
            MenuItem {
                visible: bioApi !== 0
                text: vi18n.get("bio.switch.deezer")
                onClicked: {
                    ConfigService.bioApi = 0;
                }
            }
            MenuItem {
                visible: bioApi !== 1
                text: vi18n.get("bio.switch.lastfm")
                onClicked: {
                    ConfigService.bioApi = 1;
                }
            }
            MenuItem {
                visible: bioApi !== 2
                text: vi18n.get("bio.switch.theaudiodb")
                onClicked: {
                    ConfigService.bioApi = 2;
                }
            }
            MenuItem {
                text: vi18n.get("bio.effacer")
                enabled: contenu.text.length > 0
                onClicked: {
                    if (bioApi === 0) {
                        DeezerService.effacerBio(artiste);
                    } else if (bioApi === 2) {
                        TheAudioDbService.effacerBio(artiste);
                    } else {
                        LastfmService.effacerBio(artiste);
                        if (mbid.length > 0) {
                            LastfmService.effacerBio(mbid);
                        }
                    }
                    if (!pageStack.busy) {
                        pageStack.navigateBack();
                    }
                }
            }
        }

        VerticalScrollDecorator { flickable: parent }

        // bio
        Column {
            id: bio
            visible: contenu.text.length > 0

            anchors {
                left: parent.left
                right: parent.right
            }

            spacing: Theme.paddingLarge

            PageHeader {
                id: titre
            }

            Item {
                id: info
                width: parent.width
                height: Math.max(tags.height, trombi.height)
                anchors.bottomMargin: Theme.paddingLarge

                Label {
                    id: tags
                    anchors {
                        left: parent.left
                        right: trombi.left
                        leftMargin: Theme.horizontalPageMargin
                        rightMargin: Theme.paddingLarge
                    }

                    x: Theme.horizontalPageMargin
                    wrapMode: Text.WordWrap
                    elide: Text.ElideRight
                    color: Theme.secondaryHighlightColor
                    font.italic: true
                }

                Image {
                    id: trombi
                    width: parent.width * 0.45
                    height: parent.width * 0.45
                    fillMode: Image.PreserveAspectCrop
                    anchors {
                        right: parent.right
                        rightMargin: Theme.horizontalPageMargin
                    }
                }
            }

            Text {
                id: contenu
                text: ""
                width: parent.width - (Theme.horizontalPageMargin * 2)
                x: Theme.horizontalPageMargin
                color: Theme.highlightColor
                wrapMode: Text.WordWrap
                elide: Text.ElideRight
                font.pixelSize: Theme.fontSizeMedium
                textFormat: Text.StyledText
                linkColor: Theme.primaryColor
            }

            SectionHeader {
                visible: topalbum_model.count > 0
                text: vi18n.get("bio.album")
            }

            SlideshowView {
                id: topalbum
                visible: false
                width: parent.width
                height: width / 3
                itemWidth: width / 3

                model: ListModel { id: topalbum_model }

                delegate: BackgroundItem {
                    width: parent.itemWidth
                    height: parent.itemWidth

                    Image {
                        anchors.fill: parent
                        fillMode: Image.PreserveAspectCrop
                        source: img
                    }

                    Rectangle {
                        anchors {
                            left: parent.left
                            right: parent.right
                            bottom: parent.bottom
                        }
                        height: albumLabel.height + Theme.paddingSmall
                        color: Theme.rgba("black", 0.55)
                    }

                    Text {
                        id: albumLabel
                        anchors {
                            left: parent.left
                            right: parent.right
                            bottom: parent.bottom
                            leftMargin: Theme.paddingSmall
                            rightMargin: Theme.paddingSmall
                        }
                        elide: Text.ElideRight
                        maximumLineCount: 2
                        wrapMode: Text.WordWrap
                        horizontalAlignment: Text.AlignRight
                        text: name
                        font.pixelSize: Theme.fontSizeTiny
                        color: "white"
                    }

                    onClicked: if (url) Qt.openUrlExternally(url)
                }
            }

            SectionHeader {
                visible: similaire_model.count > 0
                text: vi18n.get("bio.similaire")
            }

            SlideshowView {
                id: silimaire
                visible: similaire_model.count > 0
                width: parent.width
                height: width / 3
                itemWidth: width / 3

                model: ListModel { id: similaire_model }

                delegate: BackgroundItem {
                    width: parent.itemWidth
                    height: parent.itemWidth

                    Image {
                        anchors.fill: parent
                        fillMode: Image.PreserveAspectCrop
                        source: img
                    }

                    Rectangle {
                        anchors {
                            left: parent.left
                            right: parent.right
                            bottom: parent.bottom
                        }
                        height: similarLabel.height + Theme.paddingSmall
                        color: Theme.rgba("black", 0.55)
                    }

                    Text {
                        id: similarLabel
                        anchors {
                            left: parent.left
                            right: parent.right
                            bottom: parent.bottom
                            leftMargin: Theme.paddingSmall
                            rightMargin: Theme.paddingSmall
                        }
                        elide: Text.ElideRight
                        maximumLineCount: 2
                        wrapMode: Text.WordWrap
                        horizontalAlignment: Text.AlignRight
                        text: name
                        font.pixelSize: Theme.fontSizeTiny
                        color: "white"
                    }

                    onClicked: if (url) Qt.openUrlExternally(url)
                }
            }

            // external link (Deezer / Last.fm / TheAudioDB)
            BackgroundItem {
                id: artistelast
                property string adresse
                visible: adresse.length > 0

                width: parent.width
                height: Theme.itemSizeExtraLarge

                onClicked: Qt.openUrlExternally(adresse)

                Label {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    text: bioSource === "deezer"
                          ? vi18n.get("bio.deezer.url")
                          : (bioSource === "theaudiodb" ? vi18n.get("bio.theaudiodb.url") : vi18n.get("bio.lastfm.url"))
                    font.underline: true
                    font.bold: true
                }
            }
        }

        Lastfm {
            width: parent.width
            visible: bioApi === 1 && lastfmok === false
            onButtonClicked: {
                ConfigService.setLastfm(true);
                if (areseau) {
                    recherche();
                }
            }
        }

        // info reseau
        ViewPlaceholder {
            id: vre
            enabled: false
            text: vi18n.get("info.reseau.titre")
            hintText: vi18n.get("info.reseau.desc")
        }

        // pas de contenu
        ViewPlaceholder {
            id: vph
            enabled: false
            text: vi18n.get("bio.aucune.titre")
            hintText: vi18n.get("bio.aucune.sum")
        }
    }

    Wait {
        enabled: (DeezerService.enCours || TheAudioDbService.enCours || LastfmService.enCours || status === PageStatus.Activating)
                 && (done === false)
                 && !(bioApi === 1 && lastfmok === false)
    }

    onStatusChanged: {
        if (status === PageStatus.Active && done === false && (bioApi !== 1 || lastfmok === true)) {
            recherche();
        }
    }

    Connections {
        target: ConfigService
        onBioApiChanged: {
            done = false;
            if (status === PageStatus.Active) {
                recherche();
            }
        }
    }

    Connections {
        target: DeezerService
        onTrouveBio: {
            if (bioApi !== 0 || status !== PageStatus.Active || done === true) {
                return;
            }

            if (donnee !== undefined && donnee.length > 0) {
                remplirBio(JSON.parse(donnee));
            }
            done = true;

            if (contenu.text.length === 0) {
                vph.enabled = true;
            }
        }
    }

    Connections {
        target: TheAudioDbService
        onTrouveBio: {
            if (bioApi !== 2 || status !== PageStatus.Active || done === true) {
                return;
            }

            if (donnee !== undefined && donnee.length > 0) {
                remplirBio(JSON.parse(donnee));
            }
            done = true;

            if (contenu.text.length === 0) {
                vph.enabled = true;
            }
        }
    }

    Connections {
        target: LastfmService
        onTrouveBio: {
            if (bioApi !== 1 || status !== PageStatus.Active || done === true) {
                return;
            }

            if (donnee !== undefined && donnee.length > 0) {
                remplirBio(JSON.parse(donnee));
            }
            done = true;

            if (contenu.text.length === 0) {
                vph.enabled = true;
            }
        }

        onTrouveTopAlbum: {
            if (bioApi !== 1 || status !== PageStatus.Active) {
                return;
            }

            if (donnee !== undefined && donnee.length > 0) {
                remplirTopAlbum(JSON.parse(donnee));
            }
        }
    }

    Connections {
        target: networkwatcher
        onConnectedChanged: {
            if (areseau === false || done === true) {
                return;
            }

            vre.enabled = false;
            recherche();
        }
    }
}
