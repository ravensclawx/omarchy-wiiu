import QtQuick
import Quickshell
import Quickshell.Io
import Quickshell.Wayland
import qs.Commons
import qs.Commons as Commons

Item {
  id: deckRoot
  visible: false

  property bool enabledHost: true
  property bool deckActive: false
  property string deckMode: "split"
  property bool symLayer: false
  property int modShift: 0
  property int modCtrl: 0
  property int modAlt: 0
  property int modSuper: 0
  property string pressedId: ""
  property int touchX: -1
  property int touchY: -1
  property bool touchDown: false

  readonly property var targetScreens: {
    if (!deckRoot.enabledHost || !deckRoot.deckActive) return []
    let lvds = null
    let hdmi = null
    for (let i = 0; i < Quickshell.screens.length; i++) {
      const s = Quickshell.screens[i]
      if (!s) continue
      if (s.name === "LVDS-1") lvds = s
      else if (s.name === "HDMI-A-1") hdmi = s
    }
    /* Extend mode: render exclusively on LVDS-1 (TV stays 100% untouched).
     * Mirror mode: LVDS-1 mirrors HDMI-A-1, so render scaled 1:1 on HDMI-A-1 with zero flicker! */
    if (lvds) return [lvds]
    if (hdmi) return [hdmi]
    return Quickshell.screens.length > 0 ? [Quickshell.screens[0]] : []
  }

  function applyState(raw) {
    let d
    try { d = JSON.parse(raw || "{}") } catch (e) { return }
    if (typeof d.active === "boolean") deckActive = d.active
    if (typeof d.mode === "string") deckMode = d.mode
    if (typeof d.sym === "boolean") symLayer = d.sym
    if (typeof d.shift === "number") modShift = d.shift
    if (typeof d.ctrl === "number") modCtrl = d.ctrl
    if (typeof d.alt === "number") modAlt = d.alt
    if (typeof d.super === "number") modSuper = d.super
    if (typeof d.pressed === "string") pressedId = d.pressed
    if (typeof d.tx === "number") touchX = d.tx
    if (typeof d.ty === "number") touchY = d.ty
    if (typeof d.td === "boolean") touchDown = d.td
  }

  function sendCommand(cmd) {
    if (deckSocket.connected) {
      deckSocket.write(cmd + "\n")
    }
  }

  Socket {
    id: deckSocket
    path: (Quickshell.env("XDG_RUNTIME_DIR") || "/run/user/1000") + "/wiiu-gamepad-deck.sock"
    connected: deckRoot.enabledHost
    parser: SplitParser {
      onRead: function(line) { deckRoot.applyState(line) }
    }
    onConnectedChanged: {
      if (connected) write("status\n")
    }
  }

  Timer {
    id: reconnectTimer
    interval: 2500
    running: deckRoot.enabledHost && !deckSocket.connected
    repeat: true
    onTriggered: {
      deckSocket.connected = false
      deckSocket.connected = true
    }
  }

  /* 1:1 matching keyboard rows with wiiu-gamepad-deck.c */
  readonly property var rowsNorm: [
    [
      { id: "r0_0", w: 1.15, l: "Esc", s: "Esc", fn: true },
      { id: "r0_1", w: 1.00, l: "1", s: "!" },
      { id: "r0_2", w: 1.00, l: "2", s: "@" },
      { id: "r0_3", w: 1.00, l: "3", s: "#" },
      { id: "r0_4", w: 1.00, l: "4", s: "$" },
      { id: "r0_5", w: 1.00, l: "5", s: "%" },
      { id: "r0_6", w: 1.00, l: "6", s: "^" },
      { id: "r0_7", w: 1.00, l: "7", s: "&" },
      { id: "r0_8", w: 1.00, l: "8", s: "*" },
      { id: "r0_9", w: 1.00, l: "9", s: "(" },
      { id: "r0_10", w: 1.00, l: "0", s: ")" },
      { id: "r0_11", w: 1.00, l: "-", s: "_" },
      { id: "r0_12", w: 1.00, l: "=", s: "+" },
      { id: "r0_13", w: 1.65, l: "⌫", s: "⌫", fn: true }
    ],
    [
      { id: "r1_0", w: 1.35, l: "Tab", s: "Tab", fn: true },
      { id: "r1_1", w: 1.00, l: "q", s: "Q" },
      { id: "r1_2", w: 1.00, l: "w", s: "W" },
      { id: "r1_3", w: 1.00, l: "e", s: "E" },
      { id: "r1_4", w: 1.00, l: "r", s: "R" },
      { id: "r1_5", w: 1.00, l: "t", s: "T" },
      { id: "r1_6", w: 1.00, l: "y", s: "Y" },
      { id: "r1_7", w: 1.00, l: "u", s: "U" },
      { id: "r1_8", w: 1.00, l: "i", s: "I" },
      { id: "r1_9", w: 1.00, l: "o", s: "O" },
      { id: "r1_10", w: 1.00, l: "p", s: "P" },
      { id: "r1_11", w: 1.00, l: "[", s: "{" },
      { id: "r1_12", w: 1.00, l: "]", s: "}" },
      { id: "r1_13", w: 1.45, l: "\\", s: "|" }
    ],
    [
      { id: "r2_0", w: 1.65, l: "Sym", s: "Sym", fn: true, mod: "sym" },
      { id: "r2_1", w: 1.00, l: "a", s: "A" },
      { id: "r2_2", w: 1.00, l: "s", s: "S" },
      { id: "r2_3", w: 1.00, l: "d", s: "D" },
      { id: "r2_4", w: 1.00, l: "f", s: "F" },
      { id: "r2_5", w: 1.00, l: "g", s: "G" },
      { id: "r2_6", w: 1.00, l: "h", s: "H" },
      { id: "r2_7", w: 1.00, l: "j", s: "J" },
      { id: "r2_8", w: 1.00, l: "k", s: "K" },
      { id: "r2_9", w: 1.00, l: "l", s: "L" },
      { id: "r2_10", w: 1.00, l: ";", s: ":" },
      { id: "r2_11", w: 1.00, l: "'", s: "\"" },
      { id: "r2_12", w: 2.15, l: "↵ Enter", s: "↵ Enter", fn: true, accent: true }
    ],
    [
      { id: "r3_0", w: 2.00, l: "⇧ Shift", s: "⇧ SHIFT", fn: true, mod: "shift" },
      { id: "r3_1", w: 1.00, l: "z", s: "Z" },
      { id: "r3_2", w: 1.00, l: "x", s: "X" },
      { id: "r3_3", w: 1.00, l: "c", s: "C" },
      { id: "r3_4", w: 1.00, l: "v", s: "V" },
      { id: "r3_5", w: 1.00, l: "b", s: "B" },
      { id: "r3_6", w: 1.00, l: "n", s: "N" },
      { id: "r3_7", w: 1.00, l: "m", s: "M" },
      { id: "r3_8", w: 1.00, l: ",", s: "<" },
      { id: "r3_9", w: 1.00, l: ".", s: ">" },
      { id: "r3_10", w: 1.00, l: "/", s: "?" },
      { id: "r3_11", w: 1.15, l: "↑", s: "↑", fn: true },
      { id: "r3_12", w: 1.65, l: "⇧", s: "⇧", fn: true, mod: "shift" }
    ],
    [
      { id: "r4_0", w: 1.50, l: "Ctrl", s: "Ctrl", fn: true, mod: "ctrl" },
      { id: "r4_1", w: 1.50, l: "Super", s: "Super", fn: true, mod: "super" },
      { id: "r4_2", w: 1.40, l: "Alt", s: "Alt", fn: true, mod: "alt" },
      { id: "r4_3", w: 6.95, l: "Space", s: "Space" },
      { id: "r4_4", w: 1.15, l: "←", s: "←", fn: true },
      { id: "r4_5", w: 1.15, l: "↓", s: "↓", fn: true },
      { id: "r4_6", w: 1.15, l: "→", s: "→", fn: true }
    ]
  ]

  readonly property var rowsSym: [
    [
      { id: "r0_0", w: 1.15, l: "Esc", s: "Esc", fn: true },
      { id: "r0_1", w: 1.00, l: "F1", s: "F1", fn: true },
      { id: "r0_2", w: 1.00, l: "F2", s: "F2", fn: true },
      { id: "r0_3", w: 1.00, l: "F3", s: "F3", fn: true },
      { id: "r0_4", w: 1.00, l: "F4", s: "F4", fn: true },
      { id: "r0_5", w: 1.00, l: "F5", s: "F5", fn: true },
      { id: "r0_6", w: 1.00, l: "F6", s: "F6", fn: true },
      { id: "r0_7", w: 1.00, l: "F7", s: "F7", fn: true },
      { id: "r0_8", w: 1.00, l: "F8", s: "F8", fn: true },
      { id: "r0_9", w: 1.00, l: "F9", s: "F9", fn: true },
      { id: "r0_10", w: 1.00, l: "F10", s: "F10", fn: true },
      { id: "r0_11", w: 1.00, l: "F11", s: "F11", fn: true },
      { id: "r0_12", w: 1.00, l: "F12", s: "F12", fn: true },
      { id: "r0_13", w: 1.65, l: "Del", s: "Del", fn: true }
    ],
    [
      { id: "r1_0", w: 1.35, l: "Tab", s: "Tab", fn: true },
      { id: "r1_1", w: 1.00, l: "!", s: "!" },
      { id: "r1_2", w: 1.00, l: "@", s: "@" },
      { id: "r1_3", w: 1.00, l: "#", s: "#" },
      { id: "r1_4", w: 1.00, l: "$", s: "$" },
      { id: "r1_5", w: 1.00, l: "%", s: "%" },
      { id: "r1_6", w: 1.00, l: "^", s: "^" },
      { id: "r1_7", w: 1.00, l: "&", s: "&" },
      { id: "r1_8", w: 1.00, l: "*", s: "*" },
      { id: "r1_9", w: 1.00, l: "(", s: "(" },
      { id: "r1_10", w: 1.00, l: ")", s: ")" },
      { id: "r1_11", w: 1.00, l: "_", s: "_" },
      { id: "r1_12", w: 1.00, l: "+", s: "+" },
      { id: "r1_13", w: 1.45, l: "|", s: "|" }
    ],
    [
      { id: "r2_0", w: 1.65, l: "ABC", s: "ABC", fn: true, mod: "sym" },
      { id: "r2_1", w: 1.00, l: "~", s: "~" },
      { id: "r2_2", w: 1.00, l: "`", s: "`" },
      { id: "r2_3", w: 1.00, l: "[", s: "[" },
      { id: "r2_4", w: 1.00, l: "]", s: "]" },
      { id: "r2_5", w: 1.00, l: "{", s: "{" },
      { id: "r2_6", w: 1.00, l: "}", s: "}" },
      { id: "r2_7", w: 1.00, l: ":", s: ":" },
      { id: "r2_8", w: 1.00, l: "\"", s: "\"" },
      { id: "r2_9", w: 1.00, l: "Home", s: "Home", fn: true },
      { id: "r2_10", w: 1.00, l: "PgUp", s: "PgUp", fn: true },
      { id: "r2_11", w: 1.00, l: "End", s: "End", fn: true },
      { id: "r2_12", w: 2.15, l: "↵ Enter", s: "↵ Enter", fn: true, accent: true }
    ],
    [
      { id: "r3_0", w: 2.00, l: "⇧ Shift", s: "⇧ SHIFT", fn: true, mod: "shift" },
      { id: "r3_1", w: 1.00, l: "<", s: "<" },
      { id: "r3_2", w: 1.00, l: ">", s: ">" },
      { id: "r3_3", w: 1.00, l: "?", s: "?" },
      { id: "r3_4", w: 1.00, l: "/", s: "/" },
      { id: "r3_5", w: 1.00, l: "\\", s: "\\" },
      { id: "r3_6", w: 1.00, l: "-", s: "-" },
      { id: "r3_7", w: 1.00, l: "=", s: "=" },
      { id: "r3_8", w: 1.00, l: "PgDn", s: "PgDn", fn: true },
      { id: "r3_9", w: 1.00, l: "Ins", s: "Ins", fn: true },
      { id: "r3_10", w: 1.00, l: "⌫", s: "⌫", fn: true },
      { id: "r3_11", w: 1.15, l: "↑", s: "↑", fn: true },
      { id: "r3_12", w: 1.65, l: "⇧", s: "⇧", fn: true, mod: "shift" }
    ],
    [
      { id: "r4_0", w: 1.50, l: "Ctrl", s: "Ctrl", fn: true, mod: "ctrl" },
      { id: "r4_1", w: 1.50, l: "Super", s: "Super", fn: true, mod: "super" },
      { id: "r4_2", w: 1.40, l: "Alt", s: "Alt", fn: true, mod: "alt" },
      { id: "r4_3", w: 6.95, l: "Space", s: "Space" },
      { id: "r4_4", w: 1.15, l: "←", s: "←", fn: true },
      { id: "r4_5", w: 1.15, l: "↓", s: "↓", fn: true },
      { id: "r4_6", w: 1.15, l: "→", s: "→", fn: true }
    ]
  ]

  function modLevel(modName) {
    if (modName === "shift") return deckRoot.modShift
    if (modName === "ctrl") return deckRoot.modCtrl
    if (modName === "alt") return deckRoot.modAlt
    if (modName === "super") return deckRoot.modSuper
    if (modName === "sym") return deckRoot.symLayer ? 2 : 0
    return 0
  }

  Variants {
    model: deckRoot.targetScreens

    PanelWindow {
      id: win
      required property var modelData

      screen: modelData
      color: Commons.Color.popups.background
      anchors { top: true; bottom: true; left: true; right: true }
      exclusionMode: ExclusionMode.Ignore
      mask: Region {}
      WlrLayershell.layer: WlrLayer.Overlay
      WlrLayershell.keyboardFocus: WlrKeyboardFocus.None
      WlrLayershell.namespace: "omarchy-gamepad-deck"

      readonly property color bg: Commons.Color.popups.background
      readonly property color fg: Commons.Color.popups.text
      readonly property color acc: Commons.Color.accent
      readonly property color surf: Qt.rgba(fg.r, fg.g, fg.b, 0.08)
      readonly property color surfFn: Qt.rgba(fg.r, fg.g, fg.b, 0.14)
      readonly property color surfEdge: Qt.rgba(fg.r, fg.g, fg.b, 0.18)

      Item {
        id: canvas
        width: 854
        height: 480
        transform: Scale {
          xScale: win.width / 854.0
          yScale: win.height / 480.0
        }

        /* ---------------- TOP BAR (y: 0..46) ---------------- */
        Repeater {
          model: [
            { id: "tab_split",    x: 8,   w: 108, label: "󰌌 Split",    sel: deckRoot.deckMode === "split",    exit: false },
            { id: "tab_trackpad", x: 122, w: 124, label: "󰟸 Trackpad", sel: deckRoot.deckMode === "trackpad", exit: false },
            { id: "tab_keyboard", x: 252, w: 124, label: "󰌌 Keyboard", sel: deckRoot.deckMode === "keyboard", exit: false },
            { id: "btn_menu",     x: 398, w: 96,  label: "󰍜 Menu",     sel: false,                            exit: false },
            { id: "btn_term",     x: 500, w: 96,  label: "󰆍 Term",     sel: false,                            exit: false },
            { id: "btn_close",    x: 602, w: 96,  label: "󰖭 Close",    sel: false,                            exit: false },
            { id: "btn_exit",     x: 734, w: 112, label: "✕ HOME",     sel: false,                            exit: true  }
          ]

          Rectangle {
            required property var modelData
            readonly property bool isDown: deckRoot.pressedId === modelData.id
            x: modelData.x
            y: 4
            width: modelData.w
            height: 38
            radius: 7
            color: isDown
              ? win.acc
              : (modelData.sel
                ? Qt.rgba(win.acc.r, win.acc.g, win.acc.b, 0.28)
                : (modelData.exit ? Qt.rgba(Commons.Color.urgent.r, Commons.Color.urgent.g, Commons.Color.urgent.b, 0.22) : win.surfFn))
            border.width: modelData.sel ? 2 : 1
            border.color: modelData.sel
              ? win.acc
              : (modelData.exit ? Qt.rgba(Commons.Color.urgent.r, Commons.Color.urgent.g, Commons.Color.urgent.b, 0.55) : win.surfEdge)

            Text {
              anchors.centerIn: parent
              textFormat: Text.PlainText
              text: modelData.label
              color: isDown ? win.bg : win.fg
              font.family: Style.font.family
              font.pixelSize: 13
              font.bold: Boolean(modelData.sel || modelData.exit)
            }
          }
        }

        /* ---------------- TRACKPAD ZONE (split & trackpad modes) ---------------- */
        Rectangle {
          id: tpPad
          visible: deckRoot.deckMode === "split" || deckRoot.deckMode === "trackpad"
          x: 8
          y: 50
          width: deckRoot.deckMode === "trackpad" ? 738 : 634
          height: deckRoot.deckMode === "trackpad" ? 344 : 150
          radius: 10
          color: Qt.rgba(win.fg.r, win.fg.g, win.fg.b, 0.05)
          border.width: 1
          border.color: Qt.rgba(win.acc.r, win.acc.g, win.acc.b, 0.35)

          Column {
            anchors.centerIn: parent
            spacing: 4
            opacity: 0.48

            Text {
              anchors.horizontalCenter: parent.horizontalCenter
              textFormat: Text.PlainText
              text: deckRoot.deckMode === "trackpad" ? "TRACKPAD" : "TRACKPAD  ·  TAP = CLICK  ·  DOUBLE-TAP = DRAG"
              color: win.fg
              font.family: Style.font.family
              font.pixelSize: deckRoot.deckMode === "trackpad" ? 18 : 12
              font.bold: true
            }

            Text {
              anchors.horizontalCenter: parent.horizontalCenter
              textFormat: Text.PlainText
              text: "L/ZL Click  ·  R/ZR Right-Click  ·  R-Stick Scroll  ·  Y Mode  ·  HOME Exit"
              color: win.fg
              font.family: Style.font.family
              font.pixelSize: 11
            }
          }

          /* Glowing touch indicator dot */
          Rectangle {
            visible: deckRoot.touchDown &&
                     deckRoot.touchX >= tpPad.x && deckRoot.touchX <= tpPad.x + tpPad.width &&
                     deckRoot.touchY >= tpPad.y && deckRoot.touchY <= tpPad.y + tpPad.height
            x: deckRoot.touchX - tpPad.x - 14
            y: deckRoot.touchY - tpPad.y - 14
            width: 28
            height: 28
            radius: 14
            color: Qt.rgba(win.acc.r, win.acc.g, win.acc.b, 0.35)
            border.width: 2
            border.color: win.acc
          }
        }

        /* ---------------- VERTICAL SCROLL STRIP ---------------- */
        Rectangle {
          id: scrollStrip
          visible: deckRoot.deckMode === "split" || deckRoot.deckMode === "trackpad"
          x: deckRoot.deckMode === "trackpad" ? 754 : 650
          y: 50
          width: deckRoot.deckMode === "trackpad" ? 92 : 66
          height: deckRoot.deckMode === "trackpad" ? 344 : 150
          radius: 10
          color: Qt.rgba(win.fg.r, win.fg.g, win.fg.b, 0.07)
          border.width: 1
          border.color: win.surfEdge

          Column {
            anchors.centerIn: parent
            spacing: 8
            opacity: 0.6

            Text {
              anchors.horizontalCenter: parent.horizontalCenter
              textFormat: Text.PlainText
              text: "▲"
              color: win.acc
              font.pixelSize: 12
            }
            Text {
              anchors.horizontalCenter: parent.horizontalCenter
              textFormat: Text.PlainText
              text: "SCR"
              color: win.fg
              font.family: Style.font.family
              font.pixelSize: 11
              font.bold: true
            }
            Text {
              anchors.horizontalCenter: parent.horizontalCenter
              textFormat: Text.PlainText
              text: "▼"
              color: win.acc
              font.pixelSize: 12
            }
          }

          Rectangle {
            visible: deckRoot.touchDown &&
                     deckRoot.touchX >= scrollStrip.x && deckRoot.touchX <= scrollStrip.x + scrollStrip.width &&
                     deckRoot.touchY >= scrollStrip.y && deckRoot.touchY <= scrollStrip.y + scrollStrip.height
            x: 8
            y: Math.max(8, Math.min(scrollStrip.height - 20, deckRoot.touchY - scrollStrip.y - 6))
            width: scrollStrip.width - 16
            height: 12
            radius: 6
            color: win.acc
          }
        }

        /* ---------------- MOUSE BUTTONS (SPLIT MODE) ---------------- */
        Repeater {
          model: deckRoot.deckMode === "split" ? [
            { id: "lmb", x: 724, y: 50,  w: 122, h: 54, label: "Left Click" },
            { id: "rmb", x: 724, y: 110, w: 122, h: 48, label: "Right Click" },
            { id: "mmb", x: 724, y: 164, w: 122, h: 36, label: "Middle" }
          ] : (deckRoot.deckMode === "trackpad" ? [
            { id: "lmb", x: 8,   y: 402, w: 366, h: 70, label: "Left Click" },
            { id: "mmb", x: 382, y: 402, w: 90,  h: 70, label: "Mid" },
            { id: "rmb", x: 480, y: 402, w: 366, h: 70, label: "Right Click" }
          ] : [])

          Rectangle {
            required property var modelData
            readonly property bool isDown: deckRoot.pressedId === modelData.id
            x: modelData.x
            y: modelData.y
            width: modelData.w
            height: modelData.h
            radius: 8
            color: isDown ? win.acc : win.surfFn
            border.width: 1
            border.color: isDown ? win.acc : win.surfEdge

            Text {
              anchors.centerIn: parent
              textFormat: Text.PlainText
              text: modelData.label
              color: isDown ? win.bg : win.fg
              font.family: Style.font.family
              font.pixelSize: deckRoot.deckMode === "trackpad" ? 15 : 12
              font.bold: true
            }
          }
        }

        /* ---------------- 5-ROW TOUCH KEYBOARD (SPLIT & FULL KB) ---------------- */
        Item {
          id: kbArea
          visible: deckRoot.deckMode === "split" || deckRoot.deckMode === "keyboard"
          x: 8
          y: deckRoot.deckMode === "keyboard" ? 50 : 206
          width: 838
          height: deckRoot.deckMode === "keyboard" ? 424 : 268

          readonly property real gapY: deckRoot.deckMode === "keyboard" ? 6 : 4
          readonly property real rowH: (height - 4 * gapY) / 5
          readonly property var activeRows: deckRoot.symLayer ? deckRoot.rowsSym : deckRoot.rowsNorm

          Repeater {
            model: 5

            Item {
              id: rowItem
              required property int index
              readonly property var rowKeys: kbArea.activeRows[index]
              readonly property real totalW: {
                let s = 0
                for (let i = 0; i < rowKeys.length; i++) s += rowKeys[i].w
                return s
              }
              readonly property real usableW: kbArea.width - 4 * (rowKeys.length - 1)

              x: 0
              y: index * (kbArea.rowH + kbArea.gapY)
              width: kbArea.width
              height: kbArea.rowH

              Repeater {
                model: rowItem.rowKeys

                Rectangle {
                  required property var modelData
                  required property int index

                  readonly property real xPos: {
                    let cx = 0
                    for (let i = 0; i < index; i++) {
                      cx += rowItem.usableW * (rowItem.rowKeys[i].w / rowItem.totalW) + 4
                    }
                    return cx
                  }
                  readonly property int mlvl: modelData.mod ? deckRoot.modLevel(modelData.mod) : 0
                  readonly property bool isDown: deckRoot.pressedId === modelData.id

                  x: xPos
                  y: 0
                  width: rowItem.usableW * (modelData.w / rowItem.totalW)
                  height: rowItem.height
                  radius: 6
                  color: isDown
                    ? win.acc
                    : (mlvl === 2
                      ? win.acc
                      : (mlvl === 1
                        ? Qt.rgba(win.acc.r, win.acc.g, win.acc.b, 0.32)
                        : (modelData.accent
                          ? Qt.rgba(win.acc.r, win.acc.g, win.acc.b, 0.22)
                          : (modelData.fn ? win.surfFn : win.surf))))
                  border.width: (mlvl > 0 || isDown) ? 2 : 1
                  border.color: (mlvl > 0 || isDown || modelData.accent) ? win.acc : win.surfEdge

                  Text {
                    anchors.centerIn: parent
                    textFormat: Text.PlainText
                    text: (deckRoot.modShift > 0 && !deckRoot.symLayer) ? modelData.s : modelData.l
                    color: (isDown || mlvl === 2) ? win.bg : win.fg
                    font.family: Style.font.family
                    font.pixelSize: deckRoot.deckMode === "keyboard"
                      ? (modelData.fn ? 15 : 20)
                      : (modelData.fn ? 12 : 16)
                    font.bold: Boolean(!modelData.fn || mlvl > 0 || modelData.accent)
                  }
                }
              }
            }
          }
        }
      }
    }
  }
}
