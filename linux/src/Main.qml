import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    title: "Cat Cursor"
    width: 820
    height: 660
    minimumWidth: 690
    minimumHeight: 470
    visible: true
    color: theme.background
    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground
    readonly property var design: backend.data
    readonly property bool typing: activeFocusItem instanceof TextInput
    Shortcut { sequence: "Space"; enabled: !win.typing; onActivated: backend.toggle() }
    Shortcut { sequence: "Q"; enabled: !win.typing; onActivated: backend.quitApp() }
    Shortcut { sequence: "?"; enabled: !win.typing; onActivated: help.visible ? help.close() : help.open() }
    onClosing: (event) => { event.accepted = false; win.hide() }
    component Setting: RowLayout {
        required property string caption
        required property string field
        required property real low
        required property real high
        property real step: 0.05
        Layout.fillWidth: true
        Label { text: parent.caption; Layout.preferredWidth: 100 }
        Slider {
            Layout.fillWidth: true
            from: parent.low
            to: parent.high
            stepSize: parent.step
            value: win.design[parent.field]
            onMoved: backend.set(parent.field, value)
        }
        Label { text: Number(win.design[parent.field]).toLocaleString(Qt.locale(), "f", parent.step >= 1 ? 0 : 2); Layout.preferredWidth: 44 }
    }
    component Choice: RowLayout {
        required property string caption
        required property string field
        required property var choices
        Layout.fillWidth: true
        Label { text: parent.caption; Layout.preferredWidth: 100 }
        ComboBox {
            Layout.fillWidth: true
            model: parent.choices
            currentIndex: parent.choices.indexOf(win.design[parent.field])
            onActivated: backend.set(parent.field, currentText)
        }
    }
    component Edit: TextField {
        required property string field
        Layout.fillWidth: true
        text: win.design[field]
        onEditingFinished: if (acceptableInput) backend.set(field, text)
    }
    RowLayout {
        anchors.fill: parent
        anchors.margins: 24
        spacing: 26
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true
        ColumnLayout {
            Layout.preferredWidth: 215
            Layout.maximumWidth: 240
            Layout.fillHeight: true
            Label { text: "Cat Cursor"; font.pixelSize: 26; font.bold: true }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 166
                radius: theme.radius
                color: Qt.alpha(theme.foreground, 0.09)
                Item { objectName: "portrait"; width: 152; height: 152; anchors.centerIn: parent }
            }
            ComboBox {
                Layout.fillWidth: true
                model: backend.names
                currentIndex: win.design.index
                onActivated: backend.choose(currentIndex)
            }
            Button { Layout.fillWidth: true; text: qsTr("Surprise me"); onClicked: backend.surprise() }
            Button { Layout.fillWidth: true; text: qsTr("Call out"); onClicked: backend.speak() }
            Button { Layout.fillWidth: true; text: qsTr("Demo showcase"); onClicked: backend.launchDemo() }
            Item { Layout.fillHeight: true }
            Button {
                id: pauseButton
                objectName: "pause"
                Layout.fillWidth: true
                text: backend.active ? qsTr("Pause") : qsTr("Resume")
                highlighted: true
                contentItem: Label { text: pauseButton.text; color: theme.accentForeground; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                onClicked: backend.toggle()
            }
            RowLayout {
                Button { text: qsTr("Hide"); onClicked: win.hide() }
                Button { text: qsTr("Quit"); onClicked: backend.quitApp() }
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            TabBar {
                id: tabs
                Layout.fillWidth: true
                TabButton { text: qsTr("Cursor") }
                TabButton { text: qsTr("Cats") }
                TabButton { text: qsTr("Character") }
                TabButton { text: qsTr("Colors") }
            }
            ScrollView {
                id: scroll
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: availableWidth
                clip: true
                ColumnLayout {
                    width: scroll.availableWidth - 14
                    ColumnLayout {
                        visible: tabs.currentIndex === 0
                        Setting { caption: qsTr("Size"); field: "size"; low: 24; high: 140; step: 1 }
                        Setting { caption: qsTr("Distance"); field: "distance"; low: 0; high: 150; step: 1 }
                        Setting { caption: qsTr("Sleep after"); field: "idle"; low: 2; high: 60; step: 1 }
                        Setting { caption: qsTr("Volume"); field: "volume"; low: 0; high: 100; step: 1 }
                        Switch { text: qsTr("Replace arrow"); checked: win.design.replace; onToggled: backend.set("replace", checked) }
                        Switch { text: qsTr("Ball of yarn"); checked: win.design.yarn; onToggled: backend.set("yarn", checked) }
                        Switch { text: qsTr("Koi pond"); checked: win.design.pondEnabled; onToggled: backend.set("pondEnabled", checked) }
                        Setting { visible: win.design.pondEnabled; caption: qsTr("Pond count"); field: "pondCount"; low: 1; high: 4; step: 1 }
                        Setting { visible: win.design.pondEnabled; caption: qsTr("Pond size"); field: "pondSize"; low: 50; high: 180; step: 5 }
                        Switch { text: qsTr("Free roam"); checked: win.design.freeRoam; onToggled: backend.set("freeRoam", checked) }
                        Switch { text: qsTr("Movie mode"); checked: win.design.movieMode; onToggled: backend.set("movieMode", checked) }
                        Switch { text: qsTr("White outline"); checked: win.design.whiteOutline; onToggled: backend.set("whiteOutline", checked) }
                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            lineHeight: 1.35
                            text: qsTr("Double-click to call out. Shake gently for hearts or quickly for a tumble. Drag and release the yarn to throw it.") + "\n\n" + qsTr("Hold Alt + scroll over any cat, window prop, or pond to resize it individually.") + "\n\n" + qsTr("Hide keeps the cursor running. Open Cat Cursor again to return here.")
                        }
                    }
                    ColumnLayout {
                        visible: tabs.currentIndex === 1
                        Layout.fillWidth: true
                        Setting { caption: qsTr("Main cat size"); field: "size"; low: 24; high: 140; step: 1 }
                        Switch { text: qsTr("Second cat"); checked: win.design.companion; onToggled: backend.set("companion", checked) }
                        Setting { visible: win.design.companion; caption: qsTr("Second cat size"); field: "companionSize"; low: 24; high: 140; step: 1 }
                        Switch { text: qsTr("Desk cat"); checked: win.design.buddy; onToggled: backend.set("buddy", checked) }
                        Setting { visible: win.design.buddy; caption: qsTr("Desk size"); field: "buddySize"; low: 24; high: 140; step: 1 }
                        Setting { visible: win.design.buddy; caption: qsTr("Desk X"); field: "buddyX"; low: 0; high: 100; step: 1 }
                        Setting { visible: win.design.buddy; caption: qsTr("Desk Y"); field: "buddyY"; low: 0; high: 100; step: 1 }
                        Switch { text: qsTr("Top shelf cats"); checked: win.design.shelfCats; onToggled: backend.set("shelfCats", checked) }
                        Setting { visible: win.design.shelfCats; caption: qsTr("Shelf cats"); field: "shelfCatCount"; low: 1; high: 3; step: 1 }
                        Setting { visible: win.design.shelfCats; caption: qsTr("Shelf Y"); field: "shelfY"; low: 24; high: 140; step: 1 }
                        Setting { visible: win.design.shelfCats; caption: qsTr("Shelf size"); field: "shelfSize"; low: 24; high: 100; step: 1 }
                        Setting { visible: win.design.shelfCats; caption: qsTr("Window cat 1"); field: "shelfSize0"; low: 24; high: 100; step: 1 }
                        Setting { visible: win.design.shelfCats && win.design.shelfCatCount >= 2; caption: qsTr("Window cat 2"); field: "shelfSize1"; low: 24; high: 100; step: 1 }
                        Setting { visible: win.design.shelfCats && win.design.shelfCatCount >= 3; caption: qsTr("Window cat 3"); field: "shelfSize2"; low: 24; high: 100; step: 1 }
                        Setting { visible: win.design.shelfCats || (win.design.extraCats && win.design.extraCats.length > 0); caption: qsTr("Window prop size"); field: "shelfPropSize"; low: 50; high: 200; step: 5 }
                        RowLayout {
                            Layout.fillWidth: true
                            Layout.topMargin: 8
                            Button {
                                Layout.fillWidth: true
                                text: qsTr("Add floor cat")
                                enabled: (win.design.extraCats ? win.design.extraCats.length : 0) < 6
                                onClicked: backend.addExtraCat("roam")
                            }
                            Button {
                                Layout.fillWidth: true
                                text: qsTr("Add window cat")
                                enabled: (win.design.extraCats ? win.design.extraCats.length : 0) < 6
                                onClicked: backend.addExtraCat("shelf")
                            }
                        }
                        Repeater {
                            model: win.design.extraCats
                            delegate: Rectangle {
                                id: extraCard
                                required property var modelData
                                required property int index
                                Layout.fillWidth: true
                                implicitHeight: cardCol.implicitHeight + 16
                                radius: theme.radius
                                color: Qt.alpha(theme.foreground, 0.07)
                                ColumnLayout {
                                    id: cardCol
                                    anchors.fill: parent
                                    anchors.margins: 8
                                    spacing: 6
                                    RowLayout {
                                        Layout.fillWidth: true
                                        Label { text: qsTr("Coat"); Layout.preferredWidth: 44 }
                                        ComboBox {
                                            objectName: "extraCoat_" + extraCard.index
                                            Layout.fillWidth: true
                                            model: backend.names
                                            currentIndex: extraCard.modelData.preset
                                            onActivated: (pickedPreset) => backend.updateExtraCat(extraCard.index, "preset", pickedPreset)
                                        }
                                        Label { text: qsTr("Mode"); Layout.preferredWidth: 44 }
                                        ComboBox {
                                            objectName: "extraRole_" + extraCard.index
                                            Layout.preferredWidth: 132
                                            model: [qsTr("Follow mouse"), qsTr("Free roam"), qsTr("Window edge")]
                                            currentIndex: extraCard.modelData.role === "follow" ? 0 : (extraCard.modelData.role === "shelf" ? 2 : 1)
                                            onActivated: (pickedMode) => backend.updateExtraCat(extraCard.index, "role", pickedMode === 0 ? "follow" : (pickedMode === 2 ? "shelf" : "roam"))
                                        }
                                        Button {
                                            text: qsTr("Remove")
                                            onClicked: backend.removeExtraCat(extraCard.index)
                                        }
                                    }
                                    RowLayout {
                                        Layout.fillWidth: true
                                        Label { text: qsTr("Size"); Layout.preferredWidth: 44 }
                                        Slider {
                                            Layout.fillWidth: true
                                            from: 24
                                            to: extraCard.modelData.role === "shelf" ? 100 : 140
                                            stepSize: 1
                                            value: extraCard.modelData.size
                                            onMoved: backend.updateExtraCat(extraCard.index, "size", Math.round(value))
                                        }
                                        Label {
                                            text: Math.round(extraCard.modelData.size) + " px"
                                            Layout.preferredWidth: 48
                                        }
                                    }
                                }
                            }
                        }
                    }
                    ColumnLayout {
                        visible: tabs.currentIndex === 2
                        Choice { caption: qsTr("Animal"); field: "animal"; choices: ["cat","fox","bunny","bear","dog","picture"] }
                        Edit { visible: win.design.animal === "picture"; field: "emoji"; placeholderText: qsTr("Emoji") }
                        Edit { visible: win.design.animal === "picture"; field: "image"; placeholderText: qsTr("Absolute image path") }
                        Choice { caption: qsTr("Pattern"); field: "pattern"; choices: ["solid","tabby","tuxedo","patches","points","spots","suit","hood"] }
                        Choice { caption: qsTr("Accessory"); field: "accessory"; choices: ["none","bow","collar","santa","cape"] }
                        Choice { caption: qsTr("Power"); field: "hero"; choices: ["none","lightning","fire","ice","quake","shadow","stars"] }
                        Edit { field: "word"; placeholderText: qsTr("Call"); maximumLength: 12 }
                        Switch { text: qsTr("Nose"); checked: win.design.nose; onToggled: backend.set("nose", checked) }
                        Setting { caption: qsTr("Head"); field: "head"; low: 0.7; high: 1.4 }
                        Setting { caption: qsTr("Body"); field: "chub"; low: 0.7; high: 1.5 }
                        Setting { caption: qsTr("Ears"); field: "ears"; low: 0.5; high: 1.5 }
                        Setting { caption: qsTr("Eyes"); field: "eyeSize"; low: 0.5; high: 1.4 }
                        Setting { caption: qsTr("Pupils"); field: "pupilSize"; low: 0.1; high: 1 }
                        Setting { caption: qsTr("Tail"); field: "tail"; low: 0.2; high: 1.4 }
                        Setting { caption: qsTr("Fluff"); field: "fluff"; low: 0.5; high: 3 }
                    }
                    ColumnLayout {
                        visible: tabs.currentIndex === 3
                        Repeater {
                            model: ["fur","fur2","eye","pupil","inner","outline","accent","accessoryColor"]
                            delegate: RowLayout {
                                required property string modelData
                                Rectangle { implicitWidth: 28; implicitHeight: 28; radius: 14; color: "#" + win.design[parent.modelData] }
                                Label { text: parent.modelData; Layout.preferredWidth: 125 }
                                Edit { field: parent.modelData; validator: RegularExpressionValidator { regularExpression: /[0-9A-Fa-f]{6}/ } }
                            }
                        }
                    }
                }
            }
            RowLayout {
                TextField { id: name; Layout.fillWidth: true; placeholderText: qsTr("New style name") }
                Button { text: qsTr("Save a copy"); enabled: name.text.trim().length > 0; onClicked: { backend.saveStyle(name.text); name.clear() } }
            }
        }
    }
    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: parent
        modal: true
        focus: true
        contentItem: Label { text: qsTr("Space: pause or resume\nQ: quit\n?: shortcuts") }
    }
}
