// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// One settings entry: a title, an optional description underneath, and the
// control that changes it on the right.
//
// The settings layout the user specified puts a small description under every
// first level entry -- the current value, or the caveat that makes the setting
// dangerous -- so the description is part of the row rather than a tooltip: a
// tooltip is invisible until hovered, and "changing this truncates your history
// immediately" has to be readable before the click, not after.
//
// Rows whose feature does not exist yet carry a TODO badge and a disabled
// control.  They are listed rather than omitted so the shape of the finished
// page is visible from the code, and so nothing silently disappears.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: row

    property string title: ""
    property string description: ""
    // A warning that has to be read before the control is used.  Rendered with
    // the warning colour and a leading sign, because colour alone is not a
    // signal for everyone.
    property string note: ""
    // The feature behind this row is not implemented yet.
    property bool todo: false

    // The control(s) for the right hand side.
    default property alias content: slot.data

    implicitHeight: Math.max(56, textColumn.implicitHeight + Theme.spacingMd * 2)

    RowLayout {
        anchors.fill: parent
        spacing: Theme.spacingMd

        ColumnLayout {
            id: textColumn
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
            spacing: Theme.spacingXs

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacingSm

                Label {
                    text: row.title
                    color: row.todo ? Theme.colorTextSecondary : Theme.colorTextPrimary
                    font.pixelSize: Theme.fontBody
                }

                Label {
                    visible: row.todo
                    text: "TODO"
                    color: Theme.colorWarning
                    font.pixelSize: Theme.fontCaption
                }

                // The badge belongs to the title, so it sits next to it.  Letting
                // the title stretch would park the badge beside the control on
                // the far right, where it reads as if the control were the TODO.
                Item { Layout.fillWidth: true }
            }

            Label {
                visible: row.description.length > 0
                text: row.description
                color: Theme.colorTextTertiary
                font.pixelSize: Theme.fontSmall
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
                Layout.preferredWidth: 0
            }

            Label {
                visible: row.note.length > 0
                text: "\u26A0 " + row.note
                color: Theme.colorWarning
                font.pixelSize: Theme.fontSmall
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
                Layout.preferredWidth: 0
            }
        }

        RowLayout {
            id: slot
            Layout.alignment: Qt.AlignVCenter
            spacing: Theme.spacingSm
        }
    }
}
