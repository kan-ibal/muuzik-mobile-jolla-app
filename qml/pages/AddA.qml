import QtQuick 2.2
import Sailfish.Silica 1.0
import "../js/app.js" as App
import "../components"
import pl.kanibal.virtualfiles 1.0

Page {
    id:page
    property bool active: status===PageStatus.Active
    property var url
    property string filter: "\\.(mp3|ogg|flac|m4a|m4b|wav|aif|aiff|opus|alac)$"

    property real batch_id : 0      // batch_id for data on asynch call
    property bool aulecteur:true
    property bool loaded: false
    property bool closeOnReturn: false

    property var listUrl : []       // on peu passer un rep ou une media seul
    // la liste est rempli sur onComplete

    //-----------------------------------------
    function recharger() {
        listModel.remplir(PlaylistService.liste);
    }

    //-----------------------------------------
    function checkCloseOnReturn() {
        if (closeOnReturn && status === PageStatus.Active && !pageStack.busy) {
            closeOnReturn = false;
            pageStack.navigateBack();
        }
    }

    //-----------------------------------------
    function retour() {
        if (!pageStack.busy) {
            pageStack.navigateBack();
        }
    }

    Component {
        id: entree

        ListItem {
            contentHeight: Theme.itemSizeLarge

            Rectangle {
                color: type === 0 ? Theme.secondaryColor : "transparent"
                anchors.fill: parent
                Image {
                    id:img
                    source: icone
                    height: Theme.iconSizeLarge
                    width: height
                    anchors{
                        leftMargin: Theme.horizontalPageMargin
                        verticalCenter: parent.verticalCenter
                    }
                }

                Label {
                    anchors{
                        left: img.right
                        right: parent.right
                        leftMargin: Theme.paddingLarge
                        rightMargin: Theme.horizontalPageMargin
                        verticalCenter: parent.verticalCenter
                    }
                    text: label
                    font.bold: type === 0 ? true : false
                    font.pixelSize: type === 0 ? Theme.fontSizeLarge : Theme.fontSizeMedium
                    //elide: Text.ElideRight
                    wrapMode: Text.WordWrap
                }
            }

            onClicked: {
                switch(type) {
                case 0 :
                    if (listUrl.length > 0) {
                        playerService.add(listUrl);
                    }
                    if (!pageStack.busy) {
                        pageStack.navigateBack();
                    } else {
                        page.closeOnReturn = true;
                    }
                    break;

                    // on cree une nouvelle playlist
                case 1 :
                    var dialog = pageStack.push(Qt.resolvedUrl("../dlg/NomDialog.qml"),
                                                {
                                                    "valeur": "",
                                                    "titre":  vi18n.get("playlists.sauve.titre"),
                                                    "label": vi18n.get("playlists.sauve.label")
                                                });
                    dialog.accepted.connect(function() {
                        var uuid = PlaylistService.create(dialog.valeur);
                        if( uuid === -1 ) {
                            return;
                        }

                        if (listUrl.length > 0) {
                            PlaylistService.addAsync(uuid,listUrl);
                        }
                        page.closeOnReturn = true;
                    });
                    break;

                case 2 :
                    if (listUrl.length > 0) {
                        PlaylistService.add(uuid,listUrl);
                    }
                    if (!pageStack.busy) {
                        pageStack.navigateBack();
                    } else {
                        page.closeOnReturn = true;
                    }
                    break;
                }
            }
        }

    }

    ListModel {
        id:listModel

        //-----------------------------------------
        function remplir(l) {
            clear();
            if(aulecteur) {
                append({
                           icone:"image://muuzik/img/son?"+ Theme.primaryColor,
                           label:vi18n.get("ajouter.lecteur"),
                           type:0
                       });
            }
            // pour ajouter a une nouvelle liste
            append({
                       icone:"image://muuzik/img/nouvellepl?"+ Theme.primaryColor,
                       label:vi18n.get("ajouter.nouvelle"),
                       type:1
                   });

            // pour ajouter aux listes existantes
            for(var i in l) {
                append({
                           icone:"image://muuzik/img/ajouterpl?"+ Theme.primaryColor,
                           label:l[i].nom,
                           uuid:l[i].uuid,
                           type:2
                       });
            }
        }
    }

    SilicaListView {
        id: fileList
        anchors{
            top:parent.top
            left: parent.left
        }

        height: parent.height
        width: parent.width
        clip: true
        visible: loaded

        model:  listModel

        VerticalScrollDecorator { flickable: fileList }

        PullDownMenu {
            MenuItem {
                text:  vi18n.get("menu.config")
                onClicked: {pageStack.push(Qt.resolvedUrl("Configuration.qml"));}
            }
        }

        header: PageHeader {
            title: vi18n.get("ajouter.titre")
        }

        delegate: entree
    }

    Wait {
        enabled: loaded === false || status===PageStatus.Activating
    }

    Component.onCompleted: {
        // on recharge la liste des playlists
        recharger();

        // et on prepare la liste de media
        if (VFService.isFile(url) ||
                (typeof url === "string" && (url.indexOf("http://") === 0 || url.indexOf("https://") === 0))) {
            listUrl = [url];
            loaded = true;
            return;
        }

        // c'est un rep, recherche les media
        batch_id = VFService.get(url, filter, VFEnum.RECURSIVE, VFEnum.URI);
    }

    Connections {
        target: VFService

        // listen for change on the list
        onListAvailable:{
            if (loaded || batchId != page.batch_id) {
                return;
            }

            var tmp = [];
            for (var i = 0; i < list.length; ++i) {
                if (list[i] && list[i].vurl) {
                    tmp.push(list[i].vurl);
                }
            }
            listUrl = tmp;
            loaded = true;
        }
    }

    onStatusChanged: checkCloseOnReturn()

    Connections {
        target: pageStack
        onBusyChanged: page.checkCloseOnReturn()
    }

    Connections {
        target: PlaylistService
        onListeChanged: {
            if (!closeOnReturn) {
                recharger();
            }
        }
    }
}
