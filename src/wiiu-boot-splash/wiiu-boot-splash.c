/*
 * wiiu-boot-splash: Seamless dual-head DRM/KMS Omarchy boot splash for Wii U
 *
 * Triggered the millisecond radeon KMS registers /dev/dri/card0:
 *   - Creates independent XRGB8888 (little-endian) dumb FBs for HDMI-A-1 (1280x720)
 *     and LVDS-1 (854x480) so neither TV nor GamePad is cropped.
 *   - Paints the theme-matched splash background and 5-band shaded 81x19 Omarchy
 *     wordmark at the exact pixel coordinates of fw.img and startup-cover.qml.
 *   - Drops DRM master immediately so Hyprland acquires DRM seamlessly, and holds
 *     the FBs alive until Hyprland's IPC socket is up.
 */

#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <endian.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include "omarchy-logo.h"

#define COLORS_TOML_PATH "/home/omarchy/.local/state/omarchy/current/theme/colors.toml"
#define MAX_HEADS 4

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig) {
    (void)sig;
    g_stop = 1;
}

static int parse_hex_color(const char *s, uint32_t *out) {
    while (*s && (*s == ' ' || *s == '\t' || *s == '"' || *s == '\'' || *s == '#')) s++;
    unsigned int v = 0;
    for (int i = 0; i < 6; i++) {
        char c = s[i];
        unsigned int d;
        if (c >= '0' && c <= '9') d = (unsigned int)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (unsigned int)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (unsigned int)(c - 'A' + 10);
        else return 0;
        v = (v << 4) | d;
    }
    *out = v;
    return 1;
}

static void load_theme_splash_colors(uint32_t *bg_rgb, uint32_t *accent_rgb) {
    *bg_rgb = 0x1A1B26u;
    *accent_rgb = 0xA8CD76u;

    FILE *f = fopen(COLORS_TOML_PATH, "r");
    if (!f) return;

    uint32_t bg = 0, sbg = 0, acc = 0, sacc = 0;
    int has_bg = 0, has_sbg = 0, has_acc = 0, has_sacc = 0;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = line;
        while (*k && isspace((unsigned char)*k)) k++;
        char *kend = eq - 1;
        while (kend > k && isspace((unsigned char)*kend)) *kend-- = '\0';
        uint32_t c = 0;
        if (!parse_hex_color(eq + 1, &c)) continue;
        if (strcmp(k, "splash_background") == 0) { sbg = c; has_sbg = 1; }
        else if (strcmp(k, "background") == 0)   { bg = c;  has_bg = 1; }
        else if (strcmp(k, "splash_accent") == 0){ sacc = c; has_sacc = 1; }
        else if (strcmp(k, "accent") == 0)       { acc = c; has_acc = 1; }
    }
    fclose(f);

    if (has_sbg) *bg_rgb = sbg;
    else if (has_bg) *bg_rgb = bg;

    if (has_sacc) *accent_rgb = sacc;
    else if (has_acc) *accent_rgb = acc;
}

static double clamp01(double v) {
    return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v);
}

static double hue2rgb(double p, double q, double t) {
    if (t < 0.0) t += 1.0;
    if (t > 1.0) t -= 1.0;
    if (t < 1.0 / 6.0) return p + (q - p) * 6.0 * t;
    if (t < 0.5) return q;
    if (t < 2.0 / 3.0) return p + (q - p) * (2.0 / 3.0 - t) * 6.0;
    return p;
}

static uint32_t hsl_to_rgb24(double h, double s, double l) {
    double r, g, b;
    if (s <= 0.0) {
        r = g = b = l;
    } else {
        double q = l < 0.5 ? l * (1.0 + s) : l + s - l * s;
        double p = 2.0 * l - q;
        r = hue2rgb(p, q, h + 1.0 / 3.0);
        g = hue2rgb(p, q, h);
        b = hue2rgb(p, q, h - 1.0 / 3.0);
    }
    unsigned int ri = (unsigned int)(clamp01(r) * 255.0 + 0.5);
    unsigned int gi = (unsigned int)(clamp01(g) * 255.0 + 0.5);
    unsigned int bi = (unsigned int)(clamp01(b) * 255.0 + 0.5);
    return (ri << 16) | (gi << 8) | bi;
}

static void compute_5bands(uint32_t accent_rgb, uint32_t row_rgb[OMARCHY_LOGO_H]) {
    double r = ((accent_rgb >> 16) & 0xFF) / 255.0;
    double g = ((accent_rgb >> 8) & 0xFF) / 255.0;
    double b = (accent_rgb & 0xFF) / 255.0;
    double mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
    double mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    double h = 0.0, s = 0.0, l = (mx + mn) * 0.5;
    if (mx != mn) {
        double d = mx - mn;
        s = l > 0.5 ? d / (2.0 - mx - mn) : d / (mx + mn);
        if (mx == r) h = (g - b) / d + (g < b ? 6.0 : 0.0);
        else if (mx == g) h = (b - r) / d + 2.0;
        else h = (r - g) / d + 4.0;
        h /= 6.0;
    }
    double mid = l < 0.45 ? 0.45 : (l > 0.72 ? 0.72 : l);
    double l0 = mid + (1.0 - mid) * 0.62; if (l0 > 0.92) l0 = 0.92;
    double l1 = mid + (1.0 - mid) * 0.30; if (l1 > 0.84) l1 = 0.84;
    double l2 = mid;
    double l3 = mid * 0.66; if (l3 < 0.28) l3 = 0.28;
    double l4 = mid * 0.38; if (l4 < 0.18) l4 = 0.18;

    uint32_t b0 = hsl_to_rgb24(h, s,        l0);
    uint32_t b1 = hsl_to_rgb24(h, s,        l1);
    uint32_t b2 = hsl_to_rgb24(h, s,        l2);
    uint32_t b3 = hsl_to_rgb24(h, s * 0.65, l3);
    uint32_t b4 = hsl_to_rgb24(h, s * 0.50, l4);

    for (int i = 0; i < 5; i++)  row_rgb[i] = b0;
    for (int i = 5; i < 7; i++)  row_rgb[i] = b1;
    for (int i = 7; i < 11; i++) row_rgb[i] = b2;
    for (int i = 11; i < 14; i++) row_rgb[i] = b3;
    for (int i = 14; i < 19; i++) row_rgb[i] = b4;
}

/* DRM_FORMAT_XRGB8888 is always little-endian [B, G, R, 0xFF] in memory,
 * even on big-endian PowerPC (Latte RV710 scanout). */
static inline uint32_t drm_xrgb8888(uint32_t rgb) {
    return htole32(0xFF000000u | (rgb & 0x00FFFFFFu));
}

typedef struct {
    uint32_t fb_id;
    uint32_t handle;
    uint32_t crtc_id;
    uint32_t size;
    void *map;
} splash_head_t;

static bool hyprland_running(void) {
    DIR *d = opendir("/run/user/1000/hypr");
    if (!d) return false;
    struct dirent *de;
    bool found = false;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.') continue;
        char p[320];
        snprintf(p, sizeof(p), "/run/user/1000/hypr/%s/.socket.sock", de->d_name);
        struct stat st;
        if (stat(p, &st) == 0) {
            found = true;
            break;
        }
    }
    closedir(d);
    return found;
}

static uint32_t pick_crtc(int fd, drmModeRes *res, drmModeConnector *conn,
                          uint32_t *used_crtcs, int n_used) {
    /* Prefer already-attached CRTC if unused */
    if (conn->encoder_id) {
        drmModeEncoder *enc = drmModeGetEncoder(fd, conn->encoder_id);
        if (enc) {
            uint32_t cid = enc->crtc_id;
            drmModeFreeEncoder(enc);
            if (cid) {
                bool busy = false;
                for (int i = 0; i < n_used; i++)
                    if (used_crtcs[i] == cid) busy = true;
                if (!busy) return cid;
            }
        }
    }
    for (int e = 0; e < conn->count_encoders; e++) {
        drmModeEncoder *enc = drmModeGetEncoder(fd, conn->encoders[e]);
        if (!enc) continue;
        uint32_t mask = enc->possible_crtcs;
        drmModeFreeEncoder(enc);
        for (int c = 0; c < res->count_crtcs; c++) {
            if (!(mask & (1u << c))) continue;
            uint32_t cid = res->crtcs[c];
            bool busy = false;
            for (int i = 0; i < n_used; i++)
                if (used_crtcs[i] == cid) busy = true;
            if (!busy) return cid;
        }
    }
    return 0;
}

static bool create_and_show_head(int fd, uint32_t conn_id, uint32_t crtc_id,
                                 drmModeModeInfo *mode,
                                 uint32_t bg_rgb, const uint32_t row_rgb[OMARCHY_LOGO_H],
                                 splash_head_t *out) {
    struct drm_mode_create_dumb creq;
    memset(&creq, 0, sizeof(creq));
    creq.width = mode->hdisplay;
    creq.height = mode->vdisplay;
    creq.bpp = 32;
    if (drmIoctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &creq) < 0)
        return false;

    uint32_t fb_id = 0;
    if (drmModeAddFB(fd, creq.width, creq.height, 24, 32, creq.pitch, creq.handle, &fb_id) != 0) {
        struct drm_mode_destroy_dumb dreq = { .handle = creq.handle };
        drmIoctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dreq);
        return false;
    }

    struct drm_mode_map_dumb mreq;
    memset(&mreq, 0, sizeof(mreq));
    mreq.handle = creq.handle;
    if (drmIoctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &mreq) < 0) {
        drmModeRmFB(fd, fb_id);
        struct drm_mode_destroy_dumb dreq = { .handle = creq.handle };
        drmIoctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dreq);
        return false;
    }

    uint32_t *fb = mmap(NULL, creq.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, mreq.offset);
    if (fb == MAP_FAILED) {
        drmModeRmFB(fd, fb_id);
        struct drm_mode_destroy_dumb dreq = { .handle = creq.handle };
        drmIoctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dreq);
        return false;
    }

    size_t w = creq.width;
    size_t h = creq.height;
    size_t stride_px = creq.pitch / 4;
    uint32_t bg_px = drm_xrgb8888(bg_rgb);
    for (size_t y = 0; y < h; y++) {
        uint32_t *line = fb + y * stride_px;
        for (size_t x = 0; x < w; x++)
            line[x] = bg_px;
    }

    /* Exact startup-cover.qml geometry:
     *   1280x720 -> 810x190 centered at (235, 265)
     *    854x480 -> 774x182 centered at ( 40, 149) */
    int lw = (int)w - 80;
    if (lw > 810) lw = 810;
    if (lw < 81)  lw = 81;
    int lh = (lw * OMARCHY_LOGO_H + OMARCHY_LOGO_W / 2) / OMARCHY_LOGO_W;
    int ox = ((int)w - lw) / 2;
    int oy = ((int)h - lh) / 2;

    for (int dy = 0; dy < lh; dy++) {
        int row = (dy * OMARCHY_LOGO_H) / lh;
        uint32_t px = drm_xrgb8888(row_rgb[row]);
        uint32_t *dst = fb + (size_t)(oy + dy) * stride_px + ox;
        for (int dx = 0; dx < lw; dx++) {
            int col = (dx * OMARCHY_LOGO_W) / lw;
            if (omarchy_logo_bits[row][col >> 3] & (1u << (col & 7)))
                dst[dx] = px;
        }
    }

    if (drmModeSetCrtc(fd, crtc_id, fb_id, 0, 0, &conn_id, 1, mode) != 0) {
        munmap(fb, creq.size);
        drmModeRmFB(fd, fb_id);
        struct drm_mode_destroy_dumb dreq = { .handle = creq.handle };
        drmIoctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dreq);
        return false;
    }

    out->fb_id = fb_id;
    out->handle = creq.handle;
    out->crtc_id = crtc_id;
    out->size = (uint32_t)creq.size;
    out->map = fb;
    return true;
}

int main(void) {
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);

    /* Never steal DRM if Hyprland is already running */
    if (hyprland_running())
        return 0;

    int fd = -1;
    for (int i = 0; i < 30 && fd < 0; i++) {
        fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
        if (fd < 0) usleep(100000);
    }
    if (fd < 0) return 0;

    if (drmSetMaster(fd) != 0) {
        close(fd);
        return 0;
    }

    drmModeRes *res = drmModeGetResources(fd);
    if (!res) {
        drmDropMaster(fd);
        close(fd);
        return 0;
    }

    uint32_t bg_rgb = 0, accent_rgb = 0;
    load_theme_splash_colors(&bg_rgb, &accent_rgb);
    uint32_t row_rgb[OMARCHY_LOGO_H];
    compute_5bands(accent_rgb, row_rgb);

    splash_head_t heads[MAX_HEADS];
    uint32_t used_crtcs[MAX_HEADS];
    int n_heads = 0;

    for (int i = 0; i < res->count_connectors && n_heads < MAX_HEADS; i++) {
        drmModeConnector *conn = drmModeGetConnector(fd, res->connectors[i]);
        if (!conn) continue;
        if (conn->connection == DRM_MODE_CONNECTED && conn->count_modes > 0) {
            drmModeModeInfo *chosen = &conn->modes[0];
            for (int m = 0; m < conn->count_modes; m++) {
                if (conn->modes[m].type & DRM_MODE_TYPE_PREFERRED) {
                    chosen = &conn->modes[m];
                    break;
                }
            }
            uint32_t crtc_id = pick_crtc(fd, res, conn, used_crtcs, n_heads);
            if (crtc_id && create_and_show_head(fd, conn->connector_id, crtc_id,
                                                chosen, bg_rgb, row_rgb, &heads[n_heads])) {
                used_crtcs[n_heads] = crtc_id;
                n_heads++;
            }
        }
        drmModeFreeConnector(conn);
    }

    drmModeFreeResources(res);

    /* Release DRM master immediately so Hyprland can take over scanout without EBUSY.
     * Keep our FD open so the kernel retains our dumb FBs on screen until Hyprland
     * takes over both CRTCs and startup-cover.qml renders on top. */
    drmDropMaster(fd);

    if (n_heads > 0) {
        for (int ticks = 0; ticks < 250 && !g_stop; ticks++) {
            if (hyprland_running()) {
                /* Give Hyprland + startup-cover.qml 2s to flip both CRTCs */
                usleep(2000000);
                break;
            }
            usleep(100000);
        }
    }

    for (int i = 0; i < n_heads; i++) {
        munmap(heads[i].map, heads[i].size);
        drmModeRmFB(fd, heads[i].fb_id);
        struct drm_mode_destroy_dumb dreq = { .handle = heads[i].handle };
        drmIoctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dreq);
    }
    close(fd);
    return 0;
}
