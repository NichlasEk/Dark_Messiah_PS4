import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtMultimedia

ApplicationWindow {
    id: win
    width: 1240; height: 840; minimumWidth: 980; minimumHeight: 760
    visible: true; title: "EutherPort Desktop · Dark Messiah"
    color: "#091411"
    property var s: bridge.state
    property bool sv: s.language === "sv"
    property bool showLog: false
    property color gold: "#d8b77c"
    property color ivory: "#f5ebd7"
    property color muted: "#b0bdb4"
    function tr(en, se) { return sv ? se : en }
    function label(phase) {
        const labels = {
            welcome: ["Your game. Your console.", "Ditt spel. Din konsol."],
            tools: ["Checking the compiler", "Kontrollerar kompilatorn"],
            verify: ["Verifying your game files", "Verifierar dina spelfiler"],
            cache: ["Checking reusable build files", "Kontrollerar sparade byggfiler"],
            translate: ["Translating the game", "Översätter spelet"],
            module: ["Reading game modules", "Läser spelmoduler"],
            scan: ["Tracing game code", "Följer spelkoden"],
            coverage: ["Mapping instructions", "Kartlägger instruktioner"],
            references: ["Finding function references", "Söker funktionsreferenser"],
            alignment: ["Checking function boundaries", "Kontrollerar funktionsgränser"],
            functions: ["Translating functions", "Översätter funktioner"],
            write: ["Writing code chunks", "Skriver koddelar"],
            compile: ["Compiling the game", "Kompilerar spelet"],
            link: ["Linking the PS4 executable", "Länkar körfilen för PS4"],
            package: ["Assembling your game package", "Monterar ditt spelpaket"],
            built: ["Your game is ready to transfer", "Ditt spel är klart för överföring"],
            connecting: ["Connecting to your PS4", "Ansluter till din PS4"],
            connected: ["FTP connection verified", "FTP-anslutningen är verifierad"],
            "ftp-file": ["Preparing the next file", "Förbereder nästa fil"],
            "ftp-check": ["Verifying files on your PS4", "Verifierar filer på din PS4"],
            "ftp-send": ["Sending to your PS4", "Överför till din PS4"],
            delivered: ["Ready! Install the game PKG on your PS4.", "Klart! Installera spelpaketet på din PS4."],
            stopping: ["Stopping safely…", "Stoppar säkert…"],
            stopped: ["Stopped. Verified files are kept for your next attempt.", "Stoppat. Verifierade filer finns kvar till nästa försök."],
            error: ["Something needs your attention", "Något behöver din uppmärksamhet"],
            "not-found": ["Choose your Steam game folder below", "Välj din Steam-spelmapp nedan"]
        }
        if (phase.indexOf("shader-") === 0) return tr("Preparing PS4 graphics", "Förbereder PS4-grafiken") + " · " + phase.slice(7)
        const entry=labels[phase];return entry ? entry[sv?1:0] : phase
    }
    onClosing: function(close) { if(s.busy) { close.accepted=false; bridge.stop() } }
    Image { anchors.fill: parent; source: bridge.artwork; fillMode: Image.PreserveAspectCrop }
    Rectangle { anchors.fill: parent; gradient: Gradient {
        orientation: Gradient.Horizontal
        GradientStop { position: 0; color: "#f20a1412" }
        GradientStop { position: .60; color: "#de0a1412" }
        GradientStop { position: 1; color: "#550a1412" }
    } }
    // Small drifting embers keep the scene alive without hiding actual progress.
    Repeater { model: 20
        Rectangle {
            required property int index
            x: (index*173+37)%win.width; width: index%3+1; height: width
            color: win.gold; opacity: .35
            SequentialAnimation on y { loops: Animation.Infinite; running: win.visible
                NumberAnimation { from: win.height+30; to: -30; duration: 18000+index*1100 }
            }
        }
    }
    FontLoader { id: titleFont; source: bridge.titleFont }
    AudioOutput { id: audio; volume: .18 }
    MediaPlayer { id: player; source: bridge.music; audioOutput: audio; loops: MediaPlayer.Infinite }
    component GoldButton: Button {
        id: b
        property bool primary: false
        implicitHeight: 42; leftPadding: 18; rightPadding: 18
        font.pixelSize: 13; font.weight: Font.DemiBold
        contentItem: Text { text: b.text; font: b.font; color: !b.enabled ? "#65756e" : b.primary ? "#142019" : win.ivory; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
        background: Rectangle { radius: 5; color: b.primary && b.enabled ? (b.hovered?"#edd2a0":win.gold) : b.hovered?"#344439":"#c0152520"; border.color: b.enabled ? "#887b6445" : "#35473b" }
    }
    component Input: TextField {
        color: win.ivory; selectionColor: "#8a7149"; placeholderTextColor: "#8a9b91"
        font.pixelSize: 13; leftPadding: 12; implicitHeight: 42
        background: Rectangle { radius: 5; color: "#ca0a1713"; border.color: parent.activeFocus ? win.gold : "#425348" }
    }
    ScrollView {
        id: page; anchors.fill: parent; anchors.margins: 28; clip: true; contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
    ColumnLayout {
        width: page.availableWidth; height: Math.max(implicitHeight,page.availableHeight); spacing: 14
        RowLayout {
            Layout.fillWidth: true
            Text { text: "E U T H E R P O R T"; color: win.gold; font.pixelSize: 15; font.weight: Font.Medium }
            Rectangle { Layout.leftMargin: 14; width: 1; height: 18; color: "#5a6554" }
            Text { text: "DESKTOP  /  PREVIEW 0.1"; color: win.muted; font.pixelSize: 11; font.letterSpacing: 1 }
            Item { Layout.fillWidth: true }
            GoldButton { objectName: "languageEnglish"; text: "EN"; primary: !win.sv; onClicked: bridge.setValue("language","en") }
            GoldButton { objectName: "languageSwedish"; text: "SV"; primary: win.sv; onClicked: bridge.setValue("language","sv") }
        }
        Item { Layout.preferredHeight: 100; Layout.fillWidth: true
            Column {
                spacing: 4
                Text { text: "DARK MESSIAH"; color: win.ivory; font.family: titleFont.name; font.pixelSize: 48; font.letterSpacing: 2 }
                Text { text: "OF MIGHT & MAGIC"; color: win.gold; font.family: titleFont.name; font.pixelSize: 18; font.letterSpacing: 3 }
            }
        }
        Text { text: tr("From your Steam library to your PS4.","Från ditt Steam-bibliotek till din PS4."); color: win.ivory; font.pixelSize: 19 }
        Text { Layout.fillWidth: true; Layout.maximumWidth: 780; wrapMode: Text.WordWrap
            text: tr("Build locally. Keep your progress. Transfer when you’re ready. Your game files stay with you.","Bygg lokalt. Behåll dina framsteg. Överför när du är redo. Dina spelfiler stannar hos dig.")
            color: win.muted; font.pixelSize: 13
        }
        Rectangle {
            Layout.fillWidth: true; Layout.maximumWidth: 880; Layout.preferredHeight: form.implicitHeight+32
            radius: 8; color: "#e00e211a"; border.color: "#5e67523b"
            ColumnLayout { id: form; anchors.fill: parent; anchors.margins: 16; spacing: 10
                Text { text: tr("01   YOUR GAME", "01   DITT SPEL"); color: win.gold; font.pixelSize: 11; font.letterSpacing: 2 }
                RowLayout { Layout.fillWidth: true
                    Input { Layout.fillWidth: true; text: s.game; enabled: !s.busy; placeholderText: tr("Select the Single Player folder…","Välj Single Player-mappen…"); onEditingFinished: bridge.setValue("game",text) }
                    GoldButton { text: tr("Browse…","Bläddra…"); enabled: !s.busy; onClicked: bridge.chooseGame() }
                    GoldButton { text: "Steam"; enabled: !s.busy; onClicked: bridge.detect() }
                }
                RowLayout { Layout.fillWidth: true
                    Text { text: tr("Build workers", "Byggtrådar"); color: win.muted; font.pixelSize: 12 }
                    GoldButton { text: "−"; implicitHeight: 30; enabled: !s.busy && s.workers>1; onClicked: bridge.setValue("workers",(s.workers-1).toString()) }
                    Text { text: s.workers; color: win.ivory; font.pixelSize: 14 }
                    GoldButton { text: "+"; implicitHeight: 30; enabled: !s.busy && s.workers<3; onClicked: bridge.setValue("workers",(s.workers+1).toString()) }
                    Text { Layout.fillWidth: true; text: tr("1 for modest laptops · 2–3 for more memory", "1 för enklare laptops · 2–3 med mer minne"); color: win.muted; font.pixelSize: 11 }
                    GoldButton { objectName: "buildButton"; text: tr("Build / resume", "Bygg / återuppta"); primary: true; enabled: !s.busy && s.game.length>0; onClicked: bridge.build() }
                }
                Rectangle { Layout.fillWidth: true; height: 1; color: "#35453a" }
                Text { text: tr("02   YOUR CONSOLE", "02   DIN KONSOL"); color: win.gold; font.pixelSize: 11; font.letterSpacing: 2 }
                RowLayout { Layout.fillWidth: true
                    Input { Layout.fillWidth: true; text: s.host; enabled: !s.busy; placeholderText: tr("PS4 IP address", "PS4:ans IP-adress"); onEditingFinished: bridge.setValue("host",text) }
                    Input { Layout.preferredWidth: 72; text: s.port; enabled: !s.busy; placeholderText: "2121"; validator: IntValidator { bottom: 1; top: 65535 } onEditingFinished: bridge.setValue("port",text) }
                    GoldButton { text: tr("Test FTP", "Testa FTP"); enabled: !s.busy && s.host.length>0; onClicked: bridge.testFtp() }
                    GoldButton { text: tr("Send to PS4", "Skicka till PS4"); enabled: !s.busy && s.result.length>0 && s.host.length>0; onClicked: confirmTransfer.open() }
                }
                Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; text: tr("Enable FTP and close the game before sending. Saves and settings are preserved.","Aktivera FTP och stäng spelet före överföring. Sparningar och inställningar bevaras."); color: win.muted; font.pixelSize: 11 }
            }
        }
        Rectangle {
            Layout.fillWidth: true; Layout.maximumWidth: 880; Layout.preferredHeight: 110
            radius: 8; color: "#e00c1a16"; border.color: s.phase==="error"?"#bc745b":"#53634c"
            ColumnLayout { anchors.fill: parent; anchors.margins: 16; spacing: 7
                RowLayout { Layout.fillWidth: true
                    Text { Layout.fillWidth: true; text: win.label(s.phase); elide: Text.ElideRight; color: win.ivory; font.pixelSize: 15 }
                    Text { text: Math.floor(s.elapsed/60)+":"+(s.elapsed%60).toString().padStart(2,"0"); color: win.gold; font.pixelSize: 13 }
                    GoldButton { objectName: "stopButton"; visible: s.busy; text: tr("Stop", "Stoppa"); implicitHeight: 28; onClicked: bridge.stop() }
                }
                ProgressBar { Layout.fillWidth: true; from: 0; to: s.total>0?s.total:1; value: s.done; indeterminate: s.busy && s.total===0
                    background: Rectangle { implicitHeight: 5; color: "#2d4438"; radius: 2 }
                    contentItem: Item { implicitHeight: 5
                        Rectangle { width: parent.width*(s.total>0?Math.min(1,s.done/s.total):s.busy?.2:0); height: 5; radius: 2; color: win.gold
                            SequentialAnimation on opacity { running: s.busy && s.total===0; loops: Animation.Infinite; NumberAnimation { to: .25; duration: 800 } NumberAnimation { to: 1; duration: 800 } }
                        }
                    }
                }
                RowLayout { Layout.fillWidth: true
                    Text { Layout.fillWidth: true; text: s.detail; elide: Text.ElideMiddle; color: win.muted; font.pixelSize: 11 }
                    Text { color: win.gold; font.pixelSize: 11
                        text: (s.phase === "ftp-check" || s.phase === "ftp-send" || s.phase === "package") && s.total>0
                              ? (s.done/1048576).toFixed(1)+" / "+(s.total/1048576).toFixed(1)+" MiB"
                              : s.total>0 ? s.done+" / "+s.total : s.done>0 ? s.done.toLocaleString(Qt.locale()) : ""
                    }
                }
            }
        }
        Text { Layout.fillWidth: true; Layout.maximumWidth: 880; wrapMode: Text.WordWrap
            text: tr("FIRST BUILD  ·  Allow tens of minutes, longer on slower laptops. Keep your computer awake.\nPLAYTEST RELEASE  ·  The campaign has not been fully tested. Bugs and progression blockers may remain.","FÖRSTA BYGGET  ·  Räkna med tiotals minuter, längre på enklare laptops. Håll datorn vaken.\nSPELTESTVERSION  ·  Kampanjen är inte genomspelad. Buggar och progressionsstopp kan finnas.")
            color: win.muted; font.pixelSize: 11; lineHeight: 1.4
        }
        Item { Layout.fillHeight: true }
        RowLayout { Layout.fillWidth: true
            GoldButton { text: win.showLog?tr("Hide log","Dölj logg"):tr("Build log","Bygglogg"); onClicked: win.showLog=!win.showLog }
            GoldButton { text: tr("Open files","Öppna filer"); onClicked: bridge.reveal() }
            Item { Layout.fillWidth: true }
            Text { text: "BLADE & MANA"; color: win.gold; font.pixelSize: 10; font.letterSpacing: 2 }
            GoldButton { text: player.playbackState===MediaPlayer.PlayingState?tr("Music off","Musik av"):tr("Music on","Musik på"); onClicked: player.playbackState===MediaPlayer.PlayingState?player.pause():player.play() }
        }
    }
    }
    Popup { id: confirmTransfer; anchors.centerIn: parent; width: 480; modal: true; padding: 24
        background: Rectangle { color: "#10251d"; radius: 8; border.color: win.gold }
        ColumnLayout { width: parent.width; spacing: 18
            Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; color: win.ivory; font.pixelSize: 18; text: tr("Transfer to ","Överför till ")+s.host+"?" }
            Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; color: win.muted; text: tr("Close Dark Messiah and any other installer writing its files. Verified game files will replace outdated files; saves and settings are kept.","Stäng Dark Messiah och andra installerare som skriver dess filer. Verifierade spelfiler ersätter gamla filer; sparningar och inställningar behålls.") }
            RowLayout { GoldButton { text: tr("Cancel","Avbryt"); onClicked: confirmTransfer.close() } GoldButton { text: tr("Start transfer","Starta överföring"); primary: true; onClicked: { confirmTransfer.close();bridge.transfer() } } }
        }
    }
    Popup { visible: win.showLog; anchors.centerIn: parent; width: win.width-100; height: win.height-160; modal: true; onClosed: win.showLog=false
        background: Rectangle { color: "#f50a1712"; radius: 8; border.color: win.gold }
        ColumnLayout { anchors.fill: parent
            RowLayout { Text { Layout.fillWidth: true; text: tr("Build log","Bygglogg"); color: win.gold } GoldButton { text: "×"; onClicked: win.showLog=false } }
            ScrollView { Layout.fillWidth: true; Layout.fillHeight: true; TextArea { text: s.log; readOnly: true; wrapMode: Text.WrapAnywhere; color: win.ivory; font.family: "monospace"; font.pixelSize: 12 } }
        }
    }
}
