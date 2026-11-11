import QtQuick

// A bookmark's hover message: upstream's FolioToolTip, in the theme's colors,
// with names and paths shown as they are, never read as markup.
FolioToolTip {
    Component.onCompleted: contentItem.textFormat = Text.PlainText
}
