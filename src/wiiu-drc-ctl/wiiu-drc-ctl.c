/*
 * wiiu-drc-ctl: Bare-metal Wii U GamePad (DRH/DRC) USB CDC & Display controller
 *
 * Talks directly to the internal Nintendo DRH USB device (057e:0341) on
 * Interface 7 (EP 0x0c Bulk OUT / EP 0x8b Bulk IN) using the CCR CDC protocol,
 * reads live battery telemetry from /sys/class/power_supply/wiiu-drc-0-battery,
 * and controls GamePad video output (LVDS-1 854x480 via Hyprland or LCD mode).
 */

#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/usbdevice_fs.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define DRH_VID         "057e"
#define DRH_PID         "0341"
#define DRH_CDC_IF      7
#define DRH_EP_OUT      0x0c
#define DRH_EP_IN       0x8b

#define DEST_DRH        1
#define DEST_DRC0       2
#define DEST_DRC1       3

#define SVC_CFG         1
#define SVC_SYS         2
#define SVC_NET         3
#define SVC_DEV         4
#define SVC_LCD         5

#define LCD_MODE_STANDBY 0x00
#define LCD_MODE_OFF     0x01
#define LCD_MODE_ON      0xff

#define DRH_STATE_CAFE   0xff

#define LOCK_PATH       "/tmp/wiiu-drc-ctl.lock"
#define PAIR_STATE_PATH "/tmp/wiiu-drc-pair.state"
#define WAKE_PID_PATH   "/tmp/wiiu-drc-wake.pid"

#define BAT_SYSFS_DIR   "/sys/class/power_supply/wiiu-drc-0-battery"
#define BAT_HOLD_SECS   10
#define BAT_STALE_SECS  180

static uint16_t g_seq = 1;

static int find_drh_usb_path(char *out, size_t outsz) {
    DIR *dir = opendir("/sys/bus/usb/devices");
    if (!dir) return -1;
    struct dirent *de;
    while ((de = readdir(dir)) != NULL) {
        if (de->d_name[0] == '.') continue;
        char p[512], vid[32] = {0}, pid[32] = {0};
        FILE *f;

        snprintf(p, sizeof(p), "/sys/bus/usb/devices/%s/idVendor", de->d_name);
        f = fopen(p, "r");
        if (!f) continue;
        if (!fgets(vid, sizeof(vid), f)) { fclose(f); continue; }
        fclose(f);
        vid[strcspn(vid, "\r\n")] = 0;
        if (strcasecmp(vid, DRH_VID) != 0) continue;

        snprintf(p, sizeof(p), "/sys/bus/usb/devices/%s/idProduct", de->d_name);
        f = fopen(p, "r");
        if (!f) continue;
        if (!fgets(pid, sizeof(pid), f)) { fclose(f); continue; }
        fclose(f);
        pid[strcspn(pid, "\r\n")] = 0;
        if (strcasecmp(pid, DRH_PID) != 0) continue;

        int bus = -1, dev = -1;
        snprintf(p, sizeof(p), "/sys/bus/usb/devices/%s/busnum", de->d_name);
        f = fopen(p, "r");
        if (f) { fscanf(f, "%d", &bus); fclose(f); }
        snprintf(p, sizeof(p), "/sys/bus/usb/devices/%s/devnum", de->d_name);
        f = fopen(p, "r");
        if (f) { fscanf(f, "%d", &dev); fclose(f); }

        if (bus > 0 && dev > 0) {
            snprintf(out, outsz, "/dev/bus/usb/%03d/%03d", bus, dev);
            closedir(dir);
            return 0;
        }
    }
    closedir(dir);
    return -1;
}

static int drh_open(void) {
    char path[128];
    if (find_drh_usb_path(path, sizeof(path)) < 0)
        return -ENOENT;

    int fd = open(path, O_RDWR);
    if (fd < 0)
        return -errno;

    /* Detach any accidental kernel driver (e.g. snd-usb-audio) on IF 7 */
    struct usbdevfs_ioctl ui;
    memset(&ui, 0, sizeof(ui));
    ui.ifno = DRH_CDC_IF;
    ui.ioctl_code = USBDEVFS_DISCONNECT;
    ui.data = NULL;
    ioctl(fd, USBDEVFS_IOCTL, &ui);

    int iface = DRH_CDC_IF;
    if (ioctl(fd, USBDEVFS_CLAIMINTERFACE, &iface) < 0) {
        int e = errno;
        close(fd);
        return -e;
    }

    /* Seed sequence number from clock to avoid stale seq collisions */
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    g_seq = (uint16_t)(((ts.tv_nsec >> 10) ^ ts.tv_sec) & 0x0fff);
    if (g_seq == 0) g_seq = 1;
    return fd;
}

static void drh_close(int fd) {
    if (fd >= 0) {
        int iface = DRH_CDC_IF;
        ioctl(fd, USBDEVFS_RELEASEINTERFACE, &iface);
        close(fd);
    }
}

static int drh_cdc_xfer(int fd, uint8_t dest, uint8_t svc, uint8_t method,
                        const uint8_t *tx_pay, uint16_t tx_len,
                        uint8_t *rx_pay, size_t rx_cap, int timeout_ms) {
    uint8_t tx[512];
    if (12 + tx_len > sizeof(tx)) return -EINVAL;

    uint16_t seq = (g_seq++ & 0x0fff);
    uint16_t sf = (uint16_t)((seq << 4) | 0x08);
    tx[0]  = 0x7e;
    tx[1]  = 0x01;
    tx[2]  = (uint8_t)(sf >> 8);
    tx[3]  = (uint8_t)(sf & 0xff);
    tx[4]  = 0x00;
    tx[5]  = (uint8_t)(dest << 5);
    tx[6]  = svc;
    tx[7]  = method;
    tx[8]  = 0x00;
    tx[9]  = 0x00;
    tx[10] = (uint8_t)(tx_len >> 8);
    tx[11] = (uint8_t)(tx_len & 0xff);
    if (tx_len > 0 && tx_pay)
        memcpy(tx + 12, tx_pay, tx_len);

    struct usbdevfs_bulktransfer bt;
    memset(&bt, 0, sizeof(bt));
    bt.ep = DRH_EP_OUT;
    bt.len = 12 + tx_len;
    bt.timeout = (unsigned int)timeout_ms;
    bt.data = tx;
    if (ioctl(fd, USBDEVFS_BULK, &bt) < 0) {
        if (errno == EPIPE) {
            unsigned int ep = DRH_EP_OUT;
            ioctl(fd, USBDEVFS_CLEAR_HALT, &ep);
        }
        return -errno;
    }

    /* Read up to 16 replies to skip queued async DRH/WPS event packets */
    for (int tries = 0; tries < 16; tries++) {
        uint8_t rx[512];
        memset(&bt, 0, sizeof(bt));
        bt.ep = DRH_EP_IN;
        bt.len = sizeof(rx);
        bt.timeout = (unsigned int)timeout_ms;
        bt.data = rx;
        int n = ioctl(fd, USBDEVFS_BULK, &bt);
        if (n < 0) {
            if (errno == EPIPE) {
                unsigned int ep = DRH_EP_IN;
                ioctl(fd, USBDEVFS_CLEAR_HALT, &ep);
            }
            return -errno;
        }
        if (n < 12 || rx[0] != 0x7e)
            continue;
        uint16_t rseq = (uint16_t)(((rx[2] << 8) | rx[3]) >> 4);
        if (rseq != seq)
            continue;
        uint16_t plen = (uint16_t)((rx[10] << 8) | rx[11]);
        if (12 + plen > n)
            plen = (uint16_t)(n - 12);
        if (rx_pay && rx_cap > 0) {
            size_t cpy = plen < rx_cap ? plen : rx_cap;
            memcpy(rx_pay, rx + 12, cpy);
        }
        return (int)plen;
    }
    return -ETIMEDOUT;
}

static bool read_sysfs_str(const char *path, char *buf, size_t bufsz) {
    FILE *f = fopen(path, "r");
    if (!f) return false;
    if (!fgets(buf, (int)bufsz, f)) { fclose(f); return false; }
    fclose(f);
    buf[strcspn(buf, "\r\n")] = 0;
    return true;
}

static int read_sysfs_int(const char *path, int defval) {
    char buf[64];
    if (!read_sysfs_str(path, buf, sizeof(buf))) return defval;
    return atoi(buf);
}

/*
 * GamePad battery compensation & smoothing
 *
 * hid-wiiu-drc exposes the raw 8-bit Li-Ion cell voltage ADC (energy_now in
 * [142..178], ~2.78% per ADC count). Turning up LCD brightness or toggling
 * Power-Saving Mode (CABC) changes backlight current draw and causes immediate
 * IR voltage sag (up to -3 ADC counts = -9% at brightness 5).
 *
 * Match real Wii U CafeOS behavior with:
 *   1. Empirical backlight IR sag compensation keyed by (brightness, CABC, LCD).
 *   2. Transition settling hold (10s) across brightness/CABC/LCD/charger changes.
 *   3. Monotonic, rate-limited EMA smoothing persisted per-UID across polls.
 */
typedef struct {
    int valid;
    int64_t ts;
    int64_t hold_until;
    double filtered_pct;
    int last_charging;
    int last_brightness;
    int last_power_save;
    int last_lcd_on;
} bat_state_t;

static int64_t now_mono_sec(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0)
        return (int64_t)ts.tv_sec;
    return (int64_t)time(NULL);
}

static void bat_state_path(char *out, size_t outsz) {
    snprintf(out, outsz, "/tmp/wiiu-drc-bat-%u.state", (unsigned)geteuid());
}

static void bat_state_load(bat_state_t *st) {
    memset(st, 0, sizeof(*st));
    char path[128];
    bat_state_path(path, sizeof(path));
    FILE *f = fopen(path, "r");
    if (!f) return;
    long long ts = 0, hold = 0;
    double pct = 0.0;
    int chg = 0, br = 0, ps = 0, lcd = 0;
    if (fscanf(f, "v1 %lld %lld %lf %d %d %d %d",
               &ts, &hold, &pct, &chg, &br, &ps, &lcd) == 7) {
        st->valid = 1;
        st->ts = (int64_t)ts;
        st->hold_until = (int64_t)hold;
        st->filtered_pct = pct;
        st->last_charging = chg;
        st->last_brightness = br;
        st->last_power_save = ps;
        st->last_lcd_on = lcd;
    }
    fclose(f);
}

static void bat_state_save(const bat_state_t *st) {
    char path[128], tmp[160];
    bat_state_path(path, sizeof(path));
    snprintf(tmp, sizeof(tmp), "%s.tmp.%d", path, (int)getpid());
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "v1 %lld %lld %.3f %d %d %d %d\n",
            (long long)st->ts,
            (long long)st->hold_until,
            st->filtered_pct,
            st->last_charging,
            st->last_brightness,
            st->last_power_save,
            st->last_lcd_on);
    fclose(f);
    rename(tmp, path);
}

static void bat_mark_load_transition(int new_br, int new_ps, int new_lcd_on) {
    bat_state_t st;
    bat_state_load(&st);
    if (!st.valid) return;
    int64_t now = now_mono_sec();
    if (now < st.ts || (now - st.ts) > BAT_STALE_SECS) return;
    if (st.hold_until < now + BAT_HOLD_SECS)
        st.hold_until = now + BAT_HOLD_SECS;
    if (new_br >= 1 && new_br <= 5) st.last_brightness = new_br;
    if (new_ps >= 0) st.last_power_save = new_ps ? 1 : 0;
    if (new_lcd_on >= 0) st.last_lcd_on = new_lcd_on ? 1 : 0;
    bat_state_save(&st);
}

static double bat_backlight_sag_counts(int brightness, bool power_save,
                                       bool lcd_on, bool is_charging) {
    if (!lcd_on || brightness < 1 || brightness > 5)
        return 0.0;
    /* Empirically measured on real Wii U GamePad hardware (ADC counts):
     *   powerSave=off: br 1..5 -> 0.0, 0.5, 1.0, 2.0, 3.0
     *   powerSave=on:  br 1..5 -> 0.0, 0.0, 0.5, 1.0, 2.0
     * On pure battery (discharging), cell IR sag is ~15% higher without
     * the AC adapter rail stiffening the pack voltage. */
    static const double sag_normal[6]    = { 0.0, 0.0, 0.5, 1.0, 2.0, 3.0 };
    static const double sag_powersave[6] = { 0.0, 0.0, 0.0, 0.5, 1.0, 2.0 };
    double base = power_save ? sag_powersave[brightness] : sag_normal[brightness];
    return is_charging ? base : (base * 1.15);
}

static int compute_battery_level(int bat_present, int raw_cap,
                                 int energy_now, int energy_empty, int energy_full,
                                 char *bat_status, size_t bat_status_sz,
                                 int brightness, bool power_save, bool lcd_on) {
    char path[128];
    bat_state_path(path, sizeof(path));

    if (!bat_present) {
        unlink(path);
        return 0;
    }

    bool is_charging = (strcmp(bat_status, "Charging") == 0 ||
                        strcmp(bat_status, "Full") == 0);

    double comp_energy = -1.0;
    double raw_pct = (double)raw_cap;
    if (energy_now >= 0 && energy_full > energy_empty) {
        double sag = bat_backlight_sag_counts(brightness, power_save, lcd_on, is_charging);
        /* Near empty cutoff (within 6 ADC counts of energy_empty), taper
         * compensation down so we never mask a genuine low-battery shutdown. */
        double headroom = (double)(energy_now - energy_empty);
        if (headroom <= 0.0)
            sag = 0.0;
        else if (headroom < 6.0)
            sag *= (headroom / 6.0);

        comp_energy = (double)energy_now + sag;
        if (comp_energy < (double)energy_empty) comp_energy = (double)energy_empty;
        if (comp_energy > (double)energy_full)  comp_energy = (double)energy_full;
        raw_pct = (comp_energy - (double)energy_empty) * 100.0 /
                  (double)(energy_full - energy_empty);
    }
    if (raw_pct < 0.0)   raw_pct = 0.0;
    if (raw_pct > 100.0) raw_pct = 100.0;

    int64_t now = now_mono_sec();
    bat_state_t st;
    bat_state_load(&st);

    if (!st.valid || now < st.ts || (now - st.ts) > BAT_STALE_SECS) {
        st.valid = 1;
        st.ts = now;
        st.hold_until = 0;
        st.filtered_pct = raw_pct;
        st.last_charging = is_charging ? 1 : 0;
        st.last_brightness = brightness;
        st.last_power_save = power_save ? 1 : 0;
        st.last_lcd_on = lcd_on ? 1 : 0;
    } else {
        int64_t dt = now - st.ts;
        bool load_changed =
            (brightness > 0 && st.last_brightness > 0 && brightness != st.last_brightness) ||
            ((power_save ? 1 : 0) != st.last_power_save) ||
            ((lcd_on ? 1 : 0) != st.last_lcd_on);
        bool charge_changed = ((is_charging ? 1 : 0) != st.last_charging);

        if (load_changed || charge_changed) {
            if (st.hold_until < now + BAT_HOLD_SECS)
                st.hold_until = now + BAT_HOLD_SECS;
        }

        if (now >= st.hold_until && dt > 0) {
            double diff = raw_pct - st.filtered_pct;
            if (is_charging) {
                /* Monotonic while plugged in: never drop due to load changes */
                if (diff > 0.0) {
                    bool at_full = (strcmp(bat_status, "Full") == 0) ||
                                   (comp_energy >= 0.0 && comp_energy >= (double)energy_full - 0.1);
                    double max_step = (double)dt / (at_full ? 5.0 : 15.0);
                    double step = diff * 0.25;
                    if (step > max_step) step = max_step;
                    if (step > diff) step = diff;
                    st.filtered_pct += step;
                }
            } else {
                /* Monotonic while discharging: never jump upward on dim/CABC */
                if (diff < 0.0) {
                    double drop = -diff;
                    double max_step = (double)dt / (raw_pct <= 10.0 ? 5.0 : 25.0);
                    double step = drop * 0.25;
                    if (step > max_step) step = max_step;
                    if (step > drop) step = drop;
                    st.filtered_pct -= step;
                }
            }
        }

        if (st.filtered_pct < 0.0)   st.filtered_pct = 0.0;
        if (st.filtered_pct > 100.0) st.filtered_pct = 100.0;
        st.ts = now;
        st.last_charging = is_charging ? 1 : 0;
        if (brightness > 0) st.last_brightness = brightness;
        st.last_power_save = power_save ? 1 : 0;
        st.last_lcd_on = lcd_on ? 1 : 0;
    }

    bat_state_save(&st);

    int pct = (int)(st.filtered_pct + 0.5);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;

    /* Reconcile Full vs Charging so brightness 5 at 100% stays "Full" */
    if (is_charging) {
        bool comp_full = (comp_energy >= 0.0 && comp_energy >= (double)energy_full - 0.1) ||
                         (strcmp(bat_status, "Full") == 0);
        if (comp_full && pct >= 100)
            snprintf(bat_status, bat_status_sz, "Full");
        else
            snprintf(bat_status, bat_status_sz, "Charging");
    }

    return pct;
}

static bool has_lvds_connector(void) {
    struct stat st;
    return stat("/sys/class/drm/card0-LVDS-1", &st) == 0;
}

static void ensure_hypr_env(void) {
    const char *xdg = getenv("XDG_RUNTIME_DIR");
    char hdir[256];
    if (!xdg || !xdg[0]) {
        xdg = "/run/user/1000";
        setenv("XDG_RUNTIME_DIR", xdg, 1);
    } else {
        struct stat st;
        snprintf(hdir, sizeof(hdir), "%s/hypr", xdg);
        if (stat(hdir, &st) != 0 && stat("/run/user/1000/hypr", &st) == 0) {
            xdg = "/run/user/1000";
            setenv("XDG_RUNTIME_DIR", xdg, 1);
        }
    }
    const char *sig = getenv("HYPRLAND_INSTANCE_SIGNATURE");
    if (!sig || !sig[0]) {
        snprintf(hdir, sizeof(hdir), "%s/hypr", xdg);
        DIR *d = opendir(hdir);
        if (d) {
            struct dirent *de;
            while ((de = readdir(d)) != NULL) {
                if (de->d_name[0] == '.') continue;
                setenv("HYPRLAND_INSTANCE_SIGNATURE", de->d_name, 1);
                break;
            }
            closedir(d);
        }
    }
}

/* Direct Hyprland IPC over Unix socket (~0.3 ms, zero fork/exec overhead) */
static ssize_t hypr_ipc_query(const char *cmd, char *resp, size_t resp_cap) {
    ensure_hypr_env();
    const char *xdg = getenv("XDG_RUNTIME_DIR");
    const char *sig = getenv("HYPRLAND_INSTANCE_SIGNATURE");
    if (!xdg || !sig || !xdg[0] || !sig[0]) return -1;

    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    int n = snprintf(sa.sun_path, sizeof(sa.sun_path), "%s/hypr/%s/.socket.sock", xdg, sig);
    if (n <= 0 || (size_t)n >= sizeof(sa.sun_path)) return -1;

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;

    struct timeval tv = { .tv_sec = 0, .tv_usec = 500000 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        close(fd);
        return -1;
    }

    size_t len = strlen(cmd);
    if (write(fd, cmd, len) != (ssize_t)len) {
        close(fd);
        return -1;
    }

    size_t total = 0;
    while (total + 1 < resp_cap) {
        ssize_t r = read(fd, resp + total, resp_cap - 1 - total);
        if (r <= 0) break;
        total += (size_t)r;
    }
    resp[total] = '\0';
    close(fd);
    return (ssize_t)total;
}

static void detect_stream_mode(char *out, size_t outsz) {
    snprintf(out, outsz, "off");
    if (!has_lvds_connector()) {
        /* Fallback before LVDS-1 kernel reboot: check D2CRTC or default */
        snprintf(out, outsz, "legacy");
        return;
    }
    char resp[8192];
    ssize_t n = hypr_ipc_query("monitors all", resp, sizeof(resp));
    if (n <= 0) return;

    bool found_lvds = false;
    bool in_lvds = false;
    bool disabled = false;
    bool mirrored = false;
    char *saveptr = NULL;
    for (char *line = strtok_r(resp, "\n", &saveptr); line; line = strtok_r(NULL, "\n", &saveptr)) {
        if (strncmp(line, "Monitor ", 8) == 0) {
            in_lvds = (strstr(line, "LVDS-1") != NULL);
            if (in_lvds) found_lvds = true;
            continue;
        }
        if (!in_lvds) continue;
        if (strstr(line, "disabled: true")) disabled = true;
        const char *m = strstr(line, "mirrorOf:");
        if (m) {
            const char *v = m + 9;
            while (*v == ' ' || *v == '\t') v++;
            if (*v && *v != '\r' && *v != '\n' && strncmp(v, "none", 4) != 0)
                mirrored = true;
        }
    }
    if (!found_lvds || disabled) snprintf(out, outsz, "off");
    else if (mirrored) snprintf(out, outsz, "mirror");
    else snprintf(out, outsz, "extend");
}

static void json_escape_print(const char *s) {
    putchar('"');
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { putchar('\\'); putchar(c); }
        else if (c >= 0x20) putchar(c);
    }
    putchar('"');
}

static const char *wps_status_name(int s) {
    switch (s) {
        case 0: return "paired";
        case 1: return "searching";
        case 2: return "pairing";
        default: return "idle";
    }
}

static int cmd_status(void) {
    bool drh_present = false;
    bool connected = false;
    bool power_save = false;
    int brightness = 0;
    int lcd_mode = -1;
    int wps_state = -1;
    char mac[32] = "";
    char ip[32] = "";
    char ssid[64] = "";
    char pair_pin[16] = "";
    char pair_syms[32] = "";

    /* Read live HID battery telemetry */
    int bat_present = read_sysfs_int(BAT_SYSFS_DIR "/present", 0);
    int bat_cap = read_sysfs_int(BAT_SYSFS_DIR "/capacity", 0);
    int bat_energy_now = read_sysfs_int(BAT_SYSFS_DIR "/energy_now", -1);
    int bat_energy_empty = read_sysfs_int(BAT_SYSFS_DIR "/energy_empty", 142);
    int bat_energy_full = read_sysfs_int(BAT_SYSFS_DIR "/energy_full", 178);
    char bat_status[32] = "Unknown";
    read_sysfs_str(BAT_SYSFS_DIR "/status", bat_status, sizeof(bat_status));

    int fd = drh_open();
    if (fd >= 0) {
        drh_present = true;
        uint8_t buf[128];
        int n;

        /* Connected DRCs (dest=DRH, svc=2, method=2) */
        n = drh_cdc_xfer(fd, DEST_DRH, SVC_SYS, 2, NULL, 0, buf, sizeof(buf), 400);
        if (n >= 12 && buf[0] >= 1) {
            connected = true;
            snprintf(mac, sizeof(mac), "%02x:%02x:%02x:%02x:%02x:%02x",
                     buf[2], buf[3], buf[4], buf[5], buf[6], buf[7]);
            snprintf(ip, sizeof(ip), "%u.%u.%u.%u", buf[8], buf[9], buf[10], buf[11]);
        }

        /* Console SSID (dest=DRH, svc=3, method=1) -> 16-byte "WiiU<12-hex-mac>" */
        n = drh_cdc_xfer(fd, DEST_DRH, SVC_NET, 1, NULL, 0, buf, sizeof(buf), 400);
        if (n > 0) {
            int max_ssid = (n < 16) ? n : 16;
            int k = 0;
            for (int i = 0; i < max_ssid && buf[i]; i++) {
                if (isprint(buf[i])) ssid[k++] = (char)buf[i];
            }
            ssid[k] = 0;
        }

        /* WPS status (dest=DRH, svc=2, method=8) */
        n = drh_cdc_xfer(fd, DEST_DRH, SVC_SYS, 8, NULL, 0, buf, sizeof(buf), 400);
        if (n >= 4) {
            wps_state = (int)((buf[0] << 24) | (buf[1] << 16) | (buf[2] << 8) | buf[3]);
        }

        if (connected || bat_present) {
            /* After WPS pairing finishes (wps=0) or on reconnect, DRH can remain in
             * state 0x7F (paused video encoder); restore CAFE state (0xFF) so live
             * video streaming resumes automatically. */
            if (wps_state == 0) {
                n = drh_cdc_xfer(fd, DEST_DRH, SVC_DEV, 6, NULL, 0, buf, sizeof(buf), 400);
                if (n >= 1 && buf[0] != DRH_STATE_CAFE) {
                    uint8_t cafe = DRH_STATE_CAFE;
                    drh_cdc_xfer(fd, DEST_DRH, SVC_DEV, 0, &cafe, 1, NULL, 0, 800);
                    uint8_t lcd_on = LCD_MODE_ON;
                    drh_cdc_xfer(fd, DEST_DRC0, SVC_LCD, 8, &lcd_on, 1, NULL, 0, 800);
                    unlink(PAIR_STATE_PATH);
                }
            }

            /* LCD Brightness 1..5 (dest=DRC0, svc=5, method=21) */
            n = drh_cdc_xfer(fd, DEST_DRC0, SVC_LCD, 21, NULL, 0, buf, sizeof(buf), 400);
            if (n >= 1 && buf[0] >= 1 && buf[0] <= 5) {
                brightness = buf[0];
                connected = true;
            }
            /* LCD Mode (dest=DRC0, svc=5, method=11 -> 0xff=ON, 0x00=OFF/STANDBY) */
            n = drh_cdc_xfer(fd, DEST_DRC0, SVC_LCD, 11, NULL, 0, buf, sizeof(buf), 400);
            if (n >= 1) {
                lcd_mode = buf[0];
            }
            /* Power-Saving Mode (dest=DRC0, svc=5, method=15 -> 5 bytes, byte[0]=0|1) */
            n = drh_cdc_xfer(fd, DEST_DRC0, SVC_LCD, 15, NULL, 0, buf, sizeof(buf), 400);
            if (n >= 1) {
                power_save = (buf[0] != 0);
            }
        }
        drh_close(fd);
    }

    if (bat_present) connected = true;

    /* Load active pairing PIN if WPS is searching/pairing */
    if (wps_state == 1 || wps_state == 2) {
        FILE *pf = fopen(PAIR_STATE_PATH, "r");
        if (pf) {
            char line[64];
            if (fgets(line, sizeof(line), pf)) {
                line[strcspn(line, "\r\n")] = 0;
                char *sp = strchr(line, ' ');
                if (sp) {
                    *sp = 0;
                    snprintf(pair_pin, sizeof(pair_pin), "%s", line);
                    snprintf(pair_syms, sizeof(pair_syms), "%s", sp + 1);
                }
            }
            fclose(pf);
        }
    }

    char stream[32];
    detect_stream_mode(stream, sizeof(stream));

    const char *lcd_str = "unknown";
    if (lcd_mode == LCD_MODE_ON) lcd_str = "on";
    else if (lcd_mode == LCD_MODE_OFF || lcd_mode == LCD_MODE_STANDBY) lcd_str = "off";

    bool lcd_on = (lcd_mode == LCD_MODE_ON) || (lcd_mode < 0 && brightness > 0);
    int bat_pct = compute_battery_level(bat_present, bat_cap,
                                        bat_energy_now, bat_energy_empty, bat_energy_full,
                                        bat_status, sizeof(bat_status),
                                        brightness, power_save, lcd_on);

    printf("{\"drh\":%s,\"connected\":%s,\"battery\":%d,\"batteryStatus\":",
           drh_present ? "true" : "false",
           connected ? "true" : "false",
           bat_pct);
    json_escape_print(bat_status);
    printf(",\"brightness\":%d,\"powerSave\":%s,\"lcd\":",
           brightness, power_save ? "true" : "false");
    json_escape_print(lcd_str);
    printf(",\"stream\":");
    json_escape_print(stream);
    printf(",\"hasLvds\":%s,\"mac\":", has_lvds_connector() ? "true" : "false");
    json_escape_print(mac);
    printf(",\"ip\":");
    json_escape_print(ip);
    printf(",\"ssid\":");
    json_escape_print(ssid);
    printf(",\"wps\":");
    json_escape_print(wps_status_name(wps_state));
    printf(",\"pairPin\":");
    json_escape_print(pair_pin);
    printf(",\"pairSymbols\":");
    json_escape_print(pair_syms);
    printf("}\n");
    return 0;
}

static int cmd_brightness(const char *arg) {
    int level = atoi(arg);
    if (level < 1 || level > 5) {
        fprintf(stderr, "brightness must be 1..5\n");
        return 1;
    }
    int fd = drh_open();
    if (fd < 0) {
        fprintf(stderr, "drh_open failed: %s\n", strerror(-fd));
        return 1;
    }
    uint8_t val = (uint8_t)level;
    int r = drh_cdc_xfer(fd, DEST_DRC0, SVC_LCD, 20, &val, 1, NULL, 0, 800);
    drh_close(fd);
    if (r < 0) {
        fprintf(stderr, "set brightness failed: %s\n", strerror(-r));
        return 1;
    }
    bat_mark_load_transition(level, -1, 1);
    printf("{\"ok\":true,\"brightness\":%d}\n", level);
    return 0;
}

static int drh_set_lcd(uint8_t mode) {
    int fd = drh_open();
    if (fd < 0) return fd;
    if (mode == LCD_MODE_ON) {
        uint8_t cafe = DRH_STATE_CAFE;
        drh_cdc_xfer(fd, DEST_DRH, SVC_DEV, 0, &cafe, 1, NULL, 0, 800);
        uint8_t unmute = 0xff;
        drh_cdc_xfer(fd, DEST_DRC0, SVC_LCD, 10, &unmute, 1, NULL, 0, 800);
    }
    /* SetLcdMode is svc=5, method=8 (0x00=STANDBY wake-on-btn, 0x01=OFF, 0xff=ON) */
    int r = drh_cdc_xfer(fd, DEST_DRC0, SVC_LCD, 8, &mode, 1, NULL, 0, 800);
    drh_close(fd);
    return r;
}

static int cmd_powersave(const char *arg) {
    uint8_t enable;
    if (strcmp(arg, "on") == 0 || strcmp(arg, "1") == 0) enable = 1;
    else if (strcmp(arg, "off") == 0 || strcmp(arg, "0") == 0) enable = 0;
    else {
        fprintf(stderr, "powersave must be on|off\n");
        return 1;
    }
    int fd = drh_open();
    if (fd < 0) {
        fprintf(stderr, "drh_open failed: %s\n", strerror(-fd));
        return 1;
    }
    /* Power-Saving Mode (CABC reg 0xB8) is svc=5, method=14 (5-byte payload) */
    uint8_t pay[5] = { enable, 0, 0, 0, 0 };
    int r = drh_cdc_xfer(fd, DEST_DRC0, SVC_LCD, 14, pay, sizeof(pay), NULL, 0, 800);
    drh_close(fd);
    if (r < 0) {
        fprintf(stderr, "set powersave failed: %s\n", strerror(-r));
        return 1;
    }
    bat_mark_load_transition(-1, enable ? 1 : 0, -1);
    printf("{\"ok\":true,\"powerSave\":%s}\n", enable ? "true" : "false");
    return 0;
}

static void kill_wake_watcher(void) {
    FILE *f = fopen(WAKE_PID_PATH, "r");
    if (f) {
        pid_t pid = 0;
        if (fscanf(f, "%d", &pid) == 1 && pid > 1)
            kill(pid, SIGTERM);
        fclose(f);
        unlink(WAKE_PID_PATH);
    }
}

static void spawn_button_wake_watcher(void) {
    kill_wake_watcher();
    /* Double-fork so QProcess / Quickshell never waits on or kills the watcher */
    pid_t pid = fork();
    if (pid < 0) return;
    if (pid > 0) {
        int st = 0;
        waitpid(pid, &st, 0);
        return;
    }

    setsid();
    for (int fd = 3; fd < 64; fd++) close(fd);
    pid_t pid2 = fork();
    if (pid2 != 0) _exit(0);

    int devnull = open("/dev/null", O_RDWR);
    if (devnull >= 0) {
        dup2(devnull, 0);
        dup2(devnull, 1);
        dup2(devnull, 2);
        if (devnull > 2) close(devnull);
    }

    FILE *pf = fopen(WAKE_PID_PATH, "w");
    if (pf) {
        fprintf(pf, "%d\n", (int)getpid());
        fclose(pf);
    }

    /* Brief settle so any button held when triggering standby is not counted */
    usleep(150000);

    struct pollfd pfds[8];
    int nfds = 0;
    DIR *dir = opendir("/dev/input");
    if (dir) {
        struct dirent *de;
        while ((de = readdir(dir)) != NULL && nfds < 8) {
            if (strncmp(de->d_name, "event", 5) != 0) continue;
            char p[128];
            snprintf(p, sizeof(p), "/dev/input/%s", de->d_name);
            int fd = open(p, O_RDONLY | O_NONBLOCK);
            if (fd < 0) continue;
            char name[128] = {0};
            if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) >= 0 &&
                strstr(name, "Wii U GamePad") != NULL &&
                strstr(name, "Joypad") != NULL) {
                /* Drain any stale buffered events before sleeping */
                struct input_event ev;
                while (read(fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {}
                pfds[nfds].fd = fd;
                pfds[nfds].events = POLLIN;
                nfds++;
            } else {
                close(fd);
            }
        }
        closedir(dir);
    }

    if (nfds == 0) {
        unlink(WAKE_PID_PATH);
        _exit(0);
    }

    bool woke = false;
    while (!woke) {
        int r = poll(pfds, (nfds_t)nfds, -1);
        if (r < 0) {
            if (errno == EINTR) continue;
            break;
        }
        for (int i = 0; i < nfds; i++) {
            if (!(pfds[i].revents & POLLIN)) continue;
            struct input_event ev;
            while (read(pfds[i].fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
                if (ev.type == EV_KEY && ev.value == 1) {
                    woke = true;
                    break;
                }
            }
            if (woke) break;
        }
    }

    for (int i = 0; i < nfds; i++) close(pfds[i].fd);

    if (woke) {
        int lockfd = open(LOCK_PATH, O_CREAT | O_RDWR, 0666);
        if (lockfd >= 0) flock(lockfd, LOCK_EX);
        drh_set_lcd(LCD_MODE_ON);
        bat_mark_load_transition(-1, -1, 1);
        if (lockfd >= 0) { flock(lockfd, LOCK_UN); close(lockfd); }
    }
    unlink(WAKE_PID_PATH);
    _exit(0);
}

static int cmd_lcd(const char *arg) {
    uint8_t mode;
    if (strcmp(arg, "on") == 0) mode = LCD_MODE_ON;
    else if (strcmp(arg, "standby") == 0 || strcmp(arg, "off") == 0) mode = LCD_MODE_STANDBY;
    else if (strcmp(arg, "hardoff") == 0) mode = LCD_MODE_OFF;
    else {
        fprintf(stderr, "lcd mode must be on|off|standby|hardoff\n");
        return 1;
    }
    kill_wake_watcher();
    int r = drh_set_lcd(mode);
    if (r < 0) {
        fprintf(stderr, "set lcd mode failed: %s\n", strerror(-r));
        return 1;
    }
    if (mode == LCD_MODE_STANDBY) {
        spawn_button_wake_watcher();
    }
    bat_mark_load_transition(-1, -1, mode == LCD_MODE_ON ? 1 : 0);
    printf("{\"ok\":true,\"lcd\":\"%s\"}\n", mode == LCD_MODE_ON ? "on" : "off");
    return 0;
}

static int cmd_pair(int argc, char **argv) {
    if (argc < 1) {
        fprintf(stderr, "usage: wiiu-drc-ctl pair <start [4digits]|stop|status>\n");
        return 1;
    }
    int fd = drh_open();
    if (fd < 0) {
        fprintf(stderr, "drh_open failed: %s\n", strerror(-fd));
        return 1;
    }

    if (strcmp(argv[0], "stop") == 0) {
        int r = drh_cdc_xfer(fd, DEST_DRH, SVC_SYS, 7, NULL, 0, NULL, 0, 800);
        uint8_t cafe = DRH_STATE_CAFE;
        drh_cdc_xfer(fd, DEST_DRH, SVC_DEV, 0, &cafe, 1, NULL, 0, 800);
        /* Clear any active "already paired" overlay message if DRC0 is connected */
        if (drh_cdc_xfer(fd, DEST_DRC0, SVC_SYS, 0, NULL, 0, NULL, 0, 300) >= 0) {
            uint8_t clear_msg[4] = { 0x00, 0x00, 0x00, 0x00 };
            drh_cdc_xfer(fd, DEST_DRC0, SVC_DEV, 20, clear_msg, sizeof(clear_msg), NULL, 0, 500);
            uint8_t lcd_on = LCD_MODE_ON;
            drh_cdc_xfer(fd, DEST_DRC0, SVC_LCD, 8, &lcd_on, 1, NULL, 0, 500);
        }
        drh_close(fd);
        unlink(PAIR_STATE_PATH);
        if (r < 0) {
            fprintf(stderr, "wps stop failed: %s\n", strerror(-r));
            return 1;
        }
        printf("{\"ok\":true,\"wps\":\"stopped\"}\n");
        return 0;
    }

    if (strcmp(argv[0], "status") == 0) {
        uint8_t buf[16] = {0};
        int r = drh_cdc_xfer(fd, DEST_DRH, SVC_SYS, 8, NULL, 0, buf, sizeof(buf), 800);
        drh_close(fd);
        if (r < 4) {
            fprintf(stderr, "wps status failed: %d\n", r);
            return 1;
        }
        int st = (int)((buf[0] << 24) | (buf[1] << 16) | (buf[2] << 8) | buf[3]);
        printf("{\"ok\":true,\"wps\":\"%s\",\"code\":%d}\n", wps_status_name(st), st);
        return 0;
    }

    if (strcmp(argv[0], "start") == 0) {
        /* 4 digits in 0..3 -> ♠(0) ♥(1) ♦(2) ♣(3), padded with "5678" per Wii U WPS */
        static const char *syms[4] = { "\xe2\x99\xa0", "\xe2\x99\xa5", "\xe2\x99\xa6", "\xe2\x99\xa3" };
        char d4[5] = {0};
        if (argc >= 2 && strlen(argv[1]) == 4) {
            for (int i = 0; i < 4; i++) {
                if (argv[1][i] < '0' || argv[1][i] > '3') {
                    drh_close(fd);
                    fprintf(stderr, "pin digits must be 0..3\n");
                    return 1;
                }
                d4[i] = argv[1][i];
            }
        } else {
            /* Official Nintendo Wii U CCRSysGetPincode(): derive from DRH mac[6] */
            uint8_t arg = 1, mac[16] = {0};
            int mn = drh_cdc_xfer(fd, DEST_DRH, SVC_SYS, 1, &arg, 1, mac, sizeof(mac), 600);
            if (mn >= 7) {
                uint8_t b = mac[6];
                d4[0] = (char)('0' + ((b >> 6) & 3));
                d4[1] = (char)('0' + ((b >> 4) & 3));
                d4[2] = (char)('0' + ((b >> 2) & 3));
                d4[3] = (char)('0' + (b & 3));
            } else {
                struct timespec ts;
                clock_gettime(CLOCK_REALTIME, &ts);
                unsigned int seed = (unsigned int)(ts.tv_nsec ^ ts.tv_sec ^ getpid());
                for (int i = 0; i < 4; i++) {
                    seed = seed * 1103515245u + 12345u;
                    d4[i] = (char)('0' + ((seed >> 16) & 3));
                }
            }
        }

        /* Match real Wii U Cafe OS pairing behavior: if DRC0 is already connected,
         * send CCRCDCSysDrcDisplayMessage(DRC0, msg=0, timeout=125s) so the GamePad
         * displays Nintendo's built-in "already paired with this Wii U" screen while
         * WPS pairing is in progress, then unmute LCD before starting WPS. */
        if (drh_cdc_xfer(fd, DEST_DRC0, SVC_SYS, 0, NULL, 0, NULL, 0, 400) >= 0) {
            uint16_t msg_timeout = 120 + 5;
            uint8_t msg[4] = {
                0x00, 0x00,
                (uint8_t)(msg_timeout >> 8),
                (uint8_t)(msg_timeout & 0xff)
            };
            drh_cdc_xfer(fd, DEST_DRC0, SVC_DEV, 20, msg, sizeof(msg), NULL, 0, 800);
            usleep(100000);
            uint8_t unmute = 0xff;
            drh_cdc_xfer(fd, DEST_DRC0, SVC_LCD, 8, &unmute, 1, NULL, 0, 800);
        }

        uint8_t args[12];
        args[0] = 1; /* hasArgs = 1 */
        args[1] = (uint8_t)d4[0];
        args[2] = (uint8_t)d4[1];
        args[3] = (uint8_t)d4[2];
        args[4] = (uint8_t)d4[3];
        args[5] = '5';
        args[6] = '6';
        args[7] = '7';
        args[8] = '8';
        args[9] = 0x00;
        args[10] = 120; /* 120s timeout (BE u16) */
        args[11] = DEST_DRC0;

        int r = drh_cdc_xfer(fd, DEST_DRH, SVC_SYS, 6, args, sizeof(args), NULL, 0, 1500);
        drh_close(fd);
        if (r < 0) {
            fprintf(stderr, "wps start failed: %s\n", strerror(-r));
            return 1;
        }

        char symstr[32];
        snprintf(symstr, sizeof(symstr), "%s %s %s %s",
                 syms[d4[0] - '0'], syms[d4[1] - '0'], syms[d4[2] - '0'], syms[d4[3] - '0']);

        FILE *pf = fopen(PAIR_STATE_PATH, "w");
        if (pf) {
            fprintf(pf, "%s %s\n", d4, symstr);
            fclose(pf);
        }

        printf("{\"ok\":true,\"wps\":\"searching\",\"pairPin\":\"%s\",\"pairSymbols\":\"%s\"}\n",
               d4, symstr);
        return 0;
    }

    drh_close(fd);
    fprintf(stderr, "unknown pair subcommand: %s\n", argv[0]);
    return 1;
}

static int cmd_stream(const char *mode) {
    if (has_lvds_connector()) {
        ensure_hypr_env();
        char cur[32] = "";
        detect_stream_mode(cur, sizeof(cur));
        int rc = 1;
        if (strcmp(mode, "mirror") == 0) {
            rc = system("hyprctl eval 'hl.monitor({ output = \"LVDS-1\", mode = \"854x480@60\", position = \"auto\", scale = 1, mirror = \"HDMI-A-1\", disabled = false }); hl.config({ input = { tablet = { output = \"HDMI-A-1\" } } })' >/dev/null 2>&1");
            kill_wake_watcher();
            drh_set_lcd(LCD_MODE_ON);
            bat_mark_load_transition(-1, -1, 1);
        } else if (strcmp(mode, "extend") == 0) {
            /* Switching directly from mirror -> extend doesn't advertise wl_output
             * for LVDS-1, leaving omarchy-shell without wallpaper/bar layers (black
             * screen). Cycling disabled=true briefly forces a fresh monitoradded
             * event and wl_output global so wallpaper & bar spawn cleanly.
             * Place LVDS-1 (854x480) centered directly below the 1280x720 TV:
             * x = (1280 - 854) / 2 = 213, y = 720. */
            if (strcmp(cur, "mirror") == 0) {
                system("hyprctl eval 'hl.monitor({ output = \"LVDS-1\", disabled = true })' >/dev/null 2>&1");
                usleep(250000);
            }
            rc = system("hyprctl eval 'hl.monitor({ output = \"LVDS-1\", mode = \"854x480@60\", position = \"213x720\", scale = 1, mirror = \"\", disabled = false }); hl.config({ input = { tablet = { output = \"LVDS-1\" } } })' >/dev/null 2>&1");
            kill_wake_watcher();
            drh_set_lcd(LCD_MODE_ON);
            bat_mark_load_transition(-1, -1, 1);
        } else if (strcmp(mode, "off") == 0) {
            /* Keep LVDS-1 configured and put the GamePad LCD into wake-on-button
             * standby so pressing any GamePad button wakes the screen instantly. */
            return cmd_lcd("standby");
        } else {
            fprintf(stderr, "stream mode must be mirror|extend|off\n");
            return 1;
        }
        printf("{\"ok\":%s,\"stream\":\"%s\"}\n", rc == 0 ? "true" : "false", mode);
        return rc == 0 ? 0 : 1;
    } else {
        /* Pre-reboot fallback: use wake-on-button standby for off */
        if (strcmp(mode, "off") == 0)
            return cmd_lcd("standby");
        if (strcmp(mode, "mirror") == 0 || strcmp(mode, "extend") == 0)
            return cmd_lcd("on");
        fprintf(stderr, "stream mode must be mirror|extend|off\n");
        return 1;
    }
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr,
            "Usage: wiiu-drc-ctl <command>\n"
            "  status                     Print JSON telemetry (battery, brightness, lcd, stream, wps)\n"
            "  brightness <1..5>          Set GamePad LCD backlight level\n"
            "  powersave <on|off>         Toggle GamePad LCD Power-Saving Mode (CABC)\n"
            "  lcd <on|off|standby>       Set GamePad LCD power mode\n"
            "  stream <mirror|extend|off> Set GamePad video streaming mode\n"
            "  pair start [4digits]       Start WPS pairing (4 digits 0-3 = ♠ ♥ ♦ ♣)\n"
            "  pair status                Query WPS pairing status\n"
            "  pair stop                  Stop WPS pairing\n");
        return 1;
    }

    int lockfd = open(LOCK_PATH, O_CREAT | O_RDWR, 0666);
    if (lockfd >= 0) {
        fchmod(lockfd, 0666);
        flock(lockfd, LOCK_EX);
    }

    int rc = 1;
    if (strcmp(argv[1], "status") == 0)
        rc = cmd_status();
    else if (strcmp(argv[1], "brightness") == 0 && argc >= 3)
        rc = cmd_brightness(argv[2]);
    else if (strcmp(argv[1], "powersave") == 0 && argc >= 3)
        rc = cmd_powersave(argv[2]);
    else if (strcmp(argv[1], "lcd") == 0 && argc >= 3)
        rc = cmd_lcd(argv[2]);
    else if (strcmp(argv[1], "stream") == 0 && argc >= 3)
        rc = cmd_stream(argv[2]);
    else if (strcmp(argv[1], "pair") == 0)
        rc = cmd_pair(argc - 2, argv + 2);
    else
        fprintf(stderr, "unknown command: %s\n", argv[1]);

    if (lockfd >= 0) {
        flock(lockfd, LOCK_UN);
        close(lockfd);
    }
    return rc;
}
