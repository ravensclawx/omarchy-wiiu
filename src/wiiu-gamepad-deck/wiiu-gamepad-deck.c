/*
 * wiiu-gamepad-deck: Native Wayland Touch Keyboard + Precision Trackpad daemon
 * for the Nintendo Wii U GamePad (DRH/DRC, 854x480 LVDS-1).
 *
 * - Passively listens for the GamePad HOME button (BTN_MODE) when inactive.
 * - On toggle ON: switches LVDS-1 to extended 854x480 via wiiu-drc-ctl,
 *   exclusively grabs GamePad Touch & Joypad (EVIOCGRAB) so the TV cursor
 *   never jumps and TV windows never lose focus, and injects virtual keyboard
 *   (zwp_virtual_keyboard_v1) + relative pointer (zwlr_virtual_pointer_v1)
 *   events directly into Hyprland.
 * - Broadcasts compact newline-delimited JSON state over a UNIX socket
 *   ($XDG_RUNTIME_DIR/wiiu-gamepad-deck.sock) to the Omarchy QML Deck overlay
 *   on LVDS-1, and accepts control commands via --ctl <cmd>.
 */

#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

#include "virtual-keyboard-unstable-v1-client-protocol.h"
#include "wlr-virtual-pointer-unstable-v1-client-protocol.h"

#define SCREEN_W 854
#define SCREEN_H 480

#define TOUCH_MIN_X 100
#define TOUCH_MAX_X 3996
#define TOUCH_MIN_Y 200
#define TOUCH_MAX_Y 3896

#define STICK_MIN 900
#define STICK_MAX 3200
#define STICK_CENTER 2050
#define STICK_DEADZONE 260

#define MAX_EVDEVS 8
#define MAX_CLIENTS 16

typedef enum {
    MODE_SPLIT = 0,
    MODE_TRACKPAD = 1,
    MODE_KEYBOARD = 2
} DeckMode;

typedef enum {
    MOD_OFF = 0,
    MOD_ARMED = 1,
    MOD_LOCKED = 2
} ModState;

typedef enum {
    ACT_NONE = 0,
    ACT_KEY,
    ACT_SHIFT_KEY,     /* emit key with Shift temporarily held (e.g. '!' = Shift+1) */
    ACT_MOD_SHIFT,
    ACT_MOD_CTRL,
    ACT_MOD_ALT,
    ACT_MOD_SUPER,
    ACT_TOGGLE_SYM,
    ACT_MODE_SPLIT,
    ACT_MODE_TRACKPAD,
    ACT_MODE_KEYBOARD,
    ACT_SHORTCUT_MENU,
    ACT_SHORTCUT_TERM,
    ACT_SHORTCUT_CLOSE,
    ACT_EXIT_DECK,
    ACT_MOUSE_LMB,
    ACT_MOUSE_RMB,
    ACT_MOUSE_MMB
} KeyAction;

typedef struct {
    const char *id;
    double weight;
    KeyAction act;
    uint32_t code;
} KeyDef;

/* Shared 5-row keyboard layout matching DeckOverlay.qml 1:1 */
static const KeyDef kRow0Norm[] = {
    {"r0_0", 1.15, ACT_KEY, KEY_ESC},
    {"r0_1", 1.00, ACT_KEY, KEY_1},
    {"r0_2", 1.00, ACT_KEY, KEY_2},
    {"r0_3", 1.00, ACT_KEY, KEY_3},
    {"r0_4", 1.00, ACT_KEY, KEY_4},
    {"r0_5", 1.00, ACT_KEY, KEY_5},
    {"r0_6", 1.00, ACT_KEY, KEY_6},
    {"r0_7", 1.00, ACT_KEY, KEY_7},
    {"r0_8", 1.00, ACT_KEY, KEY_8},
    {"r0_9", 1.00, ACT_KEY, KEY_9},
    {"r0_10", 1.00, ACT_KEY, KEY_0},
    {"r0_11", 1.00, ACT_KEY, KEY_MINUS},
    {"r0_12", 1.00, ACT_KEY, KEY_EQUAL},
    {"r0_13", 1.65, ACT_KEY, KEY_BACKSPACE},
};

static const KeyDef kRow1Norm[] = {
    {"r1_0", 1.35, ACT_KEY, KEY_TAB},
    {"r1_1", 1.00, ACT_KEY, KEY_Q},
    {"r1_2", 1.00, ACT_KEY, KEY_W},
    {"r1_3", 1.00, ACT_KEY, KEY_E},
    {"r1_4", 1.00, ACT_KEY, KEY_R},
    {"r1_5", 1.00, ACT_KEY, KEY_T},
    {"r1_6", 1.00, ACT_KEY, KEY_Y},
    {"r1_7", 1.00, ACT_KEY, KEY_U},
    {"r1_8", 1.00, ACT_KEY, KEY_I},
    {"r1_9", 1.00, ACT_KEY, KEY_O},
    {"r1_10", 1.00, ACT_KEY, KEY_P},
    {"r1_11", 1.00, ACT_KEY, KEY_LEFTBRACE},
    {"r1_12", 1.00, ACT_KEY, KEY_RIGHTBRACE},
    {"r1_13", 1.45, ACT_KEY, KEY_BACKSLASH},
};

static const KeyDef kRow2Norm[] = {
    {"r2_0", 1.65, ACT_TOGGLE_SYM, 0},
    {"r2_1", 1.00, ACT_KEY, KEY_A},
    {"r2_2", 1.00, ACT_KEY, KEY_S},
    {"r2_3", 1.00, ACT_KEY, KEY_D},
    {"r2_4", 1.00, ACT_KEY, KEY_F},
    {"r2_5", 1.00, ACT_KEY, KEY_G},
    {"r2_6", 1.00, ACT_KEY, KEY_H},
    {"r2_7", 1.00, ACT_KEY, KEY_J},
    {"r2_8", 1.00, ACT_KEY, KEY_K},
    {"r2_9", 1.00, ACT_KEY, KEY_L},
    {"r2_10", 1.00, ACT_KEY, KEY_SEMICOLON},
    {"r2_11", 1.00, ACT_KEY, KEY_APOSTROPHE},
    {"r2_12", 2.15, ACT_KEY, KEY_ENTER},
};

static const KeyDef kRow3Norm[] = {
    {"r3_0", 2.00, ACT_MOD_SHIFT, 0},
    {"r3_1", 1.00, ACT_KEY, KEY_Z},
    {"r3_2", 1.00, ACT_KEY, KEY_X},
    {"r3_3", 1.00, ACT_KEY, KEY_C},
    {"r3_4", 1.00, ACT_KEY, KEY_V},
    {"r3_5", 1.00, ACT_KEY, KEY_B},
    {"r3_6", 1.00, ACT_KEY, KEY_N},
    {"r3_7", 1.00, ACT_KEY, KEY_M},
    {"r3_8", 1.00, ACT_KEY, KEY_COMMA},
    {"r3_9", 1.00, ACT_KEY, KEY_DOT},
    {"r3_10", 1.00, ACT_KEY, KEY_SLASH},
    {"r3_11", 1.15, ACT_KEY, KEY_UP},
    {"r3_12", 1.65, ACT_MOD_SHIFT, 0},
};

static const KeyDef kRow4Norm[] = {
    {"r4_0", 1.50, ACT_MOD_CTRL, 0},
    {"r4_1", 1.50, ACT_MOD_SUPER, 0},
    {"r4_2", 1.40, ACT_MOD_ALT, 0},
    {"r4_3", 6.95, ACT_KEY, KEY_SPACE},
    {"r4_4", 1.15, ACT_KEY, KEY_LEFT},
    {"r4_5", 1.15, ACT_KEY, KEY_DOWN},
    {"r4_6", 1.15, ACT_KEY, KEY_RIGHT},
};

/* Symbols & Function keys layer */
static const KeyDef kRow0Sym[] = {
    {"r0_0", 1.15, ACT_KEY, KEY_ESC},
    {"r0_1", 1.00, ACT_KEY, KEY_F1},
    {"r0_2", 1.00, ACT_KEY, KEY_F2},
    {"r0_3", 1.00, ACT_KEY, KEY_F3},
    {"r0_4", 1.00, ACT_KEY, KEY_F4},
    {"r0_5", 1.00, ACT_KEY, KEY_F5},
    {"r0_6", 1.00, ACT_KEY, KEY_F6},
    {"r0_7", 1.00, ACT_KEY, KEY_F7},
    {"r0_8", 1.00, ACT_KEY, KEY_F8},
    {"r0_9", 1.00, ACT_KEY, KEY_F9},
    {"r0_10", 1.00, ACT_KEY, KEY_F10},
    {"r0_11", 1.00, ACT_KEY, KEY_F11},
    {"r0_12", 1.00, ACT_KEY, KEY_F12},
    {"r0_13", 1.65, ACT_KEY, KEY_DELETE},
};

static const KeyDef kRow1Sym[] = {
    {"r1_0", 1.35, ACT_KEY, KEY_TAB},
    {"r1_1", 1.00, ACT_SHIFT_KEY, KEY_1},         /* ! */
    {"r1_2", 1.00, ACT_SHIFT_KEY, KEY_2},         /* @ */
    {"r1_3", 1.00, ACT_SHIFT_KEY, KEY_3},         /* # */
    {"r1_4", 1.00, ACT_SHIFT_KEY, KEY_4},         /* $ */
    {"r1_5", 1.00, ACT_SHIFT_KEY, KEY_5},         /* % */
    {"r1_6", 1.00, ACT_SHIFT_KEY, KEY_6},         /* ^ */
    {"r1_7", 1.00, ACT_SHIFT_KEY, KEY_7},         /* & */
    {"r1_8", 1.00, ACT_SHIFT_KEY, KEY_8},         /* * */
    {"r1_9", 1.00, ACT_SHIFT_KEY, KEY_9},         /* ( */
    {"r1_10", 1.00, ACT_SHIFT_KEY, KEY_0},        /* ) */
    {"r1_11", 1.00, ACT_SHIFT_KEY, KEY_MINUS},    /* _ */
    {"r1_12", 1.00, ACT_SHIFT_KEY, KEY_EQUAL},    /* + */
    {"r1_13", 1.45, ACT_SHIFT_KEY, KEY_BACKSLASH},/* | */
};

static const KeyDef kRow2Sym[] = {
    {"r2_0", 1.65, ACT_TOGGLE_SYM, 0},
    {"r2_1", 1.00, ACT_SHIFT_KEY, KEY_GRAVE},     /* ~ */
    {"r2_2", 1.00, ACT_KEY, KEY_GRAVE},           /* ` */
    {"r2_3", 1.00, ACT_KEY, KEY_LEFTBRACE},       /* [ */
    {"r2_4", 1.00, ACT_KEY, KEY_RIGHTBRACE},      /* ] */
    {"r2_5", 1.00, ACT_SHIFT_KEY, KEY_LEFTBRACE}, /* { */
    {"r2_6", 1.00, ACT_SHIFT_KEY, KEY_RIGHTBRACE},/* } */
    {"r2_7", 1.00, ACT_SHIFT_KEY, KEY_SEMICOLON}, /* : */
    {"r2_8", 1.00, ACT_SHIFT_KEY, KEY_APOSTROPHE},/* " */
    {"r2_9", 1.00, ACT_KEY, KEY_HOME},
    {"r2_10", 1.00, ACT_KEY, KEY_PAGEUP},
    {"r2_11", 1.00, ACT_KEY, KEY_END},
    {"r2_12", 2.15, ACT_KEY, KEY_ENTER},
};

static const KeyDef kRow3Sym[] = {
    {"r3_0", 2.00, ACT_MOD_SHIFT, 0},
    {"r3_1", 1.00, ACT_SHIFT_KEY, KEY_COMMA},     /* < */
    {"r3_2", 1.00, ACT_SHIFT_KEY, KEY_DOT},       /* > */
    {"r3_3", 1.00, ACT_SHIFT_KEY, KEY_SLASH},     /* ? */
    {"r3_4", 1.00, ACT_KEY, KEY_SLASH},           /* / */
    {"r3_5", 1.00, ACT_KEY, KEY_BACKSLASH},       /* \ */
    {"r3_6", 1.00, ACT_KEY, KEY_MINUS},           /* - */
    {"r3_7", 1.00, ACT_KEY, KEY_EQUAL},           /* = */
    {"r3_8", 1.00, ACT_KEY, KEY_PAGEDOWN},
    {"r3_9", 1.00, ACT_KEY, KEY_INSERT},
    {"r3_10", 1.00, ACT_KEY, KEY_BACKSPACE},
    {"r3_11", 1.15, ACT_KEY, KEY_UP},
    {"r3_12", 1.65, ACT_MOD_SHIFT, 0},
};

typedef struct {
    const KeyDef *keys;
    size_t count;
} RowSpec;

static const RowSpec kRowsNorm[5] = {
    {kRow0Norm, sizeof(kRow0Norm) / sizeof(kRow0Norm[0])},
    {kRow1Norm, sizeof(kRow1Norm) / sizeof(kRow1Norm[0])},
    {kRow2Norm, sizeof(kRow2Norm) / sizeof(kRow2Norm[0])},
    {kRow3Norm, sizeof(kRow3Norm) / sizeof(kRow3Norm[0])},
    {kRow4Norm, sizeof(kRow4Norm) / sizeof(kRow4Norm[0])},
};

static const RowSpec kRowsSym[5] = {
    {kRow0Sym, sizeof(kRow0Sym) / sizeof(kRow0Sym[0])},
    {kRow1Sym, sizeof(kRow1Sym) / sizeof(kRow1Sym[0])},
    {kRow2Sym, sizeof(kRow2Sym) / sizeof(kRow2Sym[0])},
    {kRow3Sym, sizeof(kRow3Sym) / sizeof(kRow3Sym[0])},
    {kRow4Norm, sizeof(kRow4Norm) / sizeof(kRow4Norm[0])},
};

/* Global daemon state */
typedef struct {
    int fd;
    bool is_touch;
    bool is_joy;
    bool grabbed;
    int raw_x;
    int raw_y;
    bool touch_down;
    int stick_lx, stick_ly, stick_rx, stick_ry;
} EvDev;

static volatile sig_atomic_t g_stop = 0;

static struct wl_display *g_dpy = NULL;
static struct wl_registry *g_reg = NULL;
static struct wl_seat *g_seat = NULL;
static struct zwp_virtual_keyboard_manager_v1 *g_vkbd_mgr = NULL;
static struct zwp_virtual_keyboard_v1 *g_vkbd = NULL;
static struct zwlr_virtual_pointer_manager_v1 *g_vptr_mgr = NULL;
static struct zwlr_virtual_pointer_v1 *g_vptr = NULL;

static uint32_t g_mod_shift_mask = 1u << 0;
static uint32_t g_mod_ctrl_mask  = 1u << 2;
static uint32_t g_mod_alt_mask   = 1u << 3;
static uint32_t g_mod_super_mask = 1u << 6;

static EvDev g_devs[MAX_EVDEVS];
static int g_ndevs = 0;

static int g_listen_fd = -1;
static int g_clients[MAX_CLIENTS];
static int g_nclients = 0;

static bool g_active = false;
static DeckMode g_mode = MODE_SPLIT;
static bool g_sym = false;
static ModState g_shift = MOD_OFF;
static ModState g_ctrl = MOD_OFF;
static ModState g_alt = MOD_OFF;
static ModState g_super = MOD_OFF;
static char g_prev_stream[32] = "mirror";

/* Touch tracking */
typedef enum {
    TOUCH_NONE = 0,
    TOUCH_TRACKPAD,
    TOUCH_SCROLL,
    TOUCH_KEY,
    TOUCH_BUTTON
} TouchZone;

static TouchZone g_tzone = TOUCH_NONE;
static char g_pressed_id[32] = "";
static KeyAction g_pressed_act = ACT_NONE;
static uint32_t g_pressed_code = 0;
static bool g_pressed_shift_temp = false;
static uint64_t g_key_down_ms = 0;
static uint64_t g_key_next_repeat_ms = 0;

static double g_tp_start_x = 0, g_tp_start_y = 0;
static double g_tp_last_x = 0, g_tp_last_y = 0;
static double g_tp_filt_x = 0, g_tp_filt_y = 0;
static double g_tp_travel = 0;
static uint64_t g_tp_down_ms = 0;
static uint64_t g_tp_last_tap_ms = 0;
static bool g_tp_dragging = false;
static bool g_mouse_lmb_held = false;
static bool g_mouse_rmb_held = false;
static bool g_mouse_mmb_held = false;

static int g_vis_x = -1, g_vis_y = -1;
static bool g_vis_down = false;
static uint64_t g_last_bcast_ms = 0;
static uint64_t g_last_home_ms = 0;
static uint64_t g_last_stick_ms = 0;

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)(ts.tv_nsec / 1000000ull);
}

static void on_sig(int sig) {
    (void)sig;
    g_stop = 1;
}

static void get_sock_path(char *out, size_t sz) {
    const char *xdg = getenv("XDG_RUNTIME_DIR");
    if (!xdg || !xdg[0]) xdg = "/run/user/1000";
    snprintf(out, sz, "%s/wiiu-gamepad-deck.sock", xdg);
}

static const char *mode_name(DeckMode m) {
    switch (m) {
        case MODE_TRACKPAD: return "trackpad";
        case MODE_KEYBOARD: return "keyboard";
        default: return "split";
    }
}

static void broadcast_state(bool force) {
    uint64_t t = now_ms();
    if (!force && (t - g_last_bcast_ms) < 33) return;
    g_last_bcast_ms = t;

    char buf[384];
    int n = snprintf(buf, sizeof(buf),
        "{\"active\":%s,\"mode\":\"%s\",\"sym\":%s,"
        "\"shift\":%d,\"ctrl\":%d,\"alt\":%d,\"super\":%d,"
        "\"pressed\":\"%s\",\"tx\":%d,\"ty\":%d,\"td\":%s}\n",
        g_active ? "true" : "false",
        mode_name(g_mode),
        g_sym ? "true" : "false",
        (int)g_shift, (int)g_ctrl, (int)g_alt, (int)g_super,
        g_pressed_id, g_vis_x, g_vis_y, g_vis_down ? "true" : "false");
    if (n <= 0) return;

    for (int i = 0; i < g_nclients; ) {
        ssize_t w = send(g_clients[i], buf, (size_t)n, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (w < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
            close(g_clients[i]);
            g_clients[i] = g_clients[--g_nclients];
        } else {
            i++;
        }
    }
}

/* ---------------- Wayland virtual keyboard & pointer ---------------- */

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *iface, uint32_t version) {
    (void)data;
    if (strcmp(iface, wl_seat_interface.name) == 0 && !g_seat) {
        g_seat = wl_registry_bind(reg, name, &wl_seat_interface, version < 7 ? version : 7);
    } else if (strcmp(iface, zwp_virtual_keyboard_manager_v1_interface.name) == 0 && !g_vkbd_mgr) {
        g_vkbd_mgr = wl_registry_bind(reg, name, &zwp_virtual_keyboard_manager_v1_interface, 1);
    } else if (strcmp(iface, zwlr_virtual_pointer_manager_v1_interface.name) == 0 && !g_vptr_mgr) {
        g_vptr_mgr = wl_registry_bind(reg, name, &zwlr_virtual_pointer_manager_v1_interface,
                                      version < 2 ? version : 2);
    }
}

static void reg_global_remove(void *data, struct wl_registry *reg, uint32_t name) {
    (void)data; (void)reg; (void)name;
}

static const struct wl_registry_listener kRegListener = {
    .global = reg_global,
    .global_remove = reg_global_remove,
};

static bool setup_wayland(void) {
    g_dpy = wl_display_connect(NULL);
    if (!g_dpy) {
        fprintf(stderr, "wiiu-gamepad-deck: wl_display_connect failed\n");
        return false;
    }
    g_reg = wl_display_get_registry(g_dpy);
    wl_registry_add_listener(g_reg, &kRegListener, NULL);
    wl_display_roundtrip(g_dpy);

    if (!g_seat || !g_vkbd_mgr || !g_vptr_mgr) {
        fprintf(stderr, "wiiu-gamepad-deck: missing Wayland virtual input globals (seat=%p kbd=%p ptr=%p)\n",
                (void*)g_seat, (void*)g_vkbd_mgr, (void*)g_vptr_mgr);
        return false;
    }

    g_vkbd = zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(g_vkbd_mgr, g_seat);
    g_vptr = zwlr_virtual_pointer_manager_v1_create_virtual_pointer(g_vptr_mgr, g_seat);

    /* Build a standard US evdev XKB keymap and upload to zwp_virtual_keyboard_v1 */
    struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    struct xkb_rule_names names = {
        .rules = "evdev",
        .model = "pc105",
        .layout = "us",
        .variant = "",
        .options = "",
    };
    struct xkb_keymap *km = xkb_keymap_new_from_names(ctx, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    if (!km) {
        fprintf(stderr, "wiiu-gamepad-deck: failed to compile US XKB keymap\n");
        xkb_context_unref(ctx);
        return false;
    }

    xkb_mod_index_t idx;
    if ((idx = xkb_keymap_mod_get_index(km, XKB_MOD_NAME_SHIFT)) != XKB_MOD_INVALID) g_mod_shift_mask = 1u << idx;
    if ((idx = xkb_keymap_mod_get_index(km, XKB_MOD_NAME_CTRL))  != XKB_MOD_INVALID) g_mod_ctrl_mask  = 1u << idx;
    if ((idx = xkb_keymap_mod_get_index(km, XKB_MOD_NAME_ALT))   != XKB_MOD_INVALID) g_mod_alt_mask   = 1u << idx;
    if ((idx = xkb_keymap_mod_get_index(km, XKB_MOD_NAME_LOGO))  != XKB_MOD_INVALID) g_mod_super_mask = 1u << idx;

    char *km_str = xkb_keymap_get_as_string(km, XKB_KEYMAP_FORMAT_TEXT_V1);
    size_t km_len = strlen(km_str) + 1;
    int mfd = memfd_create("wiiu-deck-keymap", MFD_CLOEXEC);
    if (mfd < 0 || ftruncate(mfd, (off_t)km_len) < 0 ||
        write(mfd, km_str, km_len) != (ssize_t)km_len) {
        fprintf(stderr, "wiiu-gamepad-deck: memfd keymap failed\n");
        if (mfd >= 0) close(mfd);
        free(km_str);
        xkb_keymap_unref(km);
        xkb_context_unref(ctx);
        return false;
    }
    lseek(mfd, 0, SEEK_SET);
    zwp_virtual_keyboard_v1_keymap(g_vkbd, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, mfd, (uint32_t)km_len);
    wl_display_roundtrip(g_dpy);

    close(mfd);
    free(km_str);
    xkb_keymap_unref(km);
    xkb_context_unref(ctx);
    return true;
}

static uint32_t current_mod_mask(bool temp_shift) {
    uint32_t m = 0;
    if (g_shift != MOD_OFF || temp_shift) m |= g_mod_shift_mask;
    if (g_ctrl  != MOD_OFF) m |= g_mod_ctrl_mask;
    if (g_alt   != MOD_OFF) m |= g_mod_alt_mask;
    if (g_super != MOD_OFF) m |= g_mod_super_mask;
    return m;
}

static void sync_vkbd_mods(bool temp_shift) {
    if (!g_vkbd) return;
    zwp_virtual_keyboard_v1_modifiers(g_vkbd, current_mod_mask(temp_shift), 0, 0, 0);
    wl_display_flush(g_dpy);
}

static void vkbd_key_event(uint32_t code, bool pressed, bool temp_shift) {
    if (!g_vkbd || code == 0) return;
    uint32_t ms = (uint32_t)now_ms();
    if (pressed) {
        zwp_virtual_keyboard_v1_modifiers(g_vkbd, current_mod_mask(temp_shift), 0, 0, 0);
        zwp_virtual_keyboard_v1_key(g_vkbd, ms, code, WL_KEYBOARD_KEY_STATE_PRESSED);
    } else {
        zwp_virtual_keyboard_v1_key(g_vkbd, ms, code, WL_KEYBOARD_KEY_STATE_RELEASED);
        /* Disarm single-shot sticky modifiers after key release */
        bool changed = false;
        if (g_shift == MOD_ARMED) { g_shift = MOD_OFF; changed = true; }
        if (g_ctrl  == MOD_ARMED) { g_ctrl  = MOD_OFF; changed = true; }
        if (g_alt   == MOD_ARMED) { g_alt   = MOD_OFF; changed = true; }
        if (g_super == MOD_ARMED) { g_super = MOD_OFF; changed = true; }
        zwp_virtual_keyboard_v1_modifiers(g_vkbd, current_mod_mask(false), 0, 0, 0);
        if (changed) broadcast_state(true);
    }
    wl_display_flush(g_dpy);
}

static void vkbd_tap_combo(uint32_t mod_mask, uint32_t keycode) {
    if (!g_vkbd) return;
    uint32_t ms = (uint32_t)now_ms();
    zwp_virtual_keyboard_v1_modifiers(g_vkbd, mod_mask, 0, 0, 0);
    zwp_virtual_keyboard_v1_key(g_vkbd, ms, keycode, WL_KEYBOARD_KEY_STATE_PRESSED);
    wl_display_flush(g_dpy);
    usleep(12000);
    zwp_virtual_keyboard_v1_key(g_vkbd, (uint32_t)now_ms(), keycode, WL_KEYBOARD_KEY_STATE_RELEASED);
    zwp_virtual_keyboard_v1_modifiers(g_vkbd, current_mod_mask(false), 0, 0, 0);
    wl_display_flush(g_dpy);
}

static void vptr_motion(double dx, double dy) {
    if (!g_vptr) return;
    zwlr_virtual_pointer_v1_motion(g_vptr, (uint32_t)now_ms(),
                                   wl_fixed_from_double(dx), wl_fixed_from_double(dy));
    zwlr_virtual_pointer_v1_frame(g_vptr);
    wl_display_flush(g_dpy);
}

static void vptr_button(uint32_t btn, bool pressed) {
    if (!g_vptr) return;
    zwlr_virtual_pointer_v1_button(g_vptr, (uint32_t)now_ms(), btn,
        pressed ? WL_POINTER_BUTTON_STATE_PRESSED : WL_POINTER_BUTTON_STATE_RELEASED);
    zwlr_virtual_pointer_v1_frame(g_vptr);
    wl_display_flush(g_dpy);
}

static void vptr_scroll(double dx, double dy) {
    if (!g_vptr) return;
    uint32_t ms = (uint32_t)now_ms();
    zwlr_virtual_pointer_v1_axis_source(g_vptr, WL_POINTER_AXIS_SOURCE_FINGER);
    if (fabs(dy) > 0.01)
        zwlr_virtual_pointer_v1_axis(g_vptr, ms, WL_POINTER_AXIS_VERTICAL_SCROLL, wl_fixed_from_double(dy));
    if (fabs(dx) > 0.01)
        zwlr_virtual_pointer_v1_axis(g_vptr, ms, WL_POINTER_AXIS_HORIZONTAL_SCROLL, wl_fixed_from_double(dx));
    zwlr_virtual_pointer_v1_frame(g_vptr);
    wl_display_flush(g_dpy);
}

/* ---------------- DRC display & evdev management ---------------- */

static void detect_current_stream(char *out, size_t sz) {
    snprintf(out, sz, "mirror");
    FILE *p = popen("wiiu-drc-ctl status 2>/dev/null", "r");
    if (!p) return;
    char buf[1024];
    size_t n = fread(buf, 1, sizeof(buf) - 1, p);
    pclose(p);
    buf[n] = 0;
    const char *m = strstr(buf, "\"stream\":\"");
    if (m) {
        m += 10;
        const char *e = strchr(m, '"');
        if (e && (size_t)(e - m) < sz) {
            memcpy(out, m, (size_t)(e - m));
            out[e - m] = 0;
        }
    }
}

static void set_grabs(bool grab) {
    for (int i = 0; i < g_ndevs; i++) {
        if (g_devs[i].fd < 0) continue;
        if (g_devs[i].grabbed == grab) continue;
        int val = grab ? 1 : 0;
        if (ioctl(g_devs[i].fd, EVIOCGRAB, (void*)(intptr_t)val) == 0) {
            g_devs[i].grabbed = grab;
        }
    }
}

static void release_all_held(void) {
    if (g_pressed_code && (g_pressed_act == ACT_KEY || g_pressed_act == ACT_SHIFT_KEY)) {
        vkbd_key_event(g_pressed_code, false, g_pressed_shift_temp);
    }
    g_pressed_code = 0;
    g_pressed_act = ACT_NONE;
    g_pressed_id[0] = 0;
    g_tzone = TOUCH_NONE;
    g_vis_down = false;
    g_shift = g_ctrl = g_alt = g_super = MOD_OFF;
    sync_vkbd_mods(false);

    if (g_tp_dragging || g_mouse_lmb_held) {
        vptr_button(BTN_LEFT, false);
        g_tp_dragging = false;
        g_mouse_lmb_held = false;
    }
    if (g_mouse_rmb_held) {
        vptr_button(BTN_RIGHT, false);
        g_mouse_rmb_held = false;
    }
    if (g_mouse_mmb_held) {
        vptr_button(BTN_MIDDLE, false);
        g_mouse_mmb_held = false;
    }
}

static void set_deck_active(bool on) {
    if (g_active == on) return;
    if (on) {
        g_active = true;
        set_grabs(true);
        broadcast_state(true);
    } else {
        release_all_held();
        g_active = false;
        set_grabs(false);
        broadcast_state(true);
    }
}

static void scan_evdevs(void) {
    for (int i = 0; i < g_ndevs; i++) {
        if (g_devs[i].fd >= 0) close(g_devs[i].fd);
    }
    g_ndevs = 0;

    DIR *d = opendir("/dev/input");
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && g_ndevs < MAX_EVDEVS) {
        if (strncmp(de->d_name, "event", 5) != 0) continue;
        char path[128];
        snprintf(path, sizeof(path), "/dev/input/%s", de->d_name);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        char name[128] = "";
        if (ioctl(fd, EVIOCGNAME(sizeof(name)), name) < 0) {
            close(fd);
            continue;
        }
        bool is_joy = (strstr(name, "Nintendo Wii U GamePad") && strstr(name, "Joypad"));
        bool is_touch = (strstr(name, "Nintendo Wii U GamePad") && strstr(name, "Touch"));
        if (!is_joy && !is_touch) {
            close(fd);
            continue;
        }
        EvDev *ev = &g_devs[g_ndevs++];
        memset(ev, 0, sizeof(*ev));
        ev->fd = fd;
        ev->is_joy = is_joy;
        ev->is_touch = is_touch;
        ev->stick_lx = ev->stick_ly = ev->stick_rx = ev->stick_ry = STICK_CENTER;
        if (g_active) {
            if (ioctl(fd, EVIOCGRAB, (void*)(intptr_t)1) == 0) ev->grabbed = true;
        }
    }
    closedir(d);
}

/* ---------------- Exact 854x480 Hit-Testing ---------------- */

static bool hit_rect(double x, double y, double rx, double ry, double rw, double rh) {
    return x >= rx && x < (rx + rw) && y >= ry && y < (ry + rh);
}

static bool hit_top_bar(double x, double y, char *out_id, size_t idsz, KeyAction *out_act) {
    if (y >= 46.0) return false;
    struct { const char *id; double x, w; KeyAction act; } items[] = {
        {"tab_split",    8,   108, ACT_MODE_SPLIT},
        {"tab_trackpad", 122, 124, ACT_MODE_TRACKPAD},
        {"tab_keyboard", 252, 124, ACT_MODE_KEYBOARD},
        {"btn_menu",     398, 96,  ACT_SHORTCUT_MENU},
        {"btn_term",     500, 96,  ACT_SHORTCUT_TERM},
        {"btn_close",    602, 96,  ACT_SHORTCUT_CLOSE},
        {"btn_exit",     734, 112, ACT_EXIT_DECK},
    };
    for (size_t i = 0; i < sizeof(items)/sizeof(items[0]); i++) {
        if (hit_rect(x, y, items[i].x, 4, items[i].w, 38)) {
            snprintf(out_id, idsz, "%s", items[i].id);
            *out_act = items[i].act;
            return true;
        }
    }
    return false;
}

static bool hit_keyboard(double x, double y, double kb_y, double kb_h,
                         char *out_id, size_t idsz, KeyAction *out_act, uint32_t *out_code) {
    if (y < kb_y || y >= kb_y + kb_h || x < 8.0 || x >= SCREEN_W - 8.0) return false;
    const double gap_y = (g_mode == MODE_KEYBOARD) ? 6.0 : 4.0;
    const double row_h = (kb_h - 4.0 * gap_y) / 5.0;
    int row = (int)((y - kb_y) / (row_h + gap_y));
    if (row < 0) row = 0;
    if (row > 4) row = 4;

    const RowSpec *rows = g_sym ? kRowsSym : kRowsNorm;
    const RowSpec *rs = &rows[row];
    double sum_w = 0.0;
    for (size_t i = 0; i < rs->count; i++) sum_w += rs->keys[i].weight;

    const double gap_x = 4.0;
    const double usable_w = (SCREEN_W - 16.0) - gap_x * (double)(rs->count - 1);
    double cx = 8.0;
    for (size_t i = 0; i < rs->count; i++) {
        double kw = usable_w * (rs->keys[i].weight / sum_w);
        if (x >= cx - 2.0 && x <= cx + kw + 2.0) {
            snprintf(out_id, idsz, "%s", rs->keys[i].id);
            *out_act = rs->keys[i].act;
            *out_code = rs->keys[i].code;
            return true;
        }
        cx += kw + gap_x;
    }
    return false;
}

static void toggle_mod(ModState *m) {
    if (*m == MOD_OFF) *m = MOD_ARMED;
    else if (*m == MOD_ARMED) *m = MOD_LOCKED;
    else *m = MOD_OFF;
    sync_vkbd_mods(false);
}

static void handle_touch_down(double px, double py) {
    g_vis_x = (int)px;
    g_vis_y = (int)py;
    g_vis_down = true;
    g_pressed_id[0] = 0;
    g_pressed_act = ACT_NONE;
    g_pressed_code = 0;
    g_tzone = TOUCH_NONE;

    /* 1. Top bar */
    if (hit_top_bar(px, py, g_pressed_id, sizeof(g_pressed_id), &g_pressed_act)) {
        g_tzone = TOUCH_BUTTON;
        broadcast_state(true);
        return;
    }

    /* 2. Trackpad / Scroll / Mouse button zones */
    if (g_mode == MODE_SPLIT) {
        if (hit_rect(px, py, 8, 50, 634, 150)) {
            g_tzone = TOUCH_TRACKPAD;
        } else if (hit_rect(px, py, 650, 50, 66, 150)) {
            g_tzone = TOUCH_SCROLL;
        } else if (hit_rect(px, py, 724, 50, 122, 54)) {
            g_tzone = TOUCH_BUTTON; g_pressed_act = ACT_MOUSE_LMB; snprintf(g_pressed_id, sizeof(g_pressed_id), "lmb");
            g_mouse_lmb_held = true; vptr_button(BTN_LEFT, true);
        } else if (hit_rect(px, py, 724, 110, 122, 48)) {
            g_tzone = TOUCH_BUTTON; g_pressed_act = ACT_MOUSE_RMB; snprintf(g_pressed_id, sizeof(g_pressed_id), "rmb");
            g_mouse_rmb_held = true; vptr_button(BTN_RIGHT, true);
        } else if (hit_rect(px, py, 724, 164, 122, 36)) {
            g_tzone = TOUCH_BUTTON; g_pressed_act = ACT_MOUSE_MMB; snprintf(g_pressed_id, sizeof(g_pressed_id), "mmb");
            g_mouse_mmb_held = true; vptr_button(BTN_MIDDLE, true);
        } else if (hit_keyboard(px, py, 206, 268, g_pressed_id, sizeof(g_pressed_id), &g_pressed_act, &g_pressed_code)) {
            g_tzone = TOUCH_KEY;
        }
    } else if (g_mode == MODE_TRACKPAD) {
        if (hit_rect(px, py, 8, 50, 738, 344)) {
            g_tzone = TOUCH_TRACKPAD;
        } else if (hit_rect(px, py, 754, 50, 92, 344)) {
            g_tzone = TOUCH_SCROLL;
        } else if (hit_rect(px, py, 8, 402, 366, 70)) {
            g_tzone = TOUCH_BUTTON; g_pressed_act = ACT_MOUSE_LMB; snprintf(g_pressed_id, sizeof(g_pressed_id), "lmb");
            g_mouse_lmb_held = true; vptr_button(BTN_LEFT, true);
        } else if (hit_rect(px, py, 382, 402, 90, 70)) {
            g_tzone = TOUCH_BUTTON; g_pressed_act = ACT_MOUSE_MMB; snprintf(g_pressed_id, sizeof(g_pressed_id), "mmb");
            g_mouse_mmb_held = true; vptr_button(BTN_MIDDLE, true);
        } else if (hit_rect(px, py, 480, 402, 366, 70)) {
            g_tzone = TOUCH_BUTTON; g_pressed_act = ACT_MOUSE_RMB; snprintf(g_pressed_id, sizeof(g_pressed_id), "rmb");
            g_mouse_rmb_held = true; vptr_button(BTN_RIGHT, true);
        }
    } else if (g_mode == MODE_KEYBOARD) {
        if (hit_keyboard(px, py, 50, 424, g_pressed_id, sizeof(g_pressed_id), &g_pressed_act, &g_pressed_code)) {
            g_tzone = TOUCH_KEY;
        }
    }

    if (g_tzone == TOUCH_TRACKPAD || g_tzone == TOUCH_SCROLL) {
        g_tp_start_x = g_tp_last_x = g_tp_filt_x = px;
        g_tp_start_y = g_tp_last_y = g_tp_filt_y = py;
        g_tp_travel = 0.0;
        g_tp_down_ms = now_ms();
        /* Double-tap & hold on trackpad starts click-and-drag! */
        if (g_tzone == TOUCH_TRACKPAD && (g_tp_down_ms - g_tp_last_tap_ms) < 280) {
            g_tp_dragging = true;
            vptr_button(BTN_LEFT, true);
        }
    } else if (g_tzone == TOUCH_KEY) {
        if (g_pressed_act == ACT_KEY || g_pressed_act == ACT_SHIFT_KEY) {
            g_pressed_shift_temp = (g_pressed_act == ACT_SHIFT_KEY);
            vkbd_key_event(g_pressed_code, true, g_pressed_shift_temp);
            g_key_down_ms = now_ms();
            g_key_next_repeat_ms = g_key_down_ms + 380;
        } else if (g_pressed_act == ACT_MOD_SHIFT) {
            toggle_mod(&g_shift);
        } else if (g_pressed_act == ACT_MOD_CTRL) {
            toggle_mod(&g_ctrl);
        } else if (g_pressed_act == ACT_MOD_ALT) {
            toggle_mod(&g_alt);
        } else if (g_pressed_act == ACT_MOD_SUPER) {
            toggle_mod(&g_super);
        } else if (g_pressed_act == ACT_TOGGLE_SYM) {
            g_sym = !g_sym;
        }
    }

    broadcast_state(true);
}

static void handle_touch_move(double px, double py) {
    g_vis_x = (int)px;
    g_vis_y = (int)py;
    if (g_tzone == TOUCH_TRACKPAD) {
        /* Gentle low-pass filter to eliminate resistive touch jitter */
        g_tp_filt_x = g_tp_filt_x * 0.35 + px * 0.65;
        g_tp_filt_y = g_tp_filt_y * 0.35 + py * 0.65;
        double dx = g_tp_filt_x - g_tp_last_x;
        double dy = g_tp_filt_y - g_tp_last_y;
        g_tp_last_x = g_tp_filt_x;
        g_tp_last_y = g_tp_filt_y;

        double step = hypot(dx, dy);
        g_tp_travel += step;
        if (g_tp_travel < 3.0) return; /* micro-deadzone keeps taps crisp */

        /* Smooth speed-adaptive pointer acceleration */
        double gain = 1.65 + fmin(step * 0.14, 2.2);
        vptr_motion(dx * gain, dy * gain);
        broadcast_state(false);
    } else if (g_tzone == TOUCH_SCROLL) {
        g_tp_filt_y = g_tp_filt_y * 0.4 + py * 0.6;
        double dy = g_tp_filt_y - g_tp_last_y;
        g_tp_last_y = g_tp_filt_y;
        if (fabs(dy) >= 0.8) {
            vptr_scroll(0.0, dy * 1.15);
            broadcast_state(false);
        }
    }
}

static void handle_touch_up(void) {
    uint64_t t = now_ms();
    if (g_tzone == TOUCH_TRACKPAD) {
        if (g_tp_dragging) {
            vptr_button(BTN_LEFT, false);
            g_tp_dragging = false;
        } else if ((t - g_tp_down_ms) < 240 && g_tp_travel < 12.0) {
            /* Clean tap-to-click! */
            vptr_button(BTN_LEFT, true);
            usleep(12000);
            vptr_button(BTN_LEFT, false);
            g_tp_last_tap_ms = t;
        }
    } else if (g_tzone == TOUCH_KEY) {
        if (g_pressed_act == ACT_KEY || g_pressed_act == ACT_SHIFT_KEY) {
            vkbd_key_event(g_pressed_code, false, g_pressed_shift_temp);
        }
    } else if (g_tzone == TOUCH_BUTTON) {
        switch (g_pressed_act) {
            case ACT_MOUSE_LMB: if (g_mouse_lmb_held) { vptr_button(BTN_LEFT, false); g_mouse_lmb_held = false; } break;
            case ACT_MOUSE_RMB: if (g_mouse_rmb_held) { vptr_button(BTN_RIGHT, false); g_mouse_rmb_held = false; } break;
            case ACT_MOUSE_MMB: if (g_mouse_mmb_held) { vptr_button(BTN_MIDDLE, false); g_mouse_mmb_held = false; } break;
            case ACT_MODE_SPLIT: g_mode = MODE_SPLIT; break;
            case ACT_MODE_TRACKPAD: g_mode = MODE_TRACKPAD; break;
            case ACT_MODE_KEYBOARD: g_mode = MODE_KEYBOARD; break;
            case ACT_SHORTCUT_MENU: vkbd_tap_combo(g_mod_super_mask, KEY_SPACE); break;
            case ACT_SHORTCUT_TERM: vkbd_tap_combo(g_mod_super_mask, KEY_ENTER); break;
            case ACT_SHORTCUT_CLOSE: vkbd_tap_combo(g_mod_super_mask, KEY_W); break;
            case ACT_EXIT_DECK: set_deck_active(false); return;
            default: break;
        }
    }

    g_tzone = TOUCH_NONE;
    g_pressed_act = ACT_NONE;
    g_pressed_code = 0;
    g_pressed_id[0] = 0;
    g_vis_down = false;
    broadcast_state(true);
}

static void process_evdev(EvDev *dev) {
    struct input_event ev;
    while (read(dev->fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
        if (dev->is_joy) {
            if (ev.type == EV_KEY) {
                /* HOME button (BTN_MODE) ALWAYS toggles Deck Mode! */
                if (ev.code == BTN_MODE && ev.value == 1) {
                    uint64_t t = now_ms();
                    if (t - g_last_home_ms > 350) {
                        g_last_home_ms = t;
                        set_deck_active(!g_active);
                    }
                    continue;
                }
                if (!g_active) continue;
                bool down = (ev.value != 0);
                switch (ev.code) {
                    case BTN_TL:
                    case BTN_TL2:
                        g_mouse_lmb_held = down;
                        vptr_button(BTN_LEFT, down);
                        break;
                    case BTN_TR:
                    case BTN_TR2:
                        g_mouse_rmb_held = down;
                        vptr_button(BTN_RIGHT, down);
                        break;
                    case BTN_DPAD_UP:    vkbd_key_event(KEY_UP, down, false); break;
                    case BTN_DPAD_DOWN:  vkbd_key_event(KEY_DOWN, down, false); break;
                    case BTN_DPAD_LEFT:  vkbd_key_event(KEY_LEFT, down, false); break;
                    case BTN_DPAD_RIGHT: vkbd_key_event(KEY_RIGHT, down, false); break;
                    case BTN_EAST: /* A */
                        if (g_mode == MODE_TRACKPAD) vptr_button(BTN_LEFT, down);
                        else vkbd_key_event(KEY_ENTER, down, false);
                        break;
                    case BTN_SOUTH: /* B */
                        if (g_mode == MODE_TRACKPAD) vkbd_key_event(KEY_ESC, down, false);
                        else vkbd_key_event(KEY_BACKSPACE, down, false);
                        break;
                    case BTN_WEST: /* Y -> cycle mode */
                        if (down) {
                            g_mode = (DeckMode)((g_mode + 1) % 3);
                            broadcast_state(true);
                        }
                        break;
                    case BTN_NORTH: /* X -> Omarchy Menu (Super+Space) */
                        if (down) vkbd_tap_combo(g_mod_super_mask, KEY_SPACE);
                        break;
                    case BTN_SELECT: /* Minus -> Esc */
                        vkbd_key_event(KEY_ESC, down, false);
                        break;
                    case BTN_START: /* Plus -> Tab */
                        vkbd_key_event(KEY_TAB, down, false);
                        break;
                    default: break;
                }
            } else if (ev.type == EV_ABS && g_active) {
                switch (ev.code) {
                    case ABS_X:  dev->stick_lx = ev.value; break;
                    case ABS_Y:  dev->stick_ly = ev.value; break;
                    case ABS_RX: dev->stick_rx = ev.value; break;
                    case ABS_RY: dev->stick_ry = ev.value; break;
                    default: break;
                }
            }
        } else if (dev->is_touch && g_active) {
            if (ev.type == EV_ABS) {
                if (ev.code == ABS_X) dev->raw_x = ev.value;
                else if (ev.code == ABS_Y) dev->raw_y = ev.value;
            } else if (ev.type == EV_KEY && ev.code == BTN_LEFT) {
                double px = (double)(dev->raw_x - TOUCH_MIN_X) * SCREEN_W / (double)(TOUCH_MAX_X - TOUCH_MIN_X);
                double py = (double)(dev->raw_y - TOUCH_MIN_Y) * SCREEN_H / (double)(TOUCH_MAX_Y - TOUCH_MIN_Y);
                if (px < 0) px = 0;
                if (px > SCREEN_W - 1) px = SCREEN_W - 1;
                if (py < 0) py = 0;
                if (py > SCREEN_H - 1) py = SCREEN_H - 1;

                if (ev.value == 1 && !dev->touch_down) {
                    dev->touch_down = true;
                    handle_touch_down(px, py);
                } else if (ev.value == 0 && dev->touch_down) {
                    dev->touch_down = false;
                    handle_touch_up();
                }
            } else if (ev.type == EV_SYN && ev.code == SYN_REPORT && dev->touch_down) {
                double px = (double)(dev->raw_x - TOUCH_MIN_X) * SCREEN_W / (double)(TOUCH_MAX_X - TOUCH_MIN_X);
                double py = (double)(dev->raw_y - TOUCH_MIN_Y) * SCREEN_H / (double)(TOUCH_MAX_Y - TOUCH_MIN_Y);
                if (px < 0) px = 0;
                if (px > SCREEN_W - 1) px = SCREEN_W - 1;
                if (py < 0) py = 0;
                if (py > SCREEN_H - 1) py = SCREEN_H - 1;
                handle_touch_move(px, py);
            }
        }
    }
}

static void tick_sticks_and_repeat(void) {
    if (!g_active) return;
    uint64_t t = now_ms();

    /* Software key repeat for held virtual touch keys */
    if (g_tzone == TOUCH_KEY && g_pressed_code &&
        (g_pressed_act == ACT_KEY || g_pressed_act == ACT_SHIFT_KEY) &&
        t >= g_key_next_repeat_ms) {
        /* Tap release+press cleanly for repeat */
        zwp_virtual_keyboard_v1_key(g_vkbd, (uint32_t)t, g_pressed_code, WL_KEYBOARD_KEY_STATE_RELEASED);
        zwp_virtual_keyboard_v1_key(g_vkbd, (uint32_t)t, g_pressed_code, WL_KEYBOARD_KEY_STATE_PRESSED);
        wl_display_flush(g_dpy);
        g_key_next_repeat_ms = t + 45;
    }

    /* Smooth 60Hz analog stick pointer & scrolling */
    if (t - g_last_stick_ms >= 16) {
        g_last_stick_ms = t;
        for (int i = 0; i < g_ndevs; i++) {
            if (!g_devs[i].is_joy) continue;
            int lx = g_devs[i].stick_lx - STICK_CENTER;
            int ly = g_devs[i].stick_ly - STICK_CENTER;
            int rx = g_devs[i].stick_rx - STICK_CENTER;
            int ry = g_devs[i].stick_ry - STICK_CENTER;

            if (abs(lx) > STICK_DEADZONE || abs(ly) > STICK_DEADZONE) {
                double nx = (abs(lx) > STICK_DEADZONE) ? (double)lx / 1150.0 : 0.0;
                double ny = (abs(ly) > STICK_DEADZONE) ? (double)ly / 1150.0 : 0.0;
                /* Non-linear curve for fine precision + fast sweep */
                double dx = nx * fabs(nx) * 14.0;
                double dy = ny * fabs(ny) * 14.0;
                vptr_motion(dx, dy);
            }
            if (abs(rx) > STICK_DEADZONE || abs(ry) > STICK_DEADZONE) {
                double sx = (abs(rx) > STICK_DEADZONE) ? ((double)rx / 1150.0) * 10.0 : 0.0;
                double sy = (abs(ry) > STICK_DEADZONE) ? ((double)ry / 1150.0) * 10.0 : 0.0;
                vptr_scroll(sx, sy);
            }
        }
    }
}

static void handle_client_cmd(int cfd, const char *cmd) {
    if (strncmp(cmd, "toggle", 6) == 0) {
        set_deck_active(!g_active);
    } else if (strncmp(cmd, "on", 2) == 0) {
        set_deck_active(true);
    } else if (strncmp(cmd, "off", 3) == 0) {
        set_deck_active(false);
    } else if (strncmp(cmd, "mode:", 5) == 0) {
        const char *m = cmd + 5;
        if (strncmp(m, "split", 5) == 0) g_mode = MODE_SPLIT;
        else if (strncmp(m, "trackpad", 8) == 0) g_mode = MODE_TRACKPAD;
        else if (strncmp(m, "keyboard", 8) == 0) g_mode = MODE_KEYBOARD;
        broadcast_state(true);
    } else if (strncmp(cmd, "status", 6) == 0) {
        char buf[384];
        int n = snprintf(buf, sizeof(buf),
            "{\"active\":%s,\"mode\":\"%s\",\"sym\":%s,"
            "\"shift\":%d,\"ctrl\":%d,\"alt\":%d,\"super\":%d,"
            "\"pressed\":\"%s\",\"tx\":%d,\"ty\":%d,\"td\":%s}\n",
            g_active ? "true" : "false", mode_name(g_mode), g_sym ? "true" : "false",
            (int)g_shift, (int)g_ctrl, (int)g_alt, (int)g_super,
            g_pressed_id, g_vis_x, g_vis_y, g_vis_down ? "true" : "false");
        if (n > 0) (void)send(cfd, buf, (size_t)n, MSG_NOSIGNAL);
    }
}

static int run_ctl_client(const char *cmd, bool watch) {
    char spath[256];
    get_sock_path(spath, sizeof(spath));
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return 1;
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    snprintf(sa.sun_path, sizeof(sa.sun_path), "%s", spath);
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        close(fd);
        return 1;
    }
    if (cmd && cmd[0]) {
        char line[128];
        int n = snprintf(line, sizeof(line), "%s\n", cmd);
        (void)write(fd, line, (size_t)n);
    }
    char buf[512];
    if (watch) {
        setvbuf(stdout, NULL, _IOLBF, 0);
        for (;;) {
            ssize_t r = read(fd, buf, sizeof(buf) - 1);
            if (r <= 0) break;
            buf[r] = 0;
            fputs(buf, stdout);
        }
    } else {
        struct pollfd p = { .fd = fd, .events = POLLIN };
        if (poll(&p, 1, 3000) > 0) {
            ssize_t r = read(fd, buf, sizeof(buf) - 1);
            if (r > 0) {
                buf[r] = 0;
                fputs(buf, stdout);
            }
        }
    }
    close(fd);
    return 0;
}

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "--watch") == 0) {
        return run_ctl_client("status", true);
    }
    if (argc >= 3 && strcmp(argv[1], "--ctl") == 0) {
        return run_ctl_client(argv[2], false);
    }

    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    signal(SIGPIPE, SIG_IGN);

    if (!setup_wayland()) return 1;
    scan_evdevs();

    char spath[256];
    get_sock_path(spath, sizeof(spath));
    unlink(spath);
    g_listen_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (g_listen_fd < 0) return 1;
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    snprintf(sa.sun_path, sizeof(sa.sun_path), "%s", spath);
    if (bind(g_listen_fd, (struct sockaddr *)&sa, sizeof(sa)) < 0 ||
        listen(g_listen_fd, 8) < 0) {
        perror("bind/listen");
        return 1;
    }

    fprintf(stderr, "wiiu-gamepad-deck: ready (%d DRC evdevs, sock=%s)\n", g_ndevs, spath);

    int wl_fd = wl_display_get_fd(g_dpy);
    uint64_t last_rescan = now_ms();

    while (!g_stop) {
        while (wl_display_prepare_read(g_dpy) != 0) {
            if (wl_display_dispatch_pending(g_dpy) < 0) goto out;
        }
        wl_display_flush(g_dpy);

        struct pollfd pfds[2 + MAX_EVDEVS + MAX_CLIENTS];
        int nfds = 0;
        int idx_wl = nfds; pfds[nfds++] = (struct pollfd){ .fd = wl_fd, .events = POLLIN };
        int idx_ls = nfds; pfds[nfds++] = (struct pollfd){ .fd = g_listen_fd, .events = POLLIN };
        int idx_ev = nfds;
        int poll_ndevs = g_ndevs;
        for (int i = 0; i < poll_ndevs; i++)
            pfds[nfds++] = (struct pollfd){ .fd = g_devs[i].fd, .events = POLLIN };
        int idx_cl = nfds;
        int poll_nclients = g_nclients;
        for (int i = 0; i < poll_nclients; i++)
            pfds[nfds++] = (struct pollfd){ .fd = g_clients[i], .events = POLLIN };

        int timeout_ms = g_active ? 16 : 250;
        int r = poll(pfds, (nfds_t)nfds, timeout_ms);
        if (r < 0) {
            wl_display_cancel_read(g_dpy);
            if (errno == EINTR) continue;
            break;
        }

        if (pfds[idx_wl].revents & (POLLERR | POLLHUP)) {
            wl_display_cancel_read(g_dpy);
            break;
        }
        if (pfds[idx_wl].revents & POLLIN) {
            if (wl_display_read_events(g_dpy) < 0) break;
            if (wl_display_dispatch_pending(g_dpy) < 0) break;
        } else {
            wl_display_cancel_read(g_dpy);
        }

        /* Process existing clients BEFORE accepting new ones so pfds[idx_cl + i] is always valid! */
        for (int i = 0; i < poll_nclients; i++) {
            short re = pfds[idx_cl + i].revents;
            int cfd = pfds[idx_cl + i].fd;
            bool drop = false;
            if (re & POLLIN) {
                char cbuf[256];
                ssize_t n = read(cfd, cbuf, sizeof(cbuf) - 1);
                if (n <= 0) {
                    drop = true;
                } else {
                    cbuf[n] = 0;
                    char *saveptr = NULL;
                    for (char *tok = strtok_r(cbuf, "\r\n", &saveptr); tok; tok = strtok_r(NULL, "\r\n", &saveptr)) {
                        handle_client_cmd(cfd, tok);
                    }
                }
            }
            if (drop || (re & (POLLERR | POLLHUP))) {
                for (int j = 0; j < g_nclients; j++) {
                    if (g_clients[j] == cfd) {
                        close(g_clients[j]);
                        g_clients[j] = g_clients[--g_nclients];
                        break;
                    }
                }
            }
        }

        if (pfds[idx_ls].revents & POLLIN) {
            int cfd = accept4(g_listen_fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
            if (cfd >= 0) {
                if (g_nclients < MAX_CLIENTS) {
                    g_clients[g_nclients++] = cfd;
                } else {
                    close(cfd);
                }
            }
        }

        bool need_rescan = false;
        for (int i = 0; i < poll_ndevs; i++) {
            short re = pfds[idx_ev + i].revents;
            if (re & POLLIN) {
                process_evdev(&g_devs[i]);
            }
            if (re & (POLLERR | POLLHUP)) {
                need_rescan = true;
            }
        }

        tick_sticks_and_repeat();

        uint64_t now = now_ms();
        if (need_rescan || (g_ndevs == 0 && now - last_rescan > 3000)) {
            scan_evdevs();
            last_rescan = now;
        }
    }
out:

    if (g_active) set_deck_active(false);
    for (int i = 0; i < g_ndevs; i++) if (g_devs[i].fd >= 0) close(g_devs[i].fd);
    for (int i = 0; i < g_nclients; i++) close(g_clients[i]);
    if (g_listen_fd >= 0) close(g_listen_fd);
    unlink(spath);
    if (g_vkbd) zwp_virtual_keyboard_v1_destroy(g_vkbd);
    if (g_vptr) zwlr_virtual_pointer_v1_destroy(g_vptr);
    if (g_dpy) wl_display_disconnect(g_dpy);
    return 0;
}
