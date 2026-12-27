import QtQuick
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui

BarWidget {
  id: root
  moduleName: "wiiu.gamepad"

  property bool drhPresent: true
  property bool connected: false
  property int batteryPercent: 0
  property string batteryStatus: "Unknown"
  property int brightnessLevel: 5
  property bool powerSave: false
  property string lcdMode: "on"
  property string streamMode: "off"
  property bool hasLvds: false
  property string drcMac: ""
  property string drhSsid: ""
  property string wpsState: "paired"
  property string pairPin: ""
  property string pairSymbols: ""

  property bool popupOpen: false
  property bool refreshPending: false
  property var queuedCmd: null

  function close() {
    popupOpen = false
  }

  IpcHandler {
    target: "wiiu.gamepad"
    function toggle(): string {
      root.popupOpen = !root.popupOpen
      if (root.popupOpen) root.refresh()
      return root.popupOpen ? "open" : "closed"
    }
    function open(): string {
      root.popupOpen = true
      root.refresh()
      return "open"
    }
    function close(): string {
      root.popupOpen = false
      return "closed"
    }
  }

  function cleanText(v) {
    return String(v || "").replace(/[<>]/g, "").slice(0, 64)
  }

  function batteryStatusLabel() {
    if (batteryStatus === "Charging") return strings.t("battery.charging")
    if (batteryStatus === "Full") return strings.t("battery.full")
    if (batteryStatus === "Discharging") return strings.t("battery.discharging")
    return strings.t("battery.unknown")
  }

  function refresh() {
    if (statusProc.running) {
      refreshPending = true
      return
    }
    statusProc.running = true
  }

  function runCtl(args) {
    if (actionProc.running) {
      queuedCmd = args
      return
    }
    actionProc.command = ["wiiu-drc-ctl"].concat(args)
    actionProc.running = true
  }

  function applyStatusJson(raw) {
    let d
    try {
      d = JSON.parse(raw || "{}")
    } catch (e) {
      return
    }
    if (typeof d.drh === "boolean") drhPresent = d.drh
    if (typeof d.connected === "boolean") connected = d.connected
    if (typeof d.battery === "number") batteryPercent = Math.max(0, Math.min(100, Math.round(d.battery)))
    if (typeof d.batteryStatus === "string") batteryStatus = cleanText(d.batteryStatus)
    if (typeof d.brightness === "number" && d.brightness >= 1 && d.brightness <= 5) brightnessLevel = d.brightness
    if (typeof d.powerSave === "boolean") powerSave = d.powerSave
    if (typeof d.lcd === "string") lcdMode = cleanText(d.lcd)
    if (typeof d.stream === "string") streamMode = cleanText(d.stream)
    if (typeof d.hasLvds === "boolean") hasLvds = d.hasLvds
    if (typeof d.mac === "string") drcMac = cleanText(d.mac)
    if (typeof d.ssid === "string") drhSsid = cleanText(d.ssid)
    if (typeof d.wps === "string") wpsState = cleanText(d.wps)
    if (typeof d.pairPin === "string") pairPin = cleanText(d.pairPin)
    if (typeof d.pairSymbols === "string") pairSymbols = cleanText(d.pairSymbols)
  }

  function suitGlyph(digit) {
    if (digit === "0") return "󰣑"
    if (digit === "1") return "󰣐"
    if (digit === "2") return "󰣏"
    if (digit === "3") return "󰣎"
    return "?"
  }

  function suitName(digit) {
    if (digit === "0") return strings.t("suit.spade")
    if (digit === "1") return strings.t("suit.heart")
    if (digit === "2") return strings.t("suit.diamond")
    if (digit === "3") return strings.t("suit.club")
    return ""
  }

  function isRedSuit(digit) {
    return digit === "1" || digit === "2"
  }

  readonly property bool isPairingActive: wpsState === "searching" || wpsState === "pairing"
  readonly property bool lowBattery: connected && batteryPercent > 0 && batteryPercent <= 15 && batteryStatus !== "Charging"

  function gamepadSvg(col) {
    const c = encodeURIComponent(String(col))
    /* Solid Material-style Wii U GamePad silhouette with bold negative-space cutouts */
    const d = "M4.2 1.0H21.8A3.6 3.6 0 0 1 25.4 4.6V11.4A3.6 3.6 0 0 1 21.8 15.0H4.2A3.6 3.6 0 0 1 0.6 11.4V4.6A3.6 3.6 0 0 1 4.2 1.0Z"
      + "M8.8 2.8H17.2A0.9 0.9 0 0 1 18.1 3.7V10.5A0.9 0.9 0 0 1 17.2 11.4H8.8A0.9 0.9 0 0 1 7.9 10.5V3.7A0.9 0.9 0 0 1 8.8 2.8Z"
      + "M3.75 5.8H5.05V7.35H6.6V8.65H5.05V10.2H3.75V8.65H2.2V7.35H3.75Z"
      + "M22.5 6.1A0.95 0.95 0 1 0 20.6 6.1A0.95 0.95 0 1 0 22.5 6.1Z"
      + "M22.5 9.9A0.95 0.95 0 1 0 20.6 9.9A0.95 0.95 0 1 0 22.5 9.9Z"
      + "M20.6 8.0A0.95 0.95 0 1 0 18.7 8.0A0.95 0.95 0 1 0 20.6 8.0Z"
      + "M24.4 8.0A0.95 0.95 0 1 0 22.5 8.0A0.95 0.95 0 1 0 24.4 8.0Z"
      + "M13.85 13.15A0.85 0.85 0 1 0 12.15 13.15A0.85 0.85 0 1 0 13.85 13.15Z"
    return "data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 26 16'><path fill='" + c + "' fill-rule='evenodd' d='" + d + "'/></svg>"
  }

  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  Commons.Translations {
    id: strings
    directory: Qt.resolvedUrl("i18n")
  }

  Process {
    id: statusProc
    command: ["wiiu-drc-ctl", "status"]
    onRunningChanged: {
      if (!running && root.refreshPending) {
        root.refreshPending = false
        Qt.callLater(root.refresh)
      }
    }
    stdout: StdioCollector {
      waitForEnd: true
      onStreamFinished: root.applyStatusJson(text)
    }
  }

  Process {
    id: actionProc
    stdout: StdioCollector {
      waitForEnd: true
      onStreamFinished: {
        let d
        try { d = JSON.parse(text || "{}") } catch (e) { d = null }
        if (d) {
          if (typeof d.brightness === "number") root.brightnessLevel = d.brightness
          if (typeof d.powerSave === "boolean") root.powerSave = d.powerSave
          if (typeof d.lcd === "string") root.lcdMode = root.cleanText(d.lcd)
          if (typeof d.stream === "string") root.streamMode = root.cleanText(d.stream)
          if (typeof d.wps === "string") root.wpsState = root.cleanText(d.wps)
          if (typeof d.pairPin === "string") root.pairPin = root.cleanText(d.pairPin)
          if (typeof d.pairSymbols === "string") root.pairSymbols = root.cleanText(d.pairSymbols)
        }
      }
    }
    onExited: {
      if (root.queuedCmd) {
        const next = root.queuedCmd
        root.queuedCmd = null
        Qt.callLater(function() { root.runCtl(next) })
      } else {
        Qt.callLater(root.refresh)
      }
    }
  }

  Timer {
    id: pollTimer
    interval: root.isPairingActive ? 2000 : (root.popupOpen ? 4000 : 12000)
    running: root.visible && (!root.bar || !root.bar.sessionLocked)
    repeat: true
    triggeredOnStart: true
    onTriggered: root.refresh()
  }

  WidgetButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    labelVisible: false
    hasVisualContent: true
    fixedWidth: root.bar && root.bar.vertical ? -1 : Style.bar.iconSlot
    fixedHeight: root.bar && root.bar.vertical ? Style.bar.iconSlot : -1
    dimmed: !root.connected && !root.isPairingActive
    active: root.lowBattery || root.isPairingActive
    tooltipText: root.connected
      ? strings.t("tooltip.connected")
          .arg(Commons.I18n.formatNumber(root.batteryPercent))
          .arg(root.cleanText(root.batteryStatusLabel()))
      : strings.t("tooltip.disconnected")
    onPressed: function(mouseButton) {
      if (mouseButton === Qt.RightButton) {
        root.refresh()
      } else {
        root.popupOpen = !root.popupOpen
        if (root.popupOpen) root.refresh()
      }
    }

    Image {
      anchors.centerIn: parent
      width: Math.round(Style.bar.iconSize * 1.65)
      height: Style.bar.iconSize
      sourceSize: Qt.size(Math.round(width * 3), Math.round(height * 3))
      smooth: true
      scale: button.pressScale
      source: root.gamepadSvg(button.active && button.useActiveColor ? button.activeColor : button.foreground)
    }
  }

  PopupCard {
    id: popup
    anchorItem: root
    bar: root.bar
    owner: root
    open: root.popupOpen
    contentWidth: popup.fittedContentWidth(Style.space(310))
    contentHeight: popup.fittedContentHeight(column.implicitHeight)

    Column {
      id: column
      width: parent.width
      spacing: Style.space(10)

      /* Header: Title + Connection Status + Battery */
      Row {
        width: parent.width
        spacing: Style.space(8)

        Image {
          width: Style.space(28)
          height: Style.space(19)
          sourceSize: Qt.size(Math.round(width * 2), Math.round(height * 2))
          smooth: true
          anchors.verticalCenter: parent.verticalCenter
          opacity: root.connected ? 1.0 : 0.45
          source: root.gamepadSvg(root.connected ? Commons.Color.accent : Commons.Color.popups.text)
        }

        Column {
          width: parent.width - Style.space(34) - batReadout.implicitWidth - Style.space(16)
          anchors.verticalCenter: parent.verticalCenter
          spacing: Style.space(1)

          Text {
            textFormat: Text.PlainText
            text: strings.t("title")
            color: Commons.Color.popups.text
            font.family: Style.font.family
            font.pixelSize: Style.font.subtitle
            font.bold: true
            elide: Text.ElideRight
            width: parent.width
          }

          Text {
            textFormat: Text.PlainText
            text: root.connected
              ? (strings.t("connected") + " · " + root.batteryStatusLabel())
              : strings.t("disconnected")
            color: Qt.rgba(Commons.Color.popups.text.r, Commons.Color.popups.text.g, Commons.Color.popups.text.b, 0.72)
            font.family: Style.font.family
            font.pixelSize: Style.font.caption
            elide: Text.ElideRight
            width: parent.width
          }
        }

        Text {
          id: batReadout
          textFormat: Text.PlainText
          visible: root.connected
          text: Commons.I18n.formatNumber(root.batteryPercent) + "%"
          color: root.lowBattery ? Commons.Color.urgent : Commons.Color.popups.text
          font.family: Style.font.family
          font.pixelSize: Style.font.subtitle
          font.bold: true
          anchors.verticalCenter: parent.verticalCenter
        }
      }

      /* Battery level bar */
      Rectangle {
        visible: root.connected
        width: parent.width
        height: Style.space(6)
        radius: Style.space(3)
        color: Qt.rgba(Commons.Color.popups.text.r, Commons.Color.popups.text.g, Commons.Color.popups.text.b, 0.14)

        Rectangle {
          height: parent.height
          width: Math.max(Style.space(6), parent.width * (root.batteryPercent / 100.0))
          radius: parent.radius
          color: root.lowBattery ? Commons.Color.urgent : Commons.Color.accent

          Behavior on width {
            NumberAnimation {
              duration: Style.duration(200)
              easing.type: Easing.OutCubic
            }
          }
        }
      }

      PanelSeparator { foreground: Commons.Color.popups.text }

      /* Backlight brightness 1..5 + LCD On/Off */
      Column {
        width: parent.width
        spacing: Style.space(6)

        Row {
          width: parent.width

          Text {
            textFormat: Text.PlainText
            text: "󰃠  " + strings.t("section.brightness")
            color: Qt.rgba(Commons.Color.popups.text.r, Commons.Color.popups.text.g, Commons.Color.popups.text.b, 0.8)
            font.family: Style.font.family
            font.pixelSize: Style.font.caption
            font.bold: true
            width: parent.width - lcdToggleBtn.implicitWidth
            anchors.verticalCenter: parent.verticalCenter
          }

          Button {
            id: lcdToggleBtn
            bordered: true
            selected: root.lcdMode === "on"
            text: root.lcdMode === "off" ? strings.t("lcd.off") : strings.t("lcd.on")
            fontSize: Style.font.caption
            horizontalPadding: Style.space(8)
            verticalPadding: Style.space(3)
            foreground: Commons.Color.popups.text
            onClicked: root.runCtl(["lcd", root.lcdMode === "off" ? "on" : "standby"])
          }
        }

        Row {
          width: parent.width
          spacing: Style.space(6)

          Repeater {
            model: [1, 2, 3, 4, 5]

            Button {
              required property int modelData
              width: (parent.width - Style.space(24)) / 5
              bordered: true
              selected: root.brightnessLevel === modelData && root.lcdMode !== "off"
              text: Commons.I18n.formatNumber(modelData)
              foreground: Commons.Color.popups.text
              onClicked: {
                root.brightnessLevel = modelData
                root.lcdMode = "on"
                root.runCtl(["brightness", String(modelData)])
              }
            }
          }
        }

        /* Power-Saving Mode (Hardware CABC) toggle */
        Row {
          width: parent.width

          Text {
            textFormat: Text.PlainText
            text: strings.t("powersave.label")
            color: Qt.rgba(Commons.Color.popups.text.r, Commons.Color.popups.text.g, Commons.Color.popups.text.b, 0.8)
            font.family: Style.font.family
            font.pixelSize: Style.font.caption
            width: parent.width - powerSaveBtn.implicitWidth
            anchors.verticalCenter: parent.verticalCenter
          }

          Button {
            id: powerSaveBtn
            bordered: true
            selected: root.powerSave
            text: root.powerSave ? strings.t("powersave.on") : strings.t("powersave.off")
            fontSize: Style.font.caption
            horizontalPadding: Style.space(10)
            verticalPadding: Style.space(3)
            foreground: Commons.Color.popups.text
            onClicked: {
              const next = !root.powerSave
              root.powerSave = next
              root.runCtl(["powersave", next ? "on" : "off"])
            }
          }
        }
      }

      PanelSeparator { foreground: Commons.Color.popups.text }

      /* GamePad Screen Streaming: Mirror / Extend / Off */
      Column {
        width: parent.width
        spacing: Style.space(6)

        Text {
          textFormat: Text.PlainText
          text: "󰍺  " + strings.t("section.display")
          color: Qt.rgba(Commons.Color.popups.text.r, Commons.Color.popups.text.g, Commons.Color.popups.text.b, 0.8)
          font.family: Style.font.family
          font.pixelSize: Style.font.caption
          font.bold: true
        }

        Row {
          width: parent.width
          spacing: Style.space(6)

          Button {
            width: (parent.width - Style.space(12)) / 3
            bordered: true
            selected: root.streamMode === "mirror" || (root.streamMode === "legacy" && root.lcdMode === "on")
            text: strings.t("stream.mirror")
            fontSize: Style.font.caption
            foreground: Commons.Color.popups.text
            onClicked: root.runCtl(["stream", "mirror"])
          }

          Button {
            width: (parent.width - Style.space(12)) / 3
            bordered: true
            selected: root.streamMode === "extend"
            text: strings.t("stream.extend")
            fontSize: Style.font.caption
            foreground: Commons.Color.popups.text
            onClicked: root.runCtl(["stream", "extend"])
          }

          Button {
            width: (parent.width - Style.space(12)) / 3
            bordered: true
            selected: root.streamMode === "off" || (root.streamMode === "legacy" && root.lcdMode === "off")
            text: strings.t("stream.off")
            fontSize: Style.font.caption
            foreground: Commons.Color.popups.text
            onClicked: root.runCtl(["stream", "off"])
          }
        }

        Text {
          visible: !root.hasLvds
          textFormat: Text.PlainText
          text: strings.t("stream.rebootHint")
          color: Qt.rgba(Commons.Color.popups.text.r, Commons.Color.popups.text.g, Commons.Color.popups.text.b, 0.55)
          font.family: Style.font.family
          font.pixelSize: Style.font.caption
          wrapMode: Text.WordWrap
          width: parent.width
        }
      }

      PanelSeparator { foreground: Commons.Color.popups.text }

      /* WPS Pairing section with 4 playing-card symbols */
      Column {
        width: parent.width
        spacing: Style.space(6)

        Text {
          textFormat: Text.PlainText
          text: "󰌹  " + strings.t("section.pairing")
          color: Qt.rgba(Commons.Color.popups.text.r, Commons.Color.popups.text.g, Commons.Color.popups.text.b, 0.8)
          font.family: Style.font.family
          font.pixelSize: Style.font.caption
          font.bold: true
        }

        BorderSurface {
          visible: root.isPairingActive && root.pairPin.length === 4
          width: parent.width
          implicitHeight: pairCol.implicitHeight + Style.space(16)
          radius: Style.spacing.labelGap
          color: Style.normalFillFor(Commons.Color.popups.text, Commons.Color.accent)
          borderSpec: Border.controlSpec("selected", Commons.Color.popups.text, Commons.Color.accent)

          Column {
            id: pairCol
            anchors.centerIn: parent
            width: parent.width - Style.space(14)
            spacing: Style.space(8)

            Text {
              textFormat: Text.PlainText
              text: root.wpsState === "pairing" ? strings.t("pair.pairing") : strings.t("pair.searching")
              color: Commons.Color.popups.text
              font.family: Style.font.family
              font.pixelSize: Style.font.caption
              horizontalAlignment: Text.AlignHCenter
              width: parent.width
            }

            Row {
              anchors.horizontalCenter: parent.horizontalCenter
              spacing: Style.space(8)

              Repeater {
                model: root.pairPin.length === 4 ? [0, 1, 2, 3] : []

                BorderSurface {
                  required property int modelData
                  readonly property string digit: root.pairPin.charAt(modelData)
                  width: Style.space(54)
                  height: Style.space(58)
                  radius: Style.space(6)
                  color: Qt.rgba(Commons.Color.popups.text.r, Commons.Color.popups.text.g, Commons.Color.popups.text.b, 0.08)
                  borderSpec: Border.controlSpec("normal", Commons.Color.popups.text, Commons.Color.accent)

                  Column {
                    anchors.centerIn: parent
                    spacing: Style.space(2)

                    Text {
                      textFormat: Text.PlainText
                      anchors.horizontalCenter: parent.horizontalCenter
                      text: root.suitGlyph(digit)
                      color: root.isRedSuit(digit) ? "#e53935" : Commons.Color.popups.text
                      font.family: root.bar ? root.bar.fontFamily : Style.font.family
                      font.pixelSize: Style.font.display
                    }

                    Text {
                      textFormat: Text.PlainText
                      anchors.horizontalCenter: parent.horizontalCenter
                      text: root.suitName(digit)
                      color: Qt.rgba(Commons.Color.popups.text.r, Commons.Color.popups.text.g, Commons.Color.popups.text.b, 0.68)
                      font.family: Style.font.family
                      font.pixelSize: Style.font.caption
                    }
                  }
                }
              }
            }
          }
        }

        Row {
          width: parent.width
          spacing: Style.space(6)

          Button {
            width: root.isPairingActive ? (parent.width - Style.space(6)) * 0.6 : parent.width
            bordered: true
            selected: root.isPairingActive
            text: strings.t("pair.start")
            foreground: Commons.Color.popups.text
            onClicked: root.runCtl(["pair", "start"])
          }

          Button {
            visible: root.isPairingActive
            width: (parent.width - Style.space(6)) * 0.4
            bordered: true
            text: strings.t("pair.stop")
            foreground: Commons.Color.popups.text
            onClicked: {
              root.pairPin = ""
              root.pairSymbols = ""
              root.runCtl(["pair", "stop"])
            }
          }
        }

        Text {
          visible: root.drhSsid !== ""
          textFormat: Text.PlainText
          text: strings.t("info.ssid").arg(root.drhSsid) + (root.drcMac !== "" ? "  ·  " + root.drcMac : "")
          color: Qt.rgba(Commons.Color.popups.text.r, Commons.Color.popups.text.g, Commons.Color.popups.text.b, 0.5)
          font.family: Style.font.family
          font.pixelSize: Style.font.caption
          elide: Text.ElideRight
          width: parent.width
        }
      }
    }
  }
}
