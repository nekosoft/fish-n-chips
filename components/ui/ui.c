#include "ui.h"

#include <stdio.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board.h"
#include "display.h"
#include "input.h"
#include "wifi_scan.h"
#include "ble_scan.h"
#include "art.gen.h"
#include "list_order.h"
#include "sigs.gen.h"
#include "behaviour.h"
#include "classifier.h"
#include "esp_wifi_types.h"
#include "settings.h"
#include "scanner.h"
#include "wifi_frames.h"

/*
 * Screens:
 *
 *   HOME      the night-market cat. Its mood shows what's around (calm /
 *             curious '?' / alarmed '!'), and the icon rail on the right
 *             opens the other screens: SNIFF, ALERT (n), SETTINGS.
 *   ALERT     exactly what's raising the alert, nothing else: behaviour
 *             alerts, then warn/alert matches heard in the last minute.
 *   SNIFF     everything both radios can see, matches first.
 *   SETTINGS  screen timeout, character, surveillance mode, drone Wi-Fi
 *             RID, forget ignored devices and networks.
 *   SURVEILLANCE  a dim screen for long battery runs that lights up when
 *             something is caught; no bar. See its section below.
 *
 * Every screen has the same column of icons down the right-hand edge:
 * SNIFF, ALERT, SET (magnifier, bell, gear), with the current screen
 * highlighted by a white frame (the bell goes red with a count badge).
 *
 * Touch (S3): tap an icon on the right to go there. Lists: tap a row to select it
 * (the list keeps the selection centred, so tapping near an edge scrolls);
 * long-press a row to ignore that device (or stop ignoring it). Settings:
 * tap a row to change it. Taps on the cat do nothing.
 *
 * Buttons, the same on both boards and everywhere: tap top = up, tap
 * bottom = down, hold top = open / select, hold bottom = back out one level
 * (DETAIL -> its list -> HOME; on HOME it turns the screen off).
 *   HOME      taps move the rail highlight; hold top opens it.
 *   lists     taps scroll; hold top opens the selected device.
 *   DETAIL    taps change page; hold top asks whether to ignore it.
 *   SETTINGS  taps move between rows; hold top changes the row.
 *
 * Scanning runs in the background (components/scanner) regardless of the
 * screen. The backlight turns off after the configured timeout; the press
 * that wakes it is swallowed, and a new serious alert wakes it too.
 */

static const char *TAG = "ui";

/* Who made this: on the splash screen and at the foot of SETTINGS. Plain
 * ASCII, as the font has nothing else. */
#define FNC_AUTHOR      "Yianna Paris"
#define FNC_AUTHOR_NICK "punk_fairybread"

/* A RELEASE with press_ms >= this came from a hold whose LONG already fired. */
#define TAP_MAX_MS 600

#define UI_TICK_MS   100
#define ASSESS_TICKS 5 /* re-evaluate the surroundings every 0.5 s */
#define BACKLIGHT_ON 80
#define COLOR_AMBER  RGB565(0xFF, 0xA0, 0x00)
#define COLOR_NIGHT  0x10C7 /* night_sky indigo, as in night-market */

/* ---------- battery sense ----------
 * Both boards: ~2:1 divider (two 100k resistors) into an ADC1 channel.
 * Channel and optional divider-enable pin come from board.h (v1.1: GPIO 34
 * + enable on GPIO 14; S3: GPIO 4). The reading goes through the chip's
 * ADC calibration to millivolts, then a LiPo discharge curve to percent:
 * the old straight line over raw counts put a healthy battery at 0%.
 */
#define BAT_ADC_UNIT ADC_UNIT_1
#define BAT_ADC_CHAN ((adc_channel_t)BOARD_BAT_ADC_CHAN)
#define BAT_USB_MV   4350 /* above any LiPo: USB power with no battery */

static adc_oneshot_unit_handle_t s_adc = NULL;
static adc_cali_handle_t s_adc_cali = NULL;

static void output_high(int pin)
{
    gpio_config_t io = {.pin_bit_mask = 1ULL << pin, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&io);
    gpio_set_level(pin, 1);
}

static void battery_init(void)
{
#if BOARD_PIN_POWER_ON >= 0
    output_high(BOARD_PIN_POWER_ON);
#endif
#if BOARD_PIN_BAT_EN >= 0
    output_high(BOARD_PIN_BAT_EN);
#endif

    adc_oneshot_unit_init_cfg_t ucfg = {.unit_id = BAT_ADC_UNIT};
    adc_oneshot_new_unit(&ucfg, &s_adc);
    adc_oneshot_chan_cfg_t ccfg = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12,
    };
    adc_oneshot_config_channel(s_adc, BAT_ADC_CHAN, &ccfg);

#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    adc_cali_curve_fitting_config_t cal = {
        .unit_id = BAT_ADC_UNIT, .chan = BAT_ADC_CHAN, .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12};
    if (adc_cali_create_scheme_curve_fitting(&cal, &s_adc_cali) != ESP_OK)
        s_adc_cali = NULL;
#elif ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
    adc_cali_line_fitting_config_t cal = {
        .unit_id = BAT_ADC_UNIT, .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12};
    if (adc_cali_create_scheme_line_fitting(&cal, &s_adc_cali) != ESP_OK)
        s_adc_cali = NULL;
#endif
    if (!s_adc_cali)
        ESP_LOGW(TAG, "no ADC calibration; battery readings are approximate");
}

/* One battery reading in mV (0 if unknown), averaged over a few reads. */
static int battery_sample_mv(void)
{
    if (!s_adc)
        return 0;
    int sum = 0, n = 0;
    for (int i = 0; i < 8; i++) {
        int raw = 0, mv = 0;
        if (adc_oneshot_read(s_adc, BAT_ADC_CHAN, &raw) != ESP_OK)
            continue;
        if (!s_adc_cali || adc_cali_raw_to_voltage(s_adc_cali, raw, &mv) != ESP_OK)
            mv = raw * 3100 / 4095; /* uncalibrated: 12 dB spans ~0-3.1 V */
        sum += mv;
        n++;
    }
    return n ? sum / n * 2 : 0; /* undo the 2:1 divider */
}

/* The battery voltage, smoothed: one sample a second into a moving average
 * over ~16 s, so ADC noise doesn't flicker the percentage. A jump of more
 * than 300 mV (USB plugged in or out) is taken at once. */
static int battery_mv(void)
{
    static int32_t avg16; /* mV x 16; 0 = no reading yet */
    static int64_t last_sample, last_log;
    int64_t now = esp_timer_get_time();
    if (avg16 == 0 || now - last_sample >= 1000000LL) {
        last_sample = now;
        int mv = battery_sample_mv();
        if (avg16 == 0 || mv - avg16 / 16 > 300 || avg16 / 16 - mv > 300)
            avg16 = mv * 16;
        else
            avg16 += mv - avg16 / 16;
    }
    if (now - last_log > 30 * 1000000LL) {
        last_log = now;
        ESP_LOGI(TAG, "battery %d mV%s", (int)(avg16 / 16), s_adc_cali ? "" : " (uncalibrated)");
    }
    return (int)(avg16 / 16);
}

static bool battery_on_usb(void)
{
    return battery_mv() > BAT_USB_MV;
}

/* A single LiPo cell under light load: mV -> percent, linear between. */
static int battery_curve_percent(int mv)
{
    static const struct {
        int mv, pct;
    } curve[] = {{3300, 0},  {3600, 5},  {3700, 15}, {3750, 25}, {3800, 40},
                 {3850, 55}, {3900, 65}, {4000, 80}, {4100, 92}, {4180, 100}};
    const int n = (int)(sizeof(curve) / sizeof(curve[0]));
    if (mv <= curve[0].mv)
        return 0;
    for (int i = 1; i < n; i++)
        if (mv < curve[i].mv)
            return curve[i - 1].pct +
                   (mv - curve[i - 1].mv) * (curve[i].pct - curve[i - 1].pct) / (curve[i].mv - curve[i - 1].mv);
    return 100;
}

/* The percentage shown: it only moves once the reading is 2 points away,
 * so a battery sitting on a boundary doesn't flip between 3% and 4%. */
static int battery_percent(void)
{
    static int shown = -1;
    int pct = battery_curve_percent(battery_mv());
    if (shown < 0 || pct >= shown + 2 || pct <= shown - 2 || pct == 0 || pct == 100)
        shown = pct;
    return shown;
}

/* "73%", or "USB" when there's no battery to measure. */
static void battery_text(char *out, size_t n)
{
    if (battery_on_usb())
        snprintf(out, n, "USB");
    else
        snprintf(out, n, "%d%%", battery_percent());
}

/* ---------- screens ---------- */

typedef enum {
    SCR_HOME = 0,
    SCR_SNIFF,
    SCR_ALERT,
    SCR_SETTINGS,
    SCR_DETAIL,   /* one device, opened from ALERT or SNIFF; not on the bar */
    SCR_STAKEOUT, /* surveillance mode, started from SETTINGS; not on the bar */
    SCR_IGNORED,  /* what's ignored, opened from SETTINGS; not on the bar */
    SCR_COUNT,
} screen_id_t;

typedef struct {
    const char *name;
    void (*on_enter)(void);
    void (*on_tick)(void);                   /* ~10 Hz while the screen is on */
    void (*on_input)(const input_event_t *); /* button / touch events */
} screen_t;

static screen_id_t s_current = SCR_HOME;
static screen_id_t s_prev_screen = SCR_HOME; /* the one before s_current */
static int s_list_sel = 0;                   /* cursor for the list screens and Settings */

static void screen_switch(screen_id_t next);

static uint32_t now_ms32(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static bool is_tap(const input_event_t *ev)
{
    return ev->evt == BTN_EVT_RELEASE && ev->press_ms < TAP_MAX_MS;
}

/* ---------- chrome: status bar + navigation rail ----------
 * The rail is a column of icons down the right-hand edge, the full height
 * of the screen: SNIFF, ALERT, SET from top to bottom. HOME isn't on it:
 * hold bottom (back) gets there from anywhere. The status bar
 * runs along the top of everything to its left, and screens draw in what
 * is left: content_w() wide, from content_y0() to the bottom edge. */

#define STATUS_H  19 /* 2x text */
#define STATUS_SC 2

/* The v1.1's screen (240x135) is smaller than the S3's and its pixels are
 * finer, so text the S3 draws at 1x is drawn at 2x there, in layouts that
 * make room for it. Everything keyed on SMALL_SCREEN leaves the S3 as it was. */
#define SMALL_SCREEN (DISPLAY_W < 300)

static int draw_wrapped_on(int x, int y, const char *text, int cols, int max_lines, uint16_t fg, uint16_t bg,
                           uint8_t sc);
static int wrapped_lines(const char *text, int cols);

static const sprite_t *const s_bar_icons[] = {&nav_sniff_sprite, &nav_alert_sprite, &nav_set_sprite, &nav_feed_sprite};
/* The last item isn't a screen: it feeds the fish (HOME stands in for it here). */
static const screen_id_t s_bar_target[] = {SCR_SNIFF, SCR_ALERT, SCR_SETTINGS, SCR_HOME};
#define BAR_N    4
#define BAR_FEED 3

/* 10x10 icons: 3x where a quarter of the height has room (S3: 42 px), else 2x (v1.1: 33). */
static uint8_t bar_scale(void)
{
    return DISPLAY_H / BAR_N >= NAV_SNIFF_H * 3 + 8 ? 3 : 2;
}
static int rail_w(void)
{
    return NAV_SNIFF_W * bar_scale() + 8;
}
static int rail_x(void)
{
    return DISPLAY_W - rail_w();
}

static int content_w(void)
{
    return rail_x() - 1;
}
static int content_y0(void)
{
    return STATUS_H + 1;
}
static int content_h(void)
{
    return DISPLAY_H - content_y0();
}

static char s_toast[24];      /* short feedback, shown in the status bar */
static int64_t s_toast_until; /* esp_timer us */

static void toast(const char *msg)
{
    snprintf(s_toast, sizeof(s_toast), "%s", msg);
    s_toast_until = esp_timer_get_time() + 2000 * 1000;
}

/* A message in a box in the middle of the content, for 2 s: bigger than a
 * toast, for "that didn't happen, and here's why". */
static char s_popup[2][40];
static int64_t s_popup_until; /* esp_timer us */

static void popup(const char *title, const char *line)
{
    snprintf(s_popup[0], sizeof(s_popup[0]), "%s", title);
    snprintf(s_popup[1], sizeof(s_popup[1]), "%s", line);
    s_popup_until = esp_timer_get_time() + 2000 * 1000;
}

/* Title on the left; on the right the battery, or a recent toast. */
static void draw_status(const char *title, uint16_t bg)
{
    const int cw = FONT_CELL_W * STATUS_SC;
    display_fill_rect(0, 0, content_w(), STATUS_H, bg);
    char text[40];
    if (esp_timer_get_time() < s_toast_until) { /* a toast takes the whole bar */
        snprintf(text, sizeof(text), "%.*s", (content_w() - 4) / cw, s_toast);
        display_blit_text(2, 2, text, COLOR_WHITE, bg, STATUS_SC);
        return;
    }
    char bat[8];
    battery_text(bat, sizeof(bat));
    int bw = cw * (int)strlen(bat);
    display_blit_text(content_w() - bw - 2, 2, bat, COLOR_WHITE, bg, STATUS_SC);
    snprintf(text, sizeof(text), "%.*s", (content_w() - bw - 10) / cw, title); /* never into the battery */
    display_blit_text(2, 2, text, COLOR_WHITE, bg, STATUS_SC);
}

/* Columns the status title has before the battery (at 100%). */
static int status_cols(void)
{
    return (content_w() - FONT_CELL_W * STATUS_SC * 4 - 10) / (FONT_CELL_W * STATUS_SC);
}
/* ---------- shared formatting ---------- */

static uint16_t sev_color(uint16_t cat)
{
    switch (sig_severities[cat]) {
    case 2:
        return COLOR_RED;
    case 1:
        return COLOR_AMBER;
    default:
        return COLOR_MED_PURPLE;
    }
}

/* The Radios setting, for the screens that say when one is off. */
static bool radios_off(void)
{
    return settings_get()->radios == RADIOS_OFF;
}

/* With only one radio on: what the other one would have caught, for
 * ALERT, SNIFF and HOME. NULL with both on, or both off. */
static const char *radio_off_note(void)
{
    switch (settings_get()->radios) {
    case RADIOS_WIFI:
        return "Bluetooth is off, so trackers and following aren't detected.";
    case RADIOS_BT:
        return "Wi-Fi is off, so Wi-Fi cameras and networks aren't detected.";
    default:
        return NULL;
    }
}

/* Time since the device was last heard, 3 chars: "now", " 5s", "12s", " 3m", " 1h". */
static void fmt_age(uint32_t ms, char out[5])
{
    uint32_t s = ms / 1000;
    if (s < 3)
        snprintf(out, 5, "now");
    else if (s < 60)
        snprintf(out, 5, "%2lus", (unsigned long)s);
    else if (s < 3600)
        snprintf(out, 5, "%2lum", (unsigned long)(s / 60));
    else
        snprintf(out, 5, "%2luh", (unsigned long)(s / 3600));
}

/* One-line alert text, e.g. "21m Apple away!", "BLE SPAM x8!", "TWIN? Cafe",
 * "DEAUTH Cafe" (the end of the address while nothing has named it). */
static void fmt_alert(const beh_alert_t *a, char *out, size_t sz)
{
    switch (a->kind) {
    case BEH_ALERT_FOLLOWING:
        snprintf(out, sz, "%um %s!", (unsigned)a->minutes, sig_labels[a->cat]);
        break;
    case BEH_ALERT_BLE_SPAM:
        snprintf(out, sz, "BLE SPAM x%u!", (unsigned)a->senders);
        break;
    case BEH_ALERT_EVIL_TWIN:
        snprintf(out, sz, "TWIN%s %s", a->strong ? "!" : "?", a->ssid);
        break;
    case BEH_ALERT_DEAUTH:
        if (a->ssid[0])
            snprintf(out, sz, "DEAUTH %s", a->ssid);
        else
            snprintf(out, sz, "DEAUTH ..%02X:%02X:%02X", a->addr[3], a->addr[4], a->addr[5]);
        break;
    }
}

/* Category icon: art/icon_<sig_icons[cat]>.json, looked up once per category.
 * The signature compiler guarantees the sprite exists. */
static const sprite_t *cat_icon(uint16_t cat)
{
    static const sprite_t *cache[SIG_CAT__COUNT];
    static bool looked_up[SIG_CAT__COUNT];
    if (cat == SIG_CAT_NONE || cat >= SIG_CAT__COUNT)
        return NULL;
    if (!looked_up[cat]) {
        char name[32];
        snprintf(name, sizeof(name), "icon_%s", sig_icons[cat]);
        cache[cat] = art_find(name);
        looked_up[cat] = true;
    }
    return cache[cat];
}

/* ---------- scan snapshots ----------
 * Static: ~4 KB together, too big for the UI task stack (night-market
 * crashed on exactly this). Only the UI task touches them. */

#define LIST_MAX_AGE_MS (5 * 60 * 1000) /* hide entries unseen this long */
#define ALERTS_MAX      6

static ble_scan_entry_t s_ble[BLE_SCAN_MAX_RESULTS];
static wifi_scan_entry_t s_wifi[WIFI_SCAN_MAX_RESULTS];
static beh_alert_t s_alerts[ALERTS_MAX];

/* ---------- assessment: what's around right now ----------
 *   serious  behaviour alerts + warn/alert matches seen recently
 *   notable  info matches of at least medium confidence (low-confidence
 *            broad rules like "Apple FM?" are everywhere; they don't count)
 * Ignored devices (the user's own tags, a neighbour's doorbell...) never
 * count, and a tracker that already
 * raised a "following" alert isn't counted twice.
 *
 * The counts drive the ALERT badge. The cat's mood reacts to what's NEW,
 * not to what's merely present (a neighbour's tracker or camera would
 * otherwise keep it frozen forever): curious for MOOD_CURIOUS_MS after a new
 * notable device, alarmed for MOOD_ALARM_MS after a new serious one, and
 * alarmed for as long as a behaviour alert is active. "New" = not among the
 * last KNOWN_MAX devices it reacted to; trackers that rotate their address
 * will catch its eye again. A new serious device also wakes the screen. */

#define ASSESS_BLE_RECENT_MS  (60 * 1000)
#define ASSESS_WIFI_RECENT_MS (30 * 1000)
#define MOOD_CURIOUS_MS       (10 * 1000)
#define MOOD_ALARM_MS         (30 * 1000)
#define KNOWN_MAX             64

typedef enum { MOOD_CALM = 0, MOOD_CURIOUS, MOOD_ALARMED } mood_t;

/* Something that just appeared, as surveillance mode reports it: one device,
 * or a behaviour alert (then `beh` is set and `cat` is the tracker's category
 * for "following", else none). */
typedef struct {
    bool beh;
    beh_alert_kind_t kind;
    uint16_t cat;
    int8_t rssi;
    char label[24];
    uint32_t at_ms;
} sighting_t;

static struct {
    mood_t mood;
    unsigned serious, notable;                 /* present now */
    unsigned high;                             /* of the serious: severity alert, or a behaviour alert */
    unsigned tags, apple;                      /* heard recently, not ignored: tracker hardware / other Apple Find My */
    bool new_serious, new_notable;             /* something appeared this assessment */
    sighting_t newest_serious, newest_notable; /* the most serious of what appeared */
    sighting_t fresh[4];                       /* every new serious sighting, most serious first */
    size_t fresh_n;
    uint32_t curious_until, alarm_until;
} s_seen;

static beh_alert_t s_prev_alerts[ALERTS_MAX]; /* last assessment's, to spot new ones */
static size_t s_prev_an;

static uint8_t s_known[KNOWN_MAX][6]; /* devices the cat already reacted to */
static size_t s_known_n, s_known_next;

/* True the first time `id` is seen (then remembered). */
static bool novel(const uint8_t id[6])
{
    for (size_t i = 0; i < s_known_n; i++)
        if (memcmp(s_known[i], id, 6) == 0)
            return false;
    memcpy(s_known[s_known_next], id, 6);
    s_known_next = (s_known_next + 1) % KNOWN_MAX;
    if (s_known_n < KNOWN_MAX)
        s_known_n++;
    return true;
}

/* Is this a "serious" sighting? The single rule behind the ALERT badge,
 * the cat, and the top section of the ALERT list. `alerts` are the current
 * behaviour alerts: a tracker already raising "following" isn't counted
 * again. */
static bool serious_ble(const ble_scan_entry_t *b, uint32_t now, const beh_alert_t *alerts, size_t an)
{
    if (b->category == SIG_CAT_NONE || sig_severities[b->category] < 1 ||
        now - b->last_seen_ms > ASSESS_BLE_RECENT_MS || behaviour_is_mine(b->addr))
        return false;
    for (size_t k = 0; k < an; k++)
        if (alerts[k].kind == BEH_ALERT_FOLLOWING && memcmp(alerts[k].addr, b->addr, 6) == 0)
            return false;
    return true;
}

static bool serious_wifi(const wifi_scan_entry_t *w, uint32_t now)
{
    return w->category != SIG_CAT_NONE && sig_severities[w->category] >= 1 &&
           now - w->last_seen_ms <= ASSESS_WIFI_RECENT_MS && !behaviour_is_mine(w->bssid);
}

/* Does this behaviour alert light the bell? An evil twin only when it's
 * strong (one name both open and secured) and the user hasn't ignored that
 * name: a weak twin (radios from different makers under one name) is how
 * big networks like offices look, so it's information, shown in SNIFF. A
 * deauth flood unless its network is ignored: by name, or by address while
 * nothing has named it. */
static bool alert_counts(const beh_alert_t *a)
{
    if (a->kind == BEH_ALERT_EVIL_TWIN)
        return a->strong && !settings_ssid_ignored(a->ssid);
    if (a->kind == BEH_ALERT_DEAUTH)
        return a->ssid[0] ? !settings_ssid_ignored(a->ssid) : !behaviour_is_mine(a->addr);
    return true;
}

static bool same_alert(const beh_alert_t *a, const beh_alert_t *b)
{
    if (a->kind != b->kind)
        return false;
    if (a->kind == BEH_ALERT_FOLLOWING || a->kind == BEH_ALERT_DEAUTH)
        return memcmp(a->addr, b->addr, 6) == 0;
    if (a->kind == BEH_ALERT_EVIL_TWIN)
        return strcmp(a->ssid, b->ssid) == 0 && a->strong == b->strong;
    return true; /* one BLE spam episode at a time */
}

/* Behaviour alerts first, then by severity, then the stronger signal. */
static bool outranks(const sighting_t *a, const sighting_t *b)
{
    int ra = a->beh ? 3 : sig_severities[a->cat], rb = b->beh ? 3 : sig_severities[b->cat];
    return ra > rb || (ra == rb && a->rssi > b->rssi);
}

/* Keep `cand` in `*best` if it ranks higher. */
static void keep_newest(sighting_t *best, bool *have, const sighting_t *cand)
{
    if (!*have || outranks(cand, best)) {
        *best = *cand;
        *have = true;
    }
}

/* A new serious sighting: the best of them, and all of them in rank order
 * (the lowest-ranked drop off if there are more than fit). */
static void add_serious(bool *have, const sighting_t *cand)
{
    keep_newest(&s_seen.newest_serious, have, cand);
    size_t n = s_seen.fresh_n, cap = sizeof(s_seen.fresh) / sizeof(s_seen.fresh[0]);
    size_t at = n;
    while (at > 0 && outranks(cand, &s_seen.fresh[at - 1]))
        at--;
    if (at >= cap)
        return;
    if (n == cap)
        n--;
    memmove(&s_seen.fresh[at + 1], &s_seen.fresh[at], (n - at) * sizeof(s_seen.fresh[0]));
    s_seen.fresh[at] = *cand;
    s_seen.fresh_n = n + 1;
}

static void sighting_of(sighting_t *o, uint16_t cat, int8_t rssi, uint32_t now)
{
    memset(o, 0, sizeof(*o));
    o->cat = cat;
    o->rssi = rssi;
    o->at_ms = now;
    snprintf(o->label, sizeof(o->label), "%s", sig_labels[cat]);
}

/* Show this alert level instead of the real one (bell, mood, lantern): -1
 * = the real one, 0 quiet, 1 medium, 2 high. The tour sets it to explain
 * the alerts; the lantern bench demo cycles it. */
static int s_level_override = -1;

static void assess(void)
{
    uint32_t now = now_ms32();
    size_t an = behaviour_alerts(s_alerts, ALERTS_MAX, now);
    size_t bn = ble_scan_get_results(s_ble, BLE_SCAN_MAX_RESULTS);
    size_t wn = wifi_scan_get_results(s_wifi, WIFI_SCAN_MAX_RESULTS);
    unsigned counting = 0, notable = 0;
    for (size_t i = 0; i < an; i++)
        counting += alert_counts(&s_alerts[i]);
    unsigned serious = counting, high = counting; /* behaviour alerts are high */
    bool new_serious = false, new_notable = false;
    sighting_t cand;
    s_seen.fresh_n = 0;

    for (size_t i = 0; i < an; i++) {
        bool seen_before = false;
        for (size_t k = 0; k < s_prev_an && !seen_before; k++)
            seen_before = same_alert(&s_alerts[i], &s_prev_alerts[k]);
        if (seen_before || !alert_counts(&s_alerts[i]))
            continue;
        const beh_alert_t *a = &s_alerts[i];
        sighting_of(&cand, a->kind == BEH_ALERT_FOLLOWING ? a->cat : SIG_CAT_NONE, a->rssi, now);
        cand.beh = true;
        cand.kind = a->kind;
        fmt_alert(a, cand.label, sizeof(cand.label));
        add_serious(&new_serious, &cand);
    }
    memcpy(s_prev_alerts, s_alerts, an * sizeof(s_alerts[0]));
    s_prev_an = an;

    unsigned tags = 0, apple = 0;
    for (size_t i = 0; i < bn; i++) {
        const ble_scan_entry_t *b = &s_ble[i];
        /* Context for the home status line, whether or not it alerts. */
        if (b->category != SIG_CAT_NONE && now - b->last_seen_ms <= ASSESS_BLE_RECENT_MS &&
            !behaviour_is_mine(b->addr)) {
            if (sig_is_tracker[b->category])
                tags++;
            else if (b->category == SIG_CAT_APPLE_FINDMY)
                apple++;
        }
        if (serious_ble(b, now, s_alerts, an)) {
            serious++;
            high += sig_severities[b->category] >= 2;
            if (novel(b->addr)) {
                sighting_of(&cand, b->category, b->rssi, now);
                add_serious(&new_serious, &cand);
            }
        } else if (b->category != SIG_CAT_NONE && sig_severities[b->category] == 0 &&
                   now - b->last_seen_ms <= ASSESS_BLE_RECENT_MS && !behaviour_is_mine(b->addr) &&
                   b->confidence >= SIG_CONF_MEDIUM) {
            notable++;
            if (novel(b->addr)) {
                sighting_of(&cand, b->category, b->rssi, now);
                keep_newest(&s_seen.newest_notable, &new_notable, &cand);
            }
        }
    }
    for (size_t i = 0; i < wn; i++) {
        const wifi_scan_entry_t *w = &s_wifi[i];
        if (serious_wifi(w, now)) {
            serious++;
            high += sig_severities[w->category] >= 2;
            if (novel(w->bssid)) {
                sighting_of(&cand, w->category, w->rssi, now);
                add_serious(&new_serious, &cand);
            }
        } else if (w->category != SIG_CAT_NONE && sig_severities[w->category] == 0 &&
                   now - w->last_seen_ms <= ASSESS_WIFI_RECENT_MS && !behaviour_is_mine(w->bssid) &&
                   w->confidence >= SIG_CONF_MEDIUM) {
            notable++;
            if (novel(w->bssid)) {
                sighting_of(&cand, w->category, w->rssi, now);
                keep_newest(&s_seen.newest_notable, &new_notable, &cand);
            }
        }
    }
    /* Two tiers: something high alarms the character; something medium
     * (warn: a doorbell camera, a Flipper) makes it curious for as long. */
    bool new_high = false;
    for (size_t i = 0; i < s_seen.fresh_n; i++)
        new_high |= s_seen.fresh[i].beh || sig_severities[s_seen.fresh[i].cat] >= 2;
    if (new_high)
        s_seen.alarm_until = now + MOOD_ALARM_MS;
    else if (new_serious && (int32_t)(now + MOOD_ALARM_MS - s_seen.curious_until) > 0)
        s_seen.curious_until = now + MOOD_ALARM_MS;
    if (new_notable)
        if ((int32_t)(now + MOOD_CURIOUS_MS - s_seen.curious_until) > 0)
            s_seen.curious_until = now + MOOD_CURIOUS_MS;
    s_seen.serious = serious;
    s_seen.high = high;
    s_seen.tags = tags;
    s_seen.apple = apple;
    s_seen.notable = notable;
    s_seen.new_serious = new_serious;
    s_seen.new_notable = new_notable;
    for (size_t i = 0; i < s_seen.fresh_n; i++)
        ESP_LOGI(TAG, "new serious: %s", s_seen.fresh[i].label);
    if (new_notable)
        ESP_LOGI(TAG, "new notable: %s", s_seen.newest_notable.label);
    /* Signed difference: correct across the 49-day tick wrap. */
    if (counting || (int32_t)(s_seen.alarm_until - now) > 0)
        s_seen.mood = MOOD_ALARMED;
    else if ((int32_t)(s_seen.curious_until - now) > 0)
        s_seen.mood = MOOD_CURIOUS;
    else
        s_seen.mood = MOOD_CALM;
#ifdef FNC_DEMO_LANTERN
    /* Bench demo, off unless built with -DFNC_DEMO_LANTERN: every 20 s the
     * alert level steps quiet -> medium -> high, for the bell, the mood and
     * the lantern only (the ALERT list stays as it is). Never ship it. */
    static int demo_phase = -1;
    int phase = (int)((now / 20000u) % 3u);
    if (phase != demo_phase) {
        demo_phase = phase;
        ESP_LOGW(TAG, "DEMO lantern: %s", phase == 0 ? "quiet" : phase == 1 ? "medium" : "high");
    }
    s_level_override = phase;
#endif
    if (s_level_override >= 0) {
        s_seen.serious = s_level_override >= 1;
        s_seen.high = s_level_override == 2;
        s_seen.mood = s_level_override == 2 ? MOOD_ALARMED : s_level_override == 1 ? MOOD_CURIOUS : MOOD_CALM;
    }
}

/* ---------- HOME: the character ----------
 * Who lives here is a setting: the night-market cat, or the fish in its
 * bowl. Both show the same mood (calm / curious '?' / alarmed '!') and can
 * be petted; only the scene and the way they move differ. */

#define CAT_STEP_PX     6
#define CAT_STEP_TICKS  2  /* 200 ms per step at the 100 ms UI tick */
#define CAT_PAUSE_PCT   25 /* chance to pause after each step */
#define CAT_FLIP_PCT    50 /* chance to turn around after a pause */
#define CAT_PAUSE_MIN   8  /* 0.8 s */
#define CAT_PAUSE_MAX   30 /* 3.0 s */
#define CAT_HEART_TICKS 16 /* 1.6 s: heart after a tap on the cat (touch) */

/* Home's button cursor: index into s_bar_target, or -1 = nothing
 * highlighted (only at boot). Coming back home it lands on the icon of the
 * screen you left, so stepping carries on from there; taps move it, hold
 * top opens it. */
static int s_bar_sel = -1;

static struct {
    uint32_t tick;
    int heart_left; /* petted: ticks the heart is still showing */
} s_home;

static struct {
    int x, dir;
    bool pausing;
    int pause_left;
} s_cat = {.dir = 1};

/* Fixed star positions as fractions of the screen (per mille), so the sky
 * doesn't shimmer and still spreads out on both screen sizes. */
static const struct {
    uint16_t x, y;
} s_stars[] = {
    {38, 60},   {88, 140}, {200, 50},  {300, 110}, {438, 190}, {563, 70},  {656, 120},
    {763, 180}, {875, 50}, {938, 140}, {125, 470}, {281, 530}, {719, 560}, {906, 470},
};

/* 40x40 cat: 3x on the S3 (120 of 137 px), 2x on the v1.1 (80 of 110). */
static int cat_scale(int area_h)
{
    int s = (area_h - 8) / CUTE_CAT_H;
    return s > 3 ? 3 : (s < 1 ? 1 : s);
}

static int bar_index(screen_id_t scr);

/* A button hint in the status line, shown briefly after arriving home and
 * after each tap, then back to the usual "all quiet, 1 tag". */
#define HOME_HINT_MS 4000
static uint32_t s_home_hint_until;

static void home_enter(void)
{
    int i = bar_index(s_prev_screen);
    if (i >= 0)
        s_bar_sel = i; /* else (surveillance, boot): leave it where it was */
    s_home_hint_until = now_ms32() + HOME_HINT_MS;
}

static void cat_walk(int cat_w)
{
    if (s_seen.mood != MOOD_CALM)
        return; /* curious or alarmed: stop and look */
    if (s_cat.pausing) {
        if (--s_cat.pause_left <= 0) {
            s_cat.pausing = false;
            if ((esp_random() % 100) < CAT_FLIP_PCT)
                s_cat.dir = -s_cat.dir;
        }
        return;
    }
    if ((s_home.tick % CAT_STEP_TICKS) != 0)
        return;
    s_cat.x += s_cat.dir * CAT_STEP_PX;
    if (s_cat.x >= content_w() - cat_w) {
        s_cat.x = content_w() - cat_w;
        s_cat.dir = -1;
    } else if (s_cat.x <= 0) {
        s_cat.x = 0;
        s_cat.dir = 1;
    }
    if ((esp_random() % 100) < CAT_PAUSE_PCT) {
        s_cat.pausing = true;
        s_cat.pause_left = CAT_PAUSE_MIN + (int)(esp_random() % (CAT_PAUSE_MAX - CAT_PAUSE_MIN));
    }
}

/* The navigation rail, on every screen. `hl` = highlighted item. */
static void draw_popup(void);
static void tour_draw(void);
static void tour_start(void);

static void draw_bar(int hl)
{
    uint8_t sc = bar_scale();
    int x = rail_x(), w = rail_w(), h = DISPLAY_H / BAR_N;
    for (int i = 0; i < BAR_N; i++) {
        int y = i * h, bh = (i == BAR_N - 1) ? DISPLAY_H - y : h;
        bool alert_btn = s_bar_target[i] == SCR_ALERT, hot = alert_btn && s_seen.serious;
        uint16_t hot_bg = s_seen.high ? COLOR_RED : COLOR_AMBER; /* high, or only medium */
        uint16_t bg = hot ? hot_bg : COLOR_DKGRAY;
        if (i == hl)
            bg = hot ? hot_bg : COLOR_BLUE; /* the white frame shows the highlight */
        display_fill_rect(x, y, w, bh, bg);
        display_hline(x, y, w, COLOR_BLACK);
        if (i == hl) { /* a white frame: visible on blue and on the alert's red alike */
            display_fill_rect(x + 1, y + 2, w - 2, 2, COLOR_WHITE);
            display_fill_rect(x + 1, y + bh - 3, w - 2, 2, COLOR_WHITE);
            display_fill_rect(x + 1, y + 2, 2, bh - 4, COLOR_WHITE);
            display_fill_rect(x + w - 3, y + 2, 2, bh - 4, COLOR_WHITE);
        }
        const sprite_t *icon = s_bar_icons[i]; /* the bell's colour says there's an alert; no count */
        display_blit_sprite(icon, x + (w - icon->width * sc) / 2, y + (bh - icon->height * sc) / 2, sc);
    }
    draw_popup();
}

/* The popup, if one is showing. Called at the end of draw_bar(). */
static void draw_popup(void)
{
    tour_draw(); /* the tour's panel, if it's running; a popup goes over it */
    if (esp_timer_get_time() >= s_popup_until)
        return;
    int cw = content_w(), tw = FONT_CELL_W * 2 * (int)strlen(s_popup[0]);
    if (SMALL_SCREEN) { /* both lines at 2x, wrapped */
        int w = cw - 8, cols = (w - 16) / (FONT_CELL_W * 2), lh = (FONT_CELL_H + 1) * 2;
        int tl = wrapped_lines(s_popup[0], cols), ll = wrapped_lines(s_popup[1], cols);
        int max = (content_h() - 12) / lh;
        if (tl + ll > max)
            ll = max - tl;
        int h = (tl + ll) * lh + 10, x = 4, y = content_y0() + (content_h() - h) / 2;
        display_fill_rect(x - 2, y - 2, w + 4, h + 4, COLOR_WHITE);
        display_fill_rect(x, y, w, h, COLOR_NAVY);
        int ny = draw_wrapped_on(x + 8, y + 5, s_popup[0], cols, tl, COLOR_WHITE, COLOR_NAVY, 2);
        draw_wrapped_on(x + 8, ny, s_popup[1], cols, ll, COLOR_LAVENDER, COLOR_NAVY, 2);
        return;
    }
    int lw = FONT_CELL_W * (int)strlen(s_popup[1]);
    int w = (tw > lw ? tw : lw) + 16, h = FONT_CELL_H * 3 + 18;
    if (w > cw - 8)
        w = cw - 8;
    int x = (cw - w) / 2, y = content_y0() + (content_h() - h) / 2;
    display_fill_rect(x - 2, y - 2, w + 4, h + 4, COLOR_WHITE);
    display_fill_rect(x, y, w, h, COLOR_NAVY);
    display_blit_text(x + (w - tw) / 2, y + 6, s_popup[0], COLOR_WHITE, COLOR_NAVY, 2);
    display_blit_text(x + (w - lw) / 2, y + 6 + FONT_CELL_H * 2 + 6, s_popup[1], COLOR_LAVENDER, COLOR_NAVY, 1);
}

/* Index of the rail item under a touch, or -1 if the touch is left of the rail. */
static int bar_hit(const input_event_t *ev)
{
    if (!ev->touch || ev->x < rail_x() - 4)
        return -1;
    int i = ev->y / (DISPLAY_H / BAR_N);
    return i >= BAR_N ? BAR_N - 1 : (i < 0 ? 0 : i);
}

/* Bar item that represents a screen. */
static int bar_index(screen_id_t scr)
{
    for (int i = 0; i < BAR_N; i++)
        if (i != BAR_FEED && s_bar_target[i] == scr)
            return i;
    return -1; /* HOME: not on the rail */
}

static void feed(void);

/* Open a rail item. ALERT with nothing alerting says so instead; FEED
 * drops food (going HOME first if need be). */
static void open_bar_item(int i)
{
    if (i == BAR_FEED) {
        screen_switch(SCR_HOME);
        feed();
        return;
    }
    if (s_bar_target[i] == SCR_ALERT && !s_seen.serious && s_current != SCR_ALERT) {
        popup("No alerts right now", s_seen.tags ? "Trackers nearby are listed in SNIFF." : "All quiet.");
        return;
    }
    screen_switch(s_bar_target[i]);
}

/* Petted: a heart beside the character's head, on whichever side has room,
 * floating up. (cx, cy, cw, ch) is the character's box. */
static void draw_heart(int cx, int cy, int cw, int ch, int sc, int y0)
{
    if (s_home.heart_left <= 0)
        return;
    int hsc = sc + 1, hw = HEART_W * hsc, hh = HEART_H * hsc, gap = 4;
    int hx = cx + cw + gap;
    if (hx + hw > content_w())
        hx = cx - gap - hw;
    if (hx < 0)
        hx = 0;
    int hy = cy + ch / 4 - hh / 2 - (CAT_HEART_TICKS - s_home.heart_left) / 2;
    if (hy < y0)
        hy = y0;
    display_blit_sprite(&heart_sprite, hx, hy, (uint8_t)hsc);
    s_home.heart_left--;
}

/* '?' or '!' above the character's head ('!' blinks). `boxed` puts it in a
 * white speech bubble, for scenes without one flat background colour. */
static void draw_mood_mark(int cx, int cy, int cw, int sc, int y0, uint16_t bg, bool boxed)
{
    if (s_seen.mood == MOOD_CALM)
        return;
    if (s_seen.mood == MOOD_ALARMED && !((s_home.tick / 4) & 1))
        return;
    uint8_t msc = (uint8_t)(sc + 1);
    const char *mark = s_seen.mood == MOOD_ALARMED ? "!" : "?";
    uint16_t col = s_seen.mood == MOOD_ALARMED ? COLOR_RED : COLOR_YELLOW;
    int tw = FONT_CELL_W * msc, th = FONT_CELL_H * msc;
    int mx = cx + cw / 2 - tw / 2;
    int my = cy - th - 2;
    if (boxed) {
        my -= 2;
        if (my < y0 + 3) { /* no room above (near the surface): beside it instead */
            my = cy + 3;
            mx = cx + cw + 6;
            if (mx + tw + 3 > content_w())
                mx = cx - tw - 6;
        }
        if (mx < 3)
            mx = 3;
        if (mx + tw + 3 > content_w())
            mx = content_w() - tw - 3;
    } else if (my < y0) {
        my = y0;
    }
    if (boxed) {
        if (s_seen.mood == MOOD_CURIOUS)
            col = COLOR_AMBER; /* yellow is unreadable on white */
        bg = COLOR_WHITE;
        display_fill_rect(mx - 3, my - 3, tw + 5, th + 4, bg);
    }
    display_blit_text(mx, my, mark, col, bg, msc);
}

/* The cat: night sky + stars, fish stall toward the right; the cat walks in
 * front along the ground. */
/* Treats for the cat: a fish and a donut that drop onto the street. The
 * cat trots to the nearest one, stops over it, munches (bobbing; the treat
 * gets smaller) and gets a heart. Not while alarmed. */
#define TREAT_MAX         3
#define TREAT_MUNCH_TICKS 12
static struct {
    bool alive, landed;
    int x, y;
} s_treat[TREAT_MAX];
static bool s_treats_pending;
static int s_cat_munch_left, s_cat_munch_treat = -1;

/* Walk to the nearest landed treat and eat it. False if there's none (or
 * the cat is too alarmed to care). */
static bool cat_chase(int cw)
{
    if (s_seen.mood == MOOD_ALARMED) {
        s_cat_munch_left = 0;
        s_cat_munch_treat = -1;
        return false;
    }
    if (s_cat_munch_left > 0) {
        if (--s_cat_munch_left == 0) {
            s_treat[s_cat_munch_treat].alive = false;
            s_cat_munch_treat = -1;
            s_home.heart_left = CAT_HEART_TICKS;
        }
        return true;
    }
    int mid = s_cat.x + cw / 2, best = -1, best_d = 0;
    for (int i = 0; i < TREAT_MAX; i++) {
        if (!s_treat[i].alive || !s_treat[i].landed)
            continue;
        int d = s_treat[i].x > mid ? s_treat[i].x - mid : mid - s_treat[i].x;
        if (best < 0 || d < best_d) {
            best = i;
            best_d = d;
        }
    }
    if (best < 0)
        return false;
    if (best_d <= cw / 6) { /* over it: munch */
        s_cat_munch_left = TREAT_MUNCH_TICKS;
        s_cat_munch_treat = best;
        return true;
    }
    s_cat.pausing = false;
    if ((s_home.tick % CAT_STEP_TICKS) == 0) {
        s_cat.dir = s_treat[best].x > mid ? 1 : -1;
        s_cat.x += s_cat.dir * CAT_STEP_PX;
        if (s_cat.x < 0)
            s_cat.x = 0;
        if (s_cat.x > content_w() - cw)
            s_cat.x = content_w() - cw;
    }
    return true;
}

static void cat_scene(int y0, int bottom)
{
    int area_h = bottom - y0;
    int sc = cat_scale(area_h);
    int cw = CUTE_CAT_W * sc, ch = CUTE_CAT_H * sc;
    if (!cat_chase(cw))
        cat_walk(cw);

    display_fill_rect(0, y0, content_w(), area_h + 1, COLOR_NIGHT);
    for (size_t i = 0; i < sizeof(s_stars) / sizeof(s_stars[0]); i++)
        display_pixel(s_stars[i].x * content_w() / 1000, y0 + s_stars[i].y * area_h / 1000, COLOR_WHITE);
    int st_w = FISH_STALL_W * sc, st_h = FISH_STALL_H * sc;
    display_blit_sprite(&fish_stall_sprite, content_w() - st_w - content_w() / 10, bottom - st_h, (uint8_t)sc);

    /* Treats: dropped in from above, they fall to the street and lie there. */
    if (s_treats_pending) {
        s_treats_pending = false;
        for (int i = 0; i < TREAT_MAX; i++) {
            s_treat[i].alive = true;
            s_treat[i].landed = false;
            s_treat[i].x = content_w() * (15 + (int)(esp_random() % 70)) / 100;
            s_treat[i].y = y0 - i * 12 * sc; /* one after another */
        }
    }
    for (int i = 0; i < TREAT_MAX; i++) { /* falling: a fish, a donut, a fish (drawn after the cat) */
        if (!s_treat[i].alive || s_treat[i].landed)
            continue;
        int th = ((i & 1) ? &treat_donut_sprite : &treat_fish_sprite)->height * sc;
        s_treat[i].y += 2 * sc;
        if (s_treat[i].y >= bottom - th) {
            s_treat[i].y = bottom - th;
            s_treat[i].landed = true;
        }
    }

    int cx = s_cat.x, cy = bottom - ch;
    switch (s_seen.mood) {
    case MOOD_CALM: /* walking hop, a slow breathing bob when paused, nom nom when munching */
        if (s_cat_munch_left > 0)
            cy -= ((s_home.tick / 2) & 1) ? 0 : 3;
        else
            cy -= s_cat.pausing ? (int)((s_home.tick / 5) & 1) : (((s_home.tick / CAT_STEP_TICKS) & 1) ? 2 : 0);
        break;
    case MOOD_CURIOUS: /* standing tall */
        cy -= 2;
        break;
    case MOOD_ALARMED: /* trembling */
        cx += (s_home.tick & 1) ? 1 : -1;
        break;
    }
    display_blit_sprite(&cute_cat_sprite, cx, cy, (uint8_t)sc);

    /* The treats, in front of the cat. Half-way through a munch the one
     * being eaten is down to crumbs. */
    for (int i = 0; i < TREAT_MAX; i++) {
        if (!s_treat[i].alive || s_treat[i].y < y0)
            continue;
        const sprite_t *spr = (i & 1) ? &treat_donut_sprite : &treat_fish_sprite;
        int tw = spr->width * sc, th = spr->height * sc, tx = s_treat[i].x - tw / 2;
        if (i == s_cat_munch_treat && s_cat_munch_left <= TREAT_MUNCH_TICKS / 2) {
            uint16_t c = (i & 1) ? COLOR_HOT_PINK : 0xFC65; /* the donut's icing, the fish's orange */
            display_fill_rect(tx + tw / 4, s_treat[i].y + th - 2 * sc, sc, sc, c);
            display_fill_rect(tx + tw / 2, s_treat[i].y + th - sc, sc, sc, c);
            display_fill_rect(tx + 3 * tw / 4, s_treat[i].y + th - 2 * sc, sc, sc, c);
        } else {
            display_blit_sprite(spr, tx, s_treat[i].y, (uint8_t)sc);
        }
    }
    draw_heart(cx, cy, cw, ch, sc, y0);
    draw_mood_mark(cx, cy, cw, sc, y0, COLOR_NIGHT, false);
}

/* ---- the fish in its bowl ----
 * Water with a lighter surface, sand, swaying weed and rising bubbles. The
 * fish swims anywhere in the water; everything moves in whole sprite pixels
 * (`sc` screen pixels) so it stays on the pixel grid.
 *   calm     swims around, sometimes hovering or turning
 *   curious  stops and hovers, '?'
 *   alarmed  darts back and forth, '!'; the lantern in the sand lights up
 *            red and pulses */

#define COLOR_WATER      0x2B77
#define COLOR_WATER_TOP  0x5D1C
#define COLOR_WATER_DEEP 0x1A52
#define COLOR_SAND       0xE610
#define COLOR_SAND_DARK  0xBCAB
#define COLOR_BUBBLE     0xBF1F
#define COLOR_WEED       0x2C47
#define COLOR_WEED_DARK  0x128A

#define FISH_TURN_PCT    2  /* chance per tick to turn around mid-water */
#define FISH_HOVER_PCT   2  /* chance per tick to stop and hover */
#define FISH_HOVER_MIN   8  /* 0.8 s */
#define FISH_HOVER_MAX   25 /* 2.5 s */
#define FISH_DART_FACTOR 3  /* alarmed: this many times faster */

static struct {
    bool placed;
    int x, y, dir;
    int target_y;
    int hover_left;
} s_fish = {.dir = 1};

/* Fish food: flakes that fall in at the surface, drift down and settle on
 * the sand; the fish chases the nearest one it can reach and eats it. */
#define FOOD_MAX      8
#define FOOD_REST_MAX 100    /* ticks a flake lies on the sand before it's gone (10 s) */
#define COLOR_FOOD    0xFC40 /* bright orange */
#define COLOR_FOOD_LT 0xFE60 /* golden */
#define COLOR_FOOD_HI 0xFFF0 /* highlight */
static struct {
    bool alive;
    bool held; /* being nibbled: stops sinking, shrinks */
    int x, y;
    uint16_t rest; /* ticks on the sand */
} s_food[FOOD_MAX];

/* Eating takes a moment: the fish stops nose to the flake, bobs and
 * nibbles it smaller, little bubbles rise, then it's gone with a heart. */
#define MUNCH_TICKS 10 /* 1 s */
static int s_munch_left, s_munch_food = -1;
static bool s_food_pending; /* feed() asked; the scene drops it (it knows the geometry) */

static void feed(void)
{
    if (settings_get()->character == CHARACTER_FISH)
        s_food_pending = true;
    else
        s_treats_pending = true; /* the cat gets fish treats */
}

/* The fish's mouth, in fish.json: near the right edge, or the left when flipped. */
static void fish_mouth(int sc, int *mx, int *my)
{
    *mx = s_fish.x + (s_fish.dir > 0 ? 29 : FISH_W - 1 - 29) * sc;
    *my = s_fish.y + 12 * sc;
}

/* Swim towards the nearest flake the mouth can reach and eat it. False if
 * there's nothing to chase (or the fish is too alarmed to care). */
static bool fish_chase(int sc, int fw, int y_min, int y_max)
{
    if (s_seen.mood == MOOD_ALARMED) { /* too frightened to eat: drop it */
        if (s_munch_food >= 0)
            s_food[s_munch_food].held = false;
        s_munch_left = 0;
        s_munch_food = -1;
        return false;
    }
    if (s_munch_left > 0) { /* nibbling: stay put */
        if (--s_munch_left == 0) {
            s_food[s_munch_food].alive = s_food[s_munch_food].held = false;
            s_munch_food = -1;
            s_home.heart_left = CAT_HEART_TICKS;
        }
        return true;
    }
    int mx, my, best = -1, best_d = 0;
    fish_mouth(sc, &mx, &my);
    for (int i = 0; i < FOOD_MAX; i++) {
        if (!s_food[i].alive || s_food[i].y - 12 * sc > y_max) /* lying deeper than it can reach */
            continue;
        int d = (s_food[i].x > mx ? s_food[i].x - mx : mx - s_food[i].x) +
                (s_food[i].y > my ? s_food[i].y - my : my - s_food[i].y);
        if (best < 0 || d < best_d) {
            best = i;
            best_d = d;
        }
    }
    if (best < 0)
        return false;
    int fx = s_food[best].x + sc, fy = s_food[best].y + sc; /* its middle */
    if (best_d <= 3 * sc) {                                 /* reached it: start nibbling */
        s_munch_left = MUNCH_TICKS;
        s_munch_food = best;
        s_food[best].held = true;
        return true;
    }
    /* Turn only when the food is behind the fish's middle: going by the
     * mouth, each turn moved the mouth past the food and it flip-flopped. */
    int mid = s_fish.x + fw / 2;
    if ((fx < mid - 2 * sc && s_fish.dir > 0) || (fx > mid + 2 * sc && s_fish.dir < 0))
        s_fish.dir = -s_fish.dir;
    fish_mouth(sc, &mx, &my);
    /* Normal swimming pace, easing in when close (every other tick). */
    int dx = fx - mx, adx = dx < 0 ? -dx : dx;
    if (adx > 6 * sc || (adx > sc && (s_home.tick & 1)))
        s_fish.x += dx > 0 ? sc : -sc;
    if (s_fish.x < 0)
        s_fish.x = 0;
    if (s_fish.x > content_w() - fw)
        s_fish.x = content_w() - fw;
    if ((s_home.tick & 1) == 0) {
        int want_y = fy - 12 * sc;
        if (s_fish.y < want_y - sc && s_fish.y + sc <= y_max)
            s_fish.y += sc;
        else if (s_fish.y > want_y + sc && s_fish.y - sc >= y_min)
            s_fish.y -= sc;
    }
    s_fish.hover_left = 0;
    return true;
}

/* 32x22 fish: 3x on the S3 (66 of 136 px high), 2x on the v1.1. */
static int fish_scale(int area_h)
{
    int s = area_h / (FISH_H * 2);
    return s > 3 ? 3 : (s < 1 ? 1 : s);
}

/* Bubbles: column (per mille of the width), rise speed (px per tick), phase. */
static const struct {
    uint16_t x;
    uint8_t speed, size;
    uint16_t phase;
} s_bubbles[] = {
    {70, 2, 2, 0}, {210, 1, 1, 40}, {390, 2, 1, 95}, {560, 1, 2, 20}, {730, 2, 1, 130}, {900, 1, 1, 70},
};

/* Weed stalks: column (per mille), height in segments. */
static const struct {
    uint16_t x;
    uint8_t segs;
} s_weeds[] = {{360, 5}, {410, 3}, {820, 6}, {870, 4}}; /* clear of the lantern on the left */

static void fish_swim(int sc, int fw, int y_min, int y_max)
{
    if (!s_fish.placed) {
        s_fish.placed = true;
        s_fish.x = (content_w() - fw) / 2;
        s_fish.y = s_fish.target_y = (y_min + y_max) / 2;
    }
    if (fish_chase(sc, fw, y_min, y_max))
        return; /* dinner first */
    if (s_seen.mood == MOOD_CURIOUS)
        return; /* stops and looks */
    bool alarmed = s_seen.mood == MOOD_ALARMED;
    if (!alarmed && s_fish.hover_left > 0) {
        s_fish.hover_left--;
        return;
    }
    s_fish.x += s_fish.dir * sc * (alarmed ? FISH_DART_FACTOR : 1);
    if (s_fish.x >= content_w() - fw) {
        s_fish.x = content_w() - fw;
        s_fish.dir = -1;
    } else if (s_fish.x <= 0) {
        s_fish.x = 0;
        s_fish.dir = 1;
    } else if (!alarmed && (esp_random() % 100) < FISH_TURN_PCT) {
        s_fish.dir = -s_fish.dir;
    }
    /* Drift toward a depth; pick a new one on arrival. */
    if ((s_home.tick & 1) == 0 || alarmed) {
        if (s_fish.y < s_fish.target_y - sc)
            s_fish.y += sc;
        else if (s_fish.y > s_fish.target_y + sc)
            s_fish.y -= sc;
        else
            s_fish.target_y = y_min + (int)(esp_random() % (uint32_t)(y_max - y_min + 1));
    }
    if (!alarmed && (esp_random() % 100) < FISH_HOVER_PCT)
        s_fish.hover_left = FISH_HOVER_MIN + (int)(esp_random() % (FISH_HOVER_MAX - FISH_HOVER_MIN));
}

static void fish_scene(int y0, int bottom)
{
    int area_h = bottom - y0;
    int sc = fish_scale(area_h);
    int fw = FISH_W * sc, fh = FISH_H * sc;
    int top_h = 2 * sc, sand_h = 4 * sc;
    int sand_y = bottom + 1 - sand_h;
    uint32_t t = s_home.tick;

    /* Water: lighter at the surface, darker near the bottom. */
    display_fill_rect(0, y0, content_w(), area_h + 1, COLOR_WATER);
    display_fill_rect(0, y0, content_w(), top_h, COLOR_WATER_TOP);
    for (int x = -(int)((t / 3) % 8) * sc; x < content_w(); x += 8 * sc) /* ripples drifting left */
        display_fill_rect(x, y0 + top_h, 4 * sc, sc, COLOR_WATER_TOP);
    display_fill_rect(0, sand_y - 6 * sc, content_w(), 6 * sc, COLOR_WATER_DEEP);

    /* Sand with a few pebbles. */
    display_fill_rect(0, sand_y, content_w(), sand_h, COLOR_SAND);
    for (int x = 3 * sc; x < content_w(); x += 11 * sc)
        display_fill_rect(x, sand_y + ((x / sc) % 3) * sc + sc, 2 * sc, sc, COLOR_SAND_DARK);

    /* Weed: stacked blocks, alternate ones swaying. */
    for (size_t i = 0; i < sizeof(s_weeds) / sizeof(s_weeds[0]); i++) {
        int wx = s_weeds[i].x * content_w() / 1000;
        for (int k = 0; k < s_weeds[i].segs; k++) {
            int sway = ((k + (int)i + (int)(t / 8)) & 1) ? sc : 0;
            display_fill_rect(wx + sway, sand_y - (k + 1) * 2 * sc, 2 * sc, 2 * sc,
                              (k & 1) ? COLOR_WEED : COLOR_WEED_DARK);
        }
    }

    /* Bubbles: hollow squares rising from the sand, wobbling sideways. */
    int rise = sand_y - (y0 + top_h);
    for (size_t i = 0; i < sizeof(s_bubbles) / sizeof(s_bubbles[0]); i++) {
        int bs = (s_bubbles[i].size + 1) * sc;
        int by = sand_y - bs - (int)((t * s_bubbles[i].speed + s_bubbles[i].phase) % (uint32_t)(rise - bs));
        int bx = s_bubbles[i].x * content_w() / 1000 + (((t / 5 + i) & 1) ? sc : 0);
        display_fill_rect(bx, by, bs, sc, COLOR_BUBBLE);
        display_fill_rect(bx, by + bs - sc, bs, sc, COLOR_BUBBLE);
        display_fill_rect(bx, by, sc, bs, COLOR_BUBBLE);
        display_fill_rect(bx + bs - sc, by, sc, bs, COLOR_BUBBLE);
    }

    /* A lantern standing in the sand, weed wrapped round it: dark
     * until something alerts, then red, with a glow that swells and fades. */
    int lsc = sc + 1; /* a size up from the fish: S3 56 x 72 px */
    int lw = LANTERN_W * lsc, lh = LANTERN_H * lsc;
    int lx = content_w() * 3 / 100;
    int ly = sand_y - lh + 3 * lsc; /* the foot is buried */
    int frame = 0;                  /* off */
    /* It shows what's around for as long as it's around (the fish only
     * startles for a while): red while anything high is, else amber while
     * anything medium is. */
    bool lantern_red = s_seen.high || s_seen.mood == MOOD_ALARMED;
    bool lantern_amber = !lantern_red && s_seen.serious > s_seen.high;
    /* Only the glass lights: red flashes fully on and off, amber stays on.
     * Frames: 0 off, 1 dim red (unused), 2 bright red, 3 amber. */
    if (lantern_red)
        frame = (t % 12) < 6 ? 2 : 0;
    else if (lantern_amber)
        frame = 3;
    display_blit_sprite(&lantern_anim.frames[frame], lx, ly, (uint8_t)lsc);
    display_fill_rect(lx, sand_y + sc, lw, bottom + 1 - (sand_y + sc), COLOR_SAND); /* sand over its foot */

    /* Food: a pinch falls in, staggered across the middle of the bowl. */
    if (s_food_pending) {
        s_food_pending = false;
        for (int i = 0; i < FOOD_MAX; i++) {
            s_food[i].alive = true;
            s_food[i].rest = 0;
            s_food[i].x = (content_w() * (25 + (int)(esp_random() % 50)) / 100) / sc * sc;
            s_food[i].y = y0 + top_h - i * 4 * sc; /* above the water: they enter one by one */
        }
    }
    for (int i = 0; i < FOOD_MAX; i++) {
        if (!s_food[i].alive)
            continue;
        if (s_food[i].held) {
            /* being eaten: stays where it is */
        } else if (s_food[i].y < sand_y - 2 * sc) { /* sinking, with a little sideways drift */
            if ((t & 1) == 0)
                s_food[i].y += sc;
            if ((esp_random() % 8) == 0)
                s_food[i].x += (esp_random() & 1) ? sc : -sc;
        } else if (++s_food[i].rest > FOOD_REST_MAX) {
            s_food[i].alive = false;
            continue;
        }
    }

    fish_swim(sc, fw, y0 + top_h + 2 * sc, sand_y - fh - sc);

    int fx = s_fish.x, fy = s_fish.y;
    bool munching = s_munch_left > 0;
    bool still = munching || s_seen.mood == MOOD_CURIOUS || (s_seen.mood == MOOD_CALM && s_fish.hover_left > 0);
    if (munching)
        fy += ((t / 2) & 1) ? sc : 0; /* nom nom */
    else if (still)
        fy += ((t / 5) & 1) ? sc : 0; /* hovering bob */
    /* Tail beat: slow when hovering, fast when darting. */
    uint32_t beat = s_seen.mood == MOOD_ALARMED ? t : (still ? t / 6 : t / 3);
    display_blit_sprite_flip(&fish_anim.frames[beat % fish_anim.count], fx, fy, (uint8_t)sc, s_fish.dir < 0);

    /* The flakes, in front of the fish (not until they're in the water):
     * 2x2 sprite pixels with a lit corner, nibbled down 2x2, 2x1, 1x1. */
    for (int i = 0; i < FOOD_MAX; i++) {
        if (!s_food[i].alive || s_food[i].y < y0 + top_h)
            continue;
        bool held = s_food[i].held;
        int h = held && s_munch_left <= MUNCH_TICKS * 2 / 3 ? sc : 2 * sc;
        int w = held && s_munch_left <= MUNCH_TICKS / 3 ? sc : 2 * sc;
        display_fill_rect(s_food[i].x, s_food[i].y + 2 * sc - h, w, h, (i & 1) ? COLOR_FOOD : COLOR_FOOD_LT);
        display_fill_rect(s_food[i].x, s_food[i].y + 2 * sc - h, sc, sc, COLOR_FOOD_HI);
    }
    if (munching) { /* little bubbles rising from the mouth */
        int mx, my, up = (MUNCH_TICKS - s_munch_left) * sc;
        fish_mouth(sc, &mx, &my);
        int side = s_fish.dir > 0 ? sc : -2 * sc;
        display_fill_rect(mx + side, my - 2 * sc - up, sc, sc, COLOR_BUBBLE);
        if (s_munch_left < MUNCH_TICKS - 3)
            display_fill_rect(mx + side + (s_fish.dir > 0 ? sc : -sc), my - 4 * sc - up + 3 * sc, sc, sc, COLOR_BUBBLE);
    }
    draw_heart(fx, fy, fw, fh, sc, y0);
    draw_mood_mark(fx, fy, fw, sc, y0, COLOR_WATER, true);
}

static void home_tick(void)
{
    s_home.tick++;
    int y0 = content_y0(), bottom = DISPLAY_H - 1;
    if (settings_get()->character == CHARACTER_FISH)
        fish_scene(y0, bottom);
    else
        cat_scene(y0, bottom);

    /* "all quiet, 1 tag, 4 Apple": trackers and Apple Find My devices
     * nearby, for context; they don't raise an alert by being there. */
    static const char *const mood_text[] = {"all quiet", "new nearby", "ALERT"};
    char status[48], tags[16] = "", apple[16] = "";
    if (s_seen.tags)
        snprintf(tags, sizeof(tags), ", %u tag%s", s_seen.tags, s_seen.tags == 1 ? "" : "s");
    if (s_seen.apple)
        snprintf(apple, sizeof(apple), ", %u Apple", s_seen.apple);
    /* Whole pieces or nothing: drop the Apple count, then the tag count,
     * rather than let the status bar cut "7 tags" down to "7". */
    int room = status_cols();
    snprintf(status, sizeof(status), "%s%s%s", mood_text[s_seen.mood], tags, apple);
    if ((int)strlen(status) > room)
        snprintf(status, sizeof(status), "%s%s", mood_text[s_seen.mood], tags);
    if ((int)strlen(status) > room)
        snprintf(status, sizeof(status), "%s", mood_text[s_seen.mood]);
    if (radios_off())
        snprintf(status, sizeof(status), "radios off");
    else if (radio_off_note() && s_seen.mood == MOOD_CALM) /* quiet: say which radio isn't listening */
        snprintf(status, sizeof(status), "%s off", settings_get()->radios == RADIOS_WIFI ? "BT" : "Wi-Fi");
    if ((int32_t)(s_home_hint_until - now_ms32()) > 0) { /* what the buttons do from here */
        static const char *const names[BAR_N] = {"SNIFF", "ALERT", "SETTINGS", "feed"};
        if (s_bar_sel < 0)
            snprintf(status, sizeof(status), "tap: pick a screen");
        else if (s_bar_target[s_bar_sel] == SCR_ALERT && !s_seen.serious)
            snprintf(status, sizeof(status), "no alerts right now");
        else
            snprintf(status, sizeof(status), "hold top: %s", names[s_bar_sel]);
        draw_status(status, COLOR_BLUE);
    } else {
        draw_status(status, s_seen.mood == MOOD_ALARMED ? COLOR_RED : COLOR_DKGRAY);
    }
    draw_bar(s_bar_sel);
    display_flush();
}

static void home_input(const input_event_t *ev)
{
    /* A tap on the scene pets the character; bar taps are handled globally
     * in handle_input(). */
    if (ev->touch) {
        if (is_tap(ev))
            s_home.heart_left = CAT_HEART_TICKS;
        return;
    }
    if (ev->evt == BTN_EVT_LONG && ev->id == BTN_UP) { /* open the highlighted icon */
        if (s_bar_sel >= 0)
            open_bar_item(s_bar_sel);
        return;
    }
    if (!is_tap(ev))
        return;
    /* Highlight down (bottom) / up (top) the rail, wrapping; from nothing,
     * down starts at the top and up at the bottom. */
    if (ev->id == BTN_DOWN)
        s_bar_sel = (s_bar_sel + 1) % BAR_N;
    else
        s_bar_sel = s_bar_sel <= 0 ? BAR_N - 1 : s_bar_sel - 1;
    s_home_hint_until = now_ms32() + HOME_HINT_MS;
}

/* ---------- ALERT / SNIFF lists ----------
 *   ALERT  behaviour alerts (red, pinned), then matches by severity then
 *          RSSI; mine last. Big text: severity bar, icon, label, RSSI, age.
 *   SNIFF  every device, matches first, then by RSSI. Small text: radio,
 *          name/SSID/MAC, RSSI, age, match. For checking signatures in the
 *          field. A mode row pinned at the top changes the order within
 *          each group (weakest first, A-Z, Z-A) or shows one radio only
 *          (list_order.h). Back to strongest first at power-on. SNIFF opens
 *          with the mode row selected. Divider lines ("MATCHED (3)",
 *          "OTHERS (25)", "IGNORED (2)") head each section; the cursor skips
 *          them (s_list_sel is always a row index, or the mode row).
 */

#define ROWS_MAX (BLE_SCAN_MAX_RESULTS + WIFI_SCAN_MAX_RESULTS + ALERTS_MAX + BEH_NEWS_MAX)

typedef struct {
    char radio; /* 'W' or 'B' ('!' for behaviour alerts) */
    uint16_t cat;
    uint8_t conf; /* sig_confidence_t */
    int8_t rssi;
    uint32_t age_ms;
    char id[WIFI_SSID_LEN]; /* SSID / BLE name / last 4 MAC bytes; alert text for alerts */
    bool alert;             /* behaviour alert that counts (red, pinned to the top) */
    bool twin, strong;      /* a network-name row: an evil twin (in ALERT if it counts) or Wi-Fi news (SNIFF) */
    bool deauth;            /* ... a deauth flood (twin is set too); `addr` is its BSSID */
    char ssid[33];          /* twin: the network name ("" for a deauth flood nothing has named) */
    bool has_addr;          /* `addr` valid (BLE address or Wi-Fi BSSID): can be ignored */
    bool mine;              /* ignored by the user: grey bar, sorted last */
    bool unnamed;           /* id is a bare address or <hidden>: sorted after names */
    uint8_t addr[6];        /* NimBLE order */
} row_t;

static row_t s_rows[ROWS_MAX];
static size_t s_rows_n; /* rows from the last tick, for input handling */
static int s_rows_y0;   /* y of the first device row (below SNIFF's mode row) */

/* What list_tick() drew, for touch: each visible line's top and bottom,
 * and its row (-1 for a divider). */
#define LINES_MAX (ROWS_MAX + LIST_SEC_COUNT)
static struct {
    int y0, y1, row;
} s_hit[LINES_MAX];
static int s_hit_n;

/* Coming back from DETAIL: select the row it was opened from, if it's
 * still listed (rows move as signals change), else the same position. */
static struct {
    bool pending;
    bool twin, alert;
    uint8_t addr[6];
    char ssid[33];
} s_reselect;

/* SNIFF's sort / filter mode. In RAM only: power-on is always strongest first. */
static sniff_mode_t s_sniff_mode = SNIFF_STRONGEST;
/* s_list_sel on SNIFF's mode row. */
#define SEL_MODE_ROW (-1)

/* Higher sorts first: behaviour alerts, then matches by severity, then
 * (SNIFF) unmatched devices; ignored ones last. Within a group the order
 * is by signal, or whatever SNIFF's mode says. */
static int row_group(const row_t *r)
{
    if (r->alert)
        return 1000;
    int g = 0; /* unmatched */
    if (r->twin)
        g = 25; /* above info matches, below warn and alert ones */
    else if (r->cat != SIG_CAT_NONE)
        g = 20 + sig_severities[r->cat] * 10;
    return r->mine ? g - 100 : g;
}

static void row_key(const row_t *r, list_key_t *k)
{
    k->group = row_group(r);
    k->rssi = (r->alert || r->twin) ? 0 : r->rssi;
    k->name = r->twin && r->ssid[0] ? r->ssid : r->cat != SIG_CAT_NONE ? sig_labels[r->cat] : r->id;
    k->unnamed = r->unnamed && r->cat == SIG_CAT_NONE;
    k->wifi = r->radio == 'W' || r->twin;
    k->bt = r->radio == 'B';
}

static size_t collect_rows(bool sniff)
{
    uint32_t now = now_ms32();
    size_t an = behaviour_alerts(s_alerts, ALERTS_MAX, now);
    size_t bn = ble_scan_get_results(s_ble, BLE_SCAN_MAX_RESULTS);
    size_t wn = wifi_scan_get_results(s_wifi, WIFI_SCAN_MAX_RESULTS);
    size_t n = 0;

    /* ALERT: the behaviour alerts that count. SNIFF: every evil twin and
     * deauth flood (network-name rows). */
    for (size_t i = 0; i < an; i++) {
        bool deauth = s_alerts[i].kind == BEH_ALERT_DEAUTH;
        bool twin = s_alerts[i].kind == BEH_ALERT_EVIL_TWIN || deauth, counts = alert_counts(&s_alerts[i]);
        if (sniff ? !twin : !counts)
            continue;
        row_t *r = &s_rows[n++];
        memset(r, 0, sizeof(*r));
        r->alert = counts && !sniff;
        if (twin) {
            r->twin = true;
            r->deauth = deauth;
            r->strong = deauth ? counts : s_alerts[i].strong;
            r->mine = deauth ? !counts : settings_ssid_ignored(s_alerts[i].ssid);
            snprintf(r->ssid, sizeof(r->ssid), "%s", s_alerts[i].ssid);
        }
        r->radio = '!';
        r->cat = s_alerts[i].kind == BEH_ALERT_FOLLOWING ? s_alerts[i].cat : SIG_CAT_NONE;
        r->rssi = s_alerts[i].rssi;
        fmt_alert(&s_alerts[i], r->id, sizeof(r->id));
        if (s_alerts[i].kind == BEH_ALERT_FOLLOWING || deauth) {
            r->has_addr = true;
            memcpy(r->addr, s_alerts[i].addr, 6);
        }
    }
    /* SNIFF: Wi-Fi news, one row per network name (a twin row covers it). */
    beh_news_t news[BEH_NEWS_MAX];
    size_t nn = sniff ? behaviour_wifi_news(news, BEH_NEWS_MAX, now) : 0;
    for (size_t i = 0; i < nn && n < ROWS_MAX; i++) {
        bool dup = false;
        for (size_t k = 0; k < n && !dup; k++)
            dup = s_rows[k].twin && !s_rows[k].deauth && strcmp(s_rows[k].ssid, news[i].ssid) == 0;
        if (dup)
            continue;
        row_t *r = &s_rows[n++];
        memset(r, 0, sizeof(*r));
        r->twin = true;
        r->radio = '!';
        r->mine = settings_ssid_ignored(news[i].ssid);
        snprintf(r->ssid, sizeof(r->ssid), "%s", news[i].ssid);
        snprintf(r->id, sizeof(r->id), "%s %.24s", news[i].kind == BEH_NEWS_CLONE ? "CLONE?" : "NEW AP?", news[i].ssid);
    }
    for (size_t i = 0; i < wn; i++) {
        const wifi_scan_entry_t *w = &s_wifi[i];
        uint32_t age = now - w->last_seen_ms;
        /* ALERT: only what counts (same rule as the badge). */
        if (sniff ? age > LIST_MAX_AGE_MS : !serious_wifi(w, now))
            continue;
        row_t *r = &s_rows[n++];
        memset(r, 0, sizeof(*r));
        r->radio = 'W';
        r->has_addr = true;
        memcpy(r->addr, w->bssid, 6);
        r->mine = behaviour_is_mine(w->bssid);
        r->cat = w->category;
        r->conf = w->confidence;
        r->rssi = w->rssi;
        r->age_ms = age;
        snprintf(r->id, sizeof(r->id), "%s", w->ssid[0] ? w->ssid : "<hidden>");
        r->unnamed = !w->ssid[0];
    }
    for (size_t i = 0; i < bn; i++) {
        const ble_scan_entry_t *b = &s_ble[i];
        uint32_t age = now - b->last_seen_ms;
        if (sniff ? age > LIST_MAX_AGE_MS : !serious_ble(b, now, s_alerts, an))
            continue;
        row_t *r = &s_rows[n++];
        memset(r, 0, sizeof(*r));
        r->radio = 'B';
        r->has_addr = true;
        memcpy(r->addr, b->addr, 6);
        r->mine = behaviour_is_mine(b->addr);
        r->cat = b->category;
        r->conf = b->confidence;
        r->rssi = b->rssi;
        r->age_ms = age;
        if (b->name[0])
            snprintf(r->id, sizeof(r->id), "%s", b->name);
        else
            snprintf(r->id, sizeof(r->id), "%02X%02X%02X", b->addr[2], b->addr[1], b->addr[0]); /* last 3 bytes */
        r->unnamed = !b->name[0];
    }

    sniff_mode_t mode = sniff ? s_sniff_mode : SNIFF_STRONGEST;
    list_key_t ka, kb;
    size_t kept = 0;
    for (size_t i = 0; i < n; i++) {
        row_key(&s_rows[i], &ka);
        if (sniff_mode_keeps(mode, &ka))
            s_rows[kept++] = s_rows[i];
    }
    n = kept;

    /* Insertion sort; n <= 70. */
    for (size_t i = 1; i < n; i++) {
        row_t tmp = s_rows[i];
        row_key(&tmp, &ka);
        size_t j = i;
        while (j > 0) {
            row_key(&s_rows[j - 1], &kb);
            if (list_key_cmp(mode, &kb, &ka) <= 0)
                break;
            s_rows[j] = s_rows[j - 1];
            j--;
        }
        s_rows[j] = tmp;
    }
    return n;
}

static void list_enter(void)
{
    s_list_sel = 0;
}

/* SNIFF opens on its mode row; a tap down reaches the first device. */
static void sniff_enter(void)
{
    s_list_sel = SEL_MODE_ROW;
}

/* After collect_rows(): put the cursor back on the row DETAIL was opened from. */
static void list_reselect(size_t n)
{
    if (!s_reselect.pending)
        return;
    s_reselect.pending = false;
    for (size_t i = 0; i < n; i++) {
        const row_t *r = &s_rows[i];
        bool same = s_reselect.twin ? (r->twin && strcmp(r->ssid, s_reselect.ssid) == 0)
                                    : (!r->twin && r->has_addr && r->alert == s_reselect.alert &&
                                       memcmp(r->addr, s_reselect.addr, 6) == 0);
        if (same) {
            s_list_sel = (int)i;
            return;
        }
    }
}

static void list_tick(bool sniff)
{
    size_t n = collect_rows(sniff);
    s_rows_n = n;
    list_reselect(n);
    /* Both lists use 2x text and the same row layout. */
    const uint8_t sc = 2;
    const int row_h = FONT_CELL_H * sc + 2;
    /* Row: severity bar (x 1..4), 8x8 icon at scale `sc` (x 6..), text. */
    const int icon_x = 6;
    const int text_x = icon_x + 8 * sc + 2;
    /* SNIFF: the mode row stays at the top; the devices scroll below it,
     * under a divider per section (MATCHED / OTHERS / IGNORED), a full row
     * of 2x text so it reads at a glance. */
    const int mode_rows = sniff ? 1 : 0;
    int cols = (content_w() - text_x) / (FONT_CELL_W * sc);
    if (cols > 60)
        cols = 60;

    if (sniff) { /* the mode row sits between the last device and the first */
        if (s_list_sel < SEL_MODE_ROW)
            s_list_sel = n ? (int)n - 1 : SEL_MODE_ROW; /* up past the mode row */
        else if (s_list_sel >= (int)n)
            s_list_sel = SEL_MODE_ROW; /* down past the end */
    } else if (n == 0)
        s_list_sel = 0;
    else if (s_list_sel >= (int)n)
        s_list_sel = 0; /* wrap down past the end */
    else if (s_list_sel < 0)
        s_list_sel = (int)n - 1; /* wrap up past the top */

    static int lines[LINES_MAX], counts[LINES_MAX], line_h[LINES_MAX];
    int nl;
    if (sniff) {
        static list_section_t secs[ROWS_MAX];
        list_key_t k;
        for (size_t i = 0; i < n; i++) {
            row_key(&s_rows[i], &k);
            secs[i] = list_key_section(&k);
        }
        nl = list_layout(secs, (int)n, lines, counts);
    } else {
        for (nl = 0; nl < (int)n; nl++)
            lines[nl] = nl;
    }
    for (int j = 0; j < nl; j++)
        line_h[j] = row_h; /* dividers are a full row too */
    s_rows_y0 = content_y0() + mode_rows * row_h;
    /* One radio off: a row along the bottom says so (an empty ALERT says
     * it in full instead). */
    const char *note = radio_off_note();
    bool note_row = note && (sniff || n > 0);
    int bottom = DISPLAY_H - (note_row ? row_h : 0);
    int top = list_scroll_top(line_h, nl, list_line_of_row(lines, nl, s_list_sel), bottom - s_rows_y0);

    display_fill_rect(0, content_y0(), content_w(), content_h(), COLOR_BLACK);
    if (sniff) {
        uint16_t bg = s_list_sel == SEL_MODE_ROW ? COLOR_BLUE : COLOR_DKGRAY;
        display_fill_rect(0, content_y0(), content_w(), row_h - 1, bg);
        display_blit_text(icon_x, content_y0() + 1, sniff_mode_label(s_sniff_mode), COLOR_WHITE, bg, sc);
    }
    s_hit_n = 0;
    for (int j = top, y = s_rows_y0; j < nl && y + line_h[j] <= bottom; y += line_h[j], j++) {
        s_hit[s_hit_n].y0 = y;
        s_hit[s_hit_n].y1 = y + line_h[j];
        s_hit[s_hit_n++].row = lines[j];
        if (lines[j] < 0) { /* "MATCHED (3) -----": yellow, others light blue, ignored grey */
            list_section_t sec = (list_section_t)(-1 - lines[j]);
            char t[24];
            list_divider_text(sec, (unsigned)counts[j], t, sizeof(t));
            uint16_t fg = sec == LIST_SEC_MATCHED ? COLOR_YELLOW : sec == LIST_SEC_OTHERS ? COLOR_SKY : COLOR_GRAY;
            display_blit_text(icon_x, y + 1, t, fg, COLOR_BLACK, sc);
            int lx = icon_x + ((int)strlen(t) + 1) * FONT_CELL_W * sc;
            if (lx < content_w() - 4)
                display_fill_rect(lx, y + row_h / 2, content_w() - 4 - lx, 1, fg);
            continue;
        }
        const row_t *r = &s_rows[lines[j]];
        bool sel = lines[j] == s_list_sel;
        uint16_t bg = sel ? COLOR_BLUE : (r->alert ? COLOR_RED : COLOR_BLACK);
        const uint16_t fg = COLOR_WHITE; /* always readable; ignored = grey bar */
        display_fill_rect(0, y, content_w(), row_h, bg);
        if (r->alert || r->twin) {
            /* Behaviour alert: icon + full-width text, no RSSI / age columns.
             * A twin outside ALERT gets a bar: red if strong, purple if
             * weak, grey if ignored. */
            if (!r->alert)
                display_fill_rect(1, y + 1, 4, row_h - 2,
                                  r->mine     ? COLOR_GRAY
                                  : r->strong ? COLOR_RED
                                              : COLOR_MED_PURPLE);
            const sprite_t *icon = r->twin                  ? art_find("icon_wifi")
                                   : r->cat != SIG_CAT_NONE ? cat_icon(r->cat)
                                                            : art_find("icon_hacktool");
            display_blit_sprite(icon, icon_x, y + 1, sc);
            char line[64];
            snprintf(line, sizeof(line), "%.*s", cols, r->id);
            display_blit_text(text_x, y + 1, line, COLOR_WHITE, bg, sc);
            continue;
        }
        if (r->mine)
            display_fill_rect(1, y + 1, 4, row_h - 2, COLOR_GRAY);
        else if (r->cat != SIG_CAT_NONE)
            display_fill_rect(1, y + 1, 4, row_h - 2, sev_color(r->cat));
        if (r->cat != SIG_CAT_NONE)
            display_blit_sprite(cat_icon(r->cat), icon_x, y + 1, sc);
        else if (sniff) /* unmatched: a critter for Bluetooth, waves + heart for Wi-Fi */
            display_blit_sprite(art_find(r->radio == 'W' ? "icon_wifi" : "icon_ble"), icon_x, y + 1, sc);

        char age[5];
        fmt_age(r->age_ms, age);
        /* Low-confidence matches (broad rules) get a trailing '?'. */
        char lbl[24] = "";
        if (r->cat != SIG_CAT_NONE)
            snprintf(lbl, sizeof(lbl), "%s%s", sig_labels[r->cat], r->conf == SIG_CONF_LOW ? "?" : "");
        /* "<label or name> -NN now": the match label if it matched, else
         * (SNIFF) a coloured "BT" / "WiFi" (matching the icon) and the
         * device's name / SSID / address. RSSI + last heard take 8 columns
         * ("-49 now"), the name the rest (10 on the 240 px v1.1, 16 on S3). */
        int lw = cols - 8, x = text_x;
        const char *name = lbl;
        if (r->cat == SIG_CAT_NONE) {
            bool wifi = r->radio == 'W';
            const char *tag = wifi ? "WiFi " : "BT ";
            display_blit_text(x, y + 1, tag, wifi ? COLOR_MINT : COLOR_LAVENDER, bg, sc);
            int tw = (int)strlen(tag);
            x += tw * FONT_CELL_W * sc;
            lw -= tw;
            name = r->id;
        }
        char line[64];
        snprintf(line, sizeof(line), "%-*.*s %3d %3s", lw, lw, name, r->rssi, age);
        display_blit_text(x, y + 1, line, fg, bg, sc);
    }

    if (note_row) {
        display_fill_rect(0, bottom, content_w(), row_h, COLOR_DKGRAY);
        display_blit_text(icon_x, bottom + 1,
                          settings_get()->radios == RADIOS_WIFI ? "Bluetooth is off" : "Wi-Fi is off", COLOR_AMBER,
                          COLOR_DKGRAY, sc);
    }

    if (SMALL_SCREEN && n == 0 && !sniff) { /* the same words at 2x, wrapped */
        bool off = radios_off();
        int y = s_rows_y0 + 10, wcols = (content_w() - 16) / (FONT_CELL_W * 2);
        display_blit_text(8, y, off ? "Radios off" : "All quiet", COLOR_WHITE, COLOR_BLACK, 2);
        y += FONT_CELL_H * 2 + 8;
        char line[64];
        unsigned t = s_seen.tags;
        if (off)
            snprintf(line, sizeof(line), "Turn them on in SETTINGS.");
        else if (note)
            snprintf(line, sizeof(line), "%s", note);
        else if (t)
            snprintf(line, sizeof(line), "%u tracker%s nearby, none following you (in SNIFF)", t, t == 1 ? "" : "s");
        else
            snprintf(line, sizeof(line), "Nothing is raising an alert.");
        draw_wrapped_on(8, y, line, wcols, (DISPLAY_H - y) / ((FONT_CELL_H + 1) * 2), COLOR_GRAY, COLOR_BLACK, 2);
    } else if (SMALL_SCREEN && n == 0 && radios_off()) {
        int y = s_rows_y0 + 10, wcols = (content_w() - 16) / (FONT_CELL_W * 2);
        display_blit_text(8, y, "Radios off", COLOR_WHITE, COLOR_BLACK, 2);
        draw_wrapped_on(8, y + FONT_CELL_H * 2 + 8, "Turn them on in SETTINGS.", wcols, 3, COLOR_GRAY, COLOR_BLACK, 2);
    } else if (n == 0 && radios_off()) {
        display_blit_text(8, s_rows_y0 + 10, "Radios off", COLOR_WHITE, COLOR_BLACK, 2);
        display_blit_text(8, s_rows_y0 + 10 + FONT_CELL_H * 2 + 8, "Turn them on in SETTINGS.", COLOR_GRAY, COLOR_BLACK,
                          1);
    } else if (n == 0 && sniff) {
        bool filtered = s_sniff_mode == SNIFF_WIFI_ONLY || s_sniff_mode == SNIFF_BT_ONLY;
        display_blit_text(text_x, s_rows_y0 + 10, filtered ? "none yet" : "scanning...", COLOR_GRAY, COLOR_BLACK, 2);
    } else if (n == 0 && note) { /* ALERT, one radio off: say what can't be caught */
        int y = s_rows_y0 + 10;
        display_blit_text(8, y, "All quiet", COLOR_WHITE, COLOR_BLACK, 2);
        draw_wrapped_on(8, y + FONT_CELL_H * 2 + 8, note, (content_w() - 16) / FONT_CELL_W, 3, COLOR_GRAY, COLOR_BLACK,
                        1);
    } else if (n == 0) {
        /* Say why it's quiet: trackers being nearby is normal and listed in
         * SNIFF; they only alert once one follows you. */
        int y = s_rows_y0 + 10;
        display_blit_text(8, y, "All quiet", COLOR_WHITE, COLOR_BLACK, 2);
        y += FONT_CELL_H * 2 + 8;
        char line[48];
        unsigned t = s_seen.tags;
        if (t) {
            snprintf(line, sizeof(line), "%u tracker%s nearby, none following you", t, t == 1 ? "" : "s");
            if ((int)strlen(line) * FONT_CELL_W > content_w() - 16) /* v1.1: two lines */
                snprintf(line, sizeof(line), "%u tracker%s nearby,", t, t == 1 ? "" : "s");
            display_blit_text(8, y, line, COLOR_GRAY, COLOR_BLACK, 1);
            if (strchr(line, ',')[1] == 0) {
                y += FONT_CELL_H + 3;
                display_blit_text(8, y, "none following you", COLOR_GRAY, COLOR_BLACK, 1);
            }
            y += FONT_CELL_H + 3;
            display_blit_text(8, y, "(listed in SNIFF)", COLOR_GRAY, COLOR_BLACK, 1);
        } else {
            display_blit_text(8, y, "Nothing is raising an alert.", COLOR_GRAY, COLOR_BLACK, 1);
        }
    }

    char hdr[32]; /* the rail says which list this is */
    snprintf(hdr, sizeof(hdr), "%u  hold top: %s", (unsigned)n, s_list_sel == SEL_MODE_ROW ? "change" : "info");
    draw_status(hdr, (!sniff && s_seen.serious) ? (s_seen.high ? COLOR_RED : COLOR_AMBER) : COLOR_DKGRAY);
    draw_bar(bar_index(sniff ? SCR_SNIFF : SCR_ALERT));
    display_flush();
}

static void sniff_tick(void)
{
    list_tick(true);
}
static void alert_tick(void)
{
    list_tick(false);
}

/* Hold on a row: ignore that device, or stop ignoring it. Ignored devices
 * (your own tags, a neighbour's doorbell...) never raise an alert, and a
 * tracker you ignore is never reported as following you. */
static void toggle_ignore_addr(const uint8_t addr[6], uint16_t cat)
{
    bool now_ignored = false;
    esp_err_t err = settings_mine_toggle(addr, cat, &now_ignored);
    if (err == ESP_ERR_NO_MEM)
        toast("ignore list full");
    else if (err != ESP_OK)
        toast("save failed");
    else
        toast(now_ignored ? "ignored" : "not ignored");
}

static void toggle_ignore_ssid(const char *ssid)
{
    bool now_ignored = false;
    esp_err_t err = settings_ssid_toggle(ssid, &now_ignored);
    if (err == ESP_ERR_NO_MEM)
        toast("ignore list full");
    else if (err != ESP_OK)
        toast("save failed");
    else
        toast(now_ignored ? "network ignored" : "not ignored");
}

static void toggle_ignore(void)
{
    if (s_list_sel < 0 || (size_t)s_list_sel >= s_rows_n) {
        toast("nothing selected");
        return;
    }
    const row_t *r = &s_rows[s_list_sel];
    if (r->twin && r->ssid[0]) { /* a network name (an unnamed deauth flood goes by its address) */
        toggle_ignore_ssid(r->ssid);
        return;
    }
    if (!r->has_addr) {
        toast("can't ignore that");
        return;
    }
    toggle_ignore_addr(r->addr, r->cat);
}

static void detail_open(const row_t *r, screen_id_t from);

/* Row under a touch, or -1 (a divider, or nothing there). */
static int row_hit(const input_event_t *ev)
{
    for (int k = 0; k < s_hit_n; k++)
        if (ev->y >= s_hit[k].y0 && ev->y < s_hit[k].y1)
            return (s_hit[k].row >= 0 && (size_t)s_hit[k].row < s_rows_n) ? s_hit[k].row : -1;
    return -1;
}

static void sniff_next_mode(void)
{
    s_sniff_mode = (sniff_mode_t)((s_sniff_mode + 1) % SNIFF_MODE_COUNT);
    s_list_sel = SEL_MODE_ROW;
}

static void list_input(const input_event_t *ev, bool sniff)
{
    if (ev->touch) {
        if (sniff && ev->y >= content_y0() && ev->y < s_rows_y0) { /* the mode row */
            if (is_tap(ev))
                sniff_next_mode();
            return;
        }
        int i = row_hit(ev);
        if (i < 0)
            return;
        if (ev->evt == BTN_EVT_LONG) { /* long-press a row: ignore / unignore */
            s_list_sel = i;
            toggle_ignore();
        } else if (is_tap(ev)) {
            if (i == s_list_sel) /* tap the selected row again: what is it? */
                detail_open(&s_rows[i], sniff ? SCR_SNIFF : SCR_ALERT);
            s_list_sel = i;
        }
        return;
    }
    if (ev->evt == BTN_EVT_LONG && ev->id == BTN_UP) { /* hold top: open it (ignore is in there) */
        if (sniff && s_list_sel == SEL_MODE_ROW)
            sniff_next_mode();
        else if (s_list_sel >= 0 && (size_t)s_list_sel < s_rows_n)
            detail_open(&s_rows[s_list_sel], sniff ? SCR_SNIFF : SCR_ALERT);
        return;
    }
    if (!is_tap(ev))
        return;
    s_list_sel += ev->id == BTN_DOWN ? 1 : -1; /* list_tick wraps both ways */
}

static void sniff_input(const input_event_t *ev)
{
    list_input(ev, true);
}
static void alert_input(const input_event_t *ev)
{
    list_input(ev, false);
}

/* ---------- DETAIL: one device ----------
 * Opened from a row in ALERT or SNIFF. Two pages:
 *   INFO    what it is (the signature's `about`), why it got that label
 *           (the rule that matched), how sure, signal, how long, address
 *   PACKET  what it actually broadcast: the advert's fields one per line
 *           (Bluetooth), or what the scan reports (Wi-Fi), with the part
 *           the signature matched in yellow
 * A strip of three buttons sits along the bottom:
 *   PACKET/INFO | IGNORE | BACK
 * A network name (evil twin, Wi-Fi news) or a deauth flood has one page
 * of its own instead.
 * Text is 2x and scrolls under a fixed header (icon, label, severity).
 * Buttons: tap bottom = the next screenful, then the next page; tap top =
 * back the same way. Hold top asks "ignore this device?" (hold top again =
 * yes, hold bottom = no); hold bottom goes back to the list. Touch: tap the
 * text's lower / upper half to scroll, or a strip button; IGNORE asks too.
 */

static struct {
    screen_id_t from;
    char radio; /* 'B' or 'W' */
    uint8_t addr[6];
    int page;     /* DET_PAGE_* */
    bool has_rid; /* a drone that has sent Remote ID: there is a DRONE page */
    uint32_t rid_age_ms;
    remoteid_t rid;
    bool gone;         /* not in the latest snapshot: showing the last copy */
    bool confirm;      /* asking whether to ignore (or stop ignoring) it */
    bool twin, strong; /* a network-name page (evil twin and/or Wi-Fi news), not one device */
    bool has_twin;     /* currently flagged as an evil twin */
    bool deauth;       /* a deauth-flood page (twin is set too); `addr` is the BSSID */
    beh_alert_t flood; /* deauth: the latest copy of the alert */
    char ssid[33];
    int scroll;           /* first line shown; past the end = the last screenful */
    int lines_n, visible; /* from the last frame, for input */
    ble_scan_entry_t ble;
    wifi_scan_entry_t wifi;
} s_det;

#define DET_STRIP_H (SMALL_SCREEN ? FONT_CELL_H * 2 + 4 : FONT_CELL_H + 8)

enum { DET_PAGE_INFO, DET_PAGE_PACKET, DET_PAGE_DRONE, DET_PAGE_TWIN, DET_PAGE_DEAUTH };

/* INFO -> DRONE (if there is one) -> PACKET -> INFO */
static int detail_next_page(int page);

/* The page before `page`: next, as many times as there are pages less one. */
static int detail_prev_page(int page)
{
    int n = 0, p = page;
    do {
        p = detail_next_page(p);
        n++;
    } while (p != page && n < 4);
    for (int i = 0; i < n - 1; i++)
        page = detail_next_page(page);
    return page;
}

static int detail_next_page(int page)
{
    if (s_det.twin)
        return s_det.deauth ? DET_PAGE_DEAUTH : DET_PAGE_TWIN; /* one page */
    switch (page) {
    case DET_PAGE_INFO:
        return s_det.has_rid ? DET_PAGE_DRONE : DET_PAGE_PACKET;
    case DET_PAGE_DRONE:
        return DET_PAGE_PACKET;
    default:
        return DET_PAGE_INFO;
    }
}

static const char *detail_page_name(int page)
{
    return page == DET_PAGE_INFO     ? "INFO"
           : page == DET_PAGE_DRONE  ? "DRONE"
           : page == DET_PAGE_TWIN   ? "TWIN"
           : page == DET_PAGE_DEAUTH ? "DEAUTH"
                                     : "PACKET";
}

static void detail_open(const row_t *r, screen_id_t from)
{
    s_reselect.pending = false; /* set by detail_back() */
    s_reselect.twin = r->twin;
    s_reselect.alert = r->alert;
    memcpy(s_reselect.addr, r->addr, 6);
    snprintf(s_reselect.ssid, sizeof(s_reselect.ssid), "%s", r->ssid);
    if (r->twin) { /* a network name: its own page, about the access points using it */
        memset(&s_det, 0, sizeof(s_det));
        s_det.from = from;
        s_det.twin = true;
        s_det.strong = r->strong;
        s_det.radio = 'W';
        s_det.page = DET_PAGE_TWIN;
        snprintf(s_det.ssid, sizeof(s_det.ssid), "%s", r->ssid);
        if (r->deauth) { /* the alert itself, from the snapshot the row came from */
            s_det.deauth = true;
            s_det.page = DET_PAGE_DEAUTH;
            memcpy(s_det.addr, r->addr, 6);
            for (size_t k = 0; k < ALERTS_MAX; k++) /* the first match is from this snapshot */
                if (s_alerts[k].kind == BEH_ALERT_DEAUTH && memcmp(s_alerts[k].addr, r->addr, 6) == 0) {
                    s_det.flood = s_alerts[k];
                    break;
                }
        }
        screen_switch(SCR_DETAIL);
        return;
    }
    if (!r->has_addr) { /* BLE spam: not one device */
        toast("no detail for this");
        return;
    }
    memset(&s_det, 0, sizeof(s_det));
    s_det.from = from;
    s_det.radio = r->radio == 'W' ? 'W' : 'B';
    memcpy(s_det.addr, r->addr, 6);
    s_det.gone = true; /* until detail_refresh() finds it */
    screen_switch(SCR_DETAIL);
}

static void detail_refresh(void)
{
    s_det.gone = true;
    if (s_det.deauth) { /* still flooding? (else the last copy stays) */
        for (size_t k = 0; k < s_prev_an; k++)
            if (s_prev_alerts[k].kind == BEH_ALERT_DEAUTH && memcmp(s_prev_alerts[k].addr, s_det.addr, 6) == 0) {
                s_det.flood = s_prev_alerts[k];
                s_det.gone = false;
            }
        if (s_det.flood.ssid[0])
            snprintf(s_det.ssid, sizeof(s_det.ssid), "%s", s_det.flood.ssid);
        return;
    }
    if (s_det.twin) { /* still flagged? (the access points and news are read when drawing) */
        s_det.has_twin = false;
        for (size_t k = 0; k < s_prev_an; k++)
            if (s_prev_alerts[k].kind == BEH_ALERT_EVIL_TWIN && strcmp(s_prev_alerts[k].ssid, s_det.ssid) == 0) {
                s_det.strong = s_prev_alerts[k].strong;
                s_det.has_twin = true;
            }
        if (!s_det.has_twin)
            s_det.strong = false;
        beh_news_t nw[BEH_NEWS_MAX];
        size_t nn = behaviour_wifi_news(nw, BEH_NEWS_MAX, now_ms32());
        bool news = false;
        for (size_t k = 0; k < nn && !news; k++)
            news = strcmp(nw[k].ssid, s_det.ssid) == 0;
        s_det.gone = !s_det.has_twin && !news;
        return;
    }
    if (s_det.radio == 'W') {
        size_t wn = wifi_scan_get_results(s_wifi, WIFI_SCAN_MAX_RESULTS);
        for (size_t i = 0; i < wn; i++)
            if (memcmp(s_wifi[i].bssid, s_det.addr, 6) == 0) {
                s_det.wifi = s_wifi[i];
                s_det.gone = false;
            }
    } else {
        size_t bn = ble_scan_get_results(s_ble, BLE_SCAN_MAX_RESULTS);
        for (size_t i = 0; i < bn; i++)
            if (memcmp(s_ble[i].addr, s_det.addr, 6) == 0) {
                s_det.ble = s_ble[i];
                s_det.gone = false;
            }
        s_det.has_rid = ble_scan_get_remoteid(s_det.addr, &s_det.rid, &s_det.rid_age_ms);
    }
    if (s_det.page == DET_PAGE_DRONE && !s_det.has_rid)
        s_det.page = DET_PAGE_INFO;
}

/* Word-wrapped text on `bg` at scale `sc`. Returns the y after the last line drawn. */
static int draw_wrapped_on(int x, int y, const char *text, int cols, int max_lines, uint16_t fg, uint16_t bg,
                           uint8_t sc)
{
    char line[64];
    if (cols > (int)sizeof(line) - 1)
        cols = (int)sizeof(line) - 1;
    while (*text && max_lines-- > 0) {
        int len = (int)strlen(text), take = len;
        if (len > cols) {
            take = cols;
            while (take > 0 && text[take] != ' ')
                take--;
            if (take == 0)
                take = cols; /* one long word: cut it */
        }
        snprintf(line, sizeof(line), "%.*s", take, text);
        display_blit_text(x, y, line, fg, bg, sc);
        y += (FONT_CELL_H + 1) * sc;
        text += take;
        while (*text == ' ')
            text++;
    }
    return y;
}

/* v1.1: a yes/no question at 2x over everything below the status bar: the
 * question, then what it means, both wrapped. There's no room for answer
 * buttons (and no touch), so the caller's status bar says "hold top: yes";
 * hold bottom is no, as it is back everywhere. */
static void small_question(const char *q, const char *sub)
{
    int x = 4, y = content_y0() + 2, w = content_w() - 8, h = DISPLAY_H - y - 2;
    int cols = (w - 12) / (FONT_CELL_W * 2), lh = (FONT_CELL_H + 1) * 2;
    display_fill_rect(x - 2, y - 2, w + 4, h + 4, COLOR_WHITE);
    display_fill_rect(x, y, w, h, COLOR_NAVY);
    int ny = draw_wrapped_on(x + 6, y + 4, q, cols, 2, COLOR_WHITE, COLOR_NAVY, 2);
    draw_wrapped_on(x + 6, ny + 2, sub, cols, (y + h - ny - 2) / lh, COLOR_LAVENDER, COLOR_NAVY, 2);
}

/* Signal strength in words. Rough on purpose: walls, bodies and antennas
 * change it by more than distance does. */
static const char *rssi_words(int rssi)
{
    return rssi > -50 ? "very close" : rssi > -67 ? "near" : rssi > -82 ? "further off" : "faint";
}

static const char *auth_name(uint8_t auth)
{
    switch (auth) {
    case WIFI_AUTH_OPEN:
        return "open (no password)";
    case WIFI_AUTH_WEP:
        return "WEP (broken)";
    case WIFI_AUTH_WPA_PSK:
        return "WPA";
    case WIFI_AUTH_WPA2_PSK:
        return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK:
        return "WPA/WPA2";
    case WIFI_AUTH_WPA3_PSK:
        return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK:
        return "WPA2/WPA3";
    default:
        return "enterprise / other";
    }
}

static void fmt_mac(const uint8_t a[6], bool nimble_order, char out[18])
{
    if (nimble_order)
        snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X", a[5], a[4], a[3], a[2], a[1], a[0]);
    else
        snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X", a[0], a[1], a[2], a[3], a[4], a[5]);
}

/* A detail page is built as wrapped lines, then drawn from s_det.scroll. */
#define DET_SC        2
#define DET_LH        (FONT_CELL_H * DET_SC + 2)
#define DET_HEADER_H  (FONT_CELL_H * 2 + 4)
#define DET_LINES_MAX 64

static struct {
    char text[40];
    uint16_t color;
} s_dl[DET_LINES_MAX];
static int s_dl_n, s_dl_cols;

/* Add `text`, word-wrapped to the page width; "" adds a blank line. */
static void dl_add(const char *text, uint16_t color)
{
    int cols = s_dl_cols < (int)sizeof(s_dl[0].text) ? s_dl_cols : (int)sizeof(s_dl[0].text) - 1;
    do {
        if (s_dl_n >= DET_LINES_MAX)
            return;
        int len = (int)strlen(text), take = len;
        if (len > cols) {
            take = cols;
            while (take > 0 && text[take] != ' ')
                take--;
            if (take == 0)
                take = cols; /* one long word (hex, an address): cut it */
        }
        snprintf(s_dl[s_dl_n].text, sizeof(s_dl[0].text), "%.*s", take, text);
        s_dl[s_dl_n++].color = color;
        text += take;
        while (*text == ' ')
            text++;
    } while (*text);
}

static void detail_info(void)
{
    bool wifi = s_det.radio == 'W';
    uint16_t cat = wifi ? s_det.wifi.category : s_det.ble.category;
    uint8_t conf = wifi ? s_det.wifi.confidence : s_det.ble.confidence;
    int rssi = wifi ? s_det.wifi.rssi : s_det.ble.rssi;
    uint32_t now = now_ms32();
    char line[96];

    /* What it is. */
    const char *about = cat != SIG_CAT_NONE ? sig_about[cat] : "";
    if (cat == SIG_CAT_NONE)
        about = wifi ? "No signature matches this network. Most are ordinary routers and hotspots."
                     : "No signature matches this device. Most are phones, laptops, earbuds and watches.";
    dl_add(about, COLOR_WHITE);

    /* Why it got that label. */
    if (cat != SIG_CAT_NONE) {
        char why[56];
        sig_match_t m = {.entry = wifi ? s_det.wifi.match_entry : s_det.ble.match_entry,
                         .alt = wifi ? s_det.wifi.match_alt : s_det.ble.match_alt};
        classifier_describe(m, why, sizeof(why), NULL);
        static const char *const sure[] = {"a weak hint", "fairly sure", "sure"};
        snprintf(line, sizeof(line), "Why: %s (%s)", why, sure[conf > 2 ? 2 : conf]);
        dl_add(line, COLOR_YELLOW);
    }

    snprintf(line, sizeof(line), "Signal: %d dBm, %s", rssi, rssi_words(rssi));
    dl_add(line, COLOR_WHITE);

    /* When. */
    char age[5];
    if (s_det.gone) {
        dl_add("No longer in range (last copy shown)", COLOR_AMBER);
    } else if (wifi) {
        fmt_age(now - s_det.wifi.last_seen_ms, age);
        snprintf(line, sizeof(line), "Heard: %s ago", age);
        dl_add(line, COLOR_WHITE);
    } else {
        fmt_age(now - s_det.ble.last_seen_ms, age);
        unsigned here_s = (unsigned)((now - s_det.ble.first_seen_ms) / 1000);
        snprintf(line, sizeof(line), "Heard: %s ago, in range for %u%s", age, here_s < 60 ? here_s : here_s / 60,
                 here_s < 60 ? "s" : "m");
        dl_add(line, COLOR_WHITE);
    }
    if (wifi) {
        snprintf(line, sizeof(line), "Channel %u, %s", s_det.wifi.channel, auth_name(s_det.wifi.auth));
        dl_add(line, COLOR_WHITE);
    }

    /* Address. Bluetooth addresses are usually random and change. */
    char mac[18];
    fmt_mac(s_det.addr, !wifi, mac);
    snprintf(line, sizeof(line), "Address: %s%s", mac, wifi ? "" : (s_det.ble.addr_type ? " (random)" : " (fixed)"));
    dl_add(line, COLOR_GRAY);
    if (behaviour_is_mine(s_det.addr))
        dl_add("You ignore this device.", COLOR_AMBER);
}

/* Is advertising-data field `type` what a rule reading `want` looks at? */
static bool ad_type_matches(uint8_t type, uint8_t want)
{
    if (!want)
        return false;
    if (want == 0x03) /* a service UUID: in a list, or heading service data */
        return type == 0x02 || type == 0x03 || type == 0x16;
    if (want == 0x07)
        return type == 0x06 || type == 0x07;
    if (want == 0x09)
        return type == 0x08 || type == 0x09;
    return type == want;
}

/* One advertising-data field as "name: value". */
static void fmt_ad_field(uint8_t type, const uint8_t *p, size_t n, char *out, size_t sz)
{
    size_t at = 0;
#define PUT(...) (at += (at < sz) ? (size_t)snprintf(out + at, sz - at, __VA_ARGS__) : 0)
    size_t skip = 0;
    switch (type) {
    case 0x01:
        PUT("flags:");
        break;
    case 0x02:
    case 0x03:
        PUT("services:");
        for (size_t j = 0; j + 2 <= n; j += 2)
            PUT(" %02X%02X", p[j + 1], p[j]);
        skip = n;
        break;
    case 0x06:
    case 0x07:
        PUT("128-bit service:");
        break;
    case 0x08:
    case 0x09:
        PUT("name: \"%.*s\"", (int)n, (const char *)p);
        skip = n;
        break;
    case 0x0A:
        PUT("tx power:");
        break;
    case 0x16:
        if (n >= 2) {
            PUT("service data %02X%02X:", p[1], p[0]);
            skip = 2;
        } else {
            PUT("service data:");
        }
        break;
    case 0x19:
        PUT("appearance:");
        break;
    case 0xFF:
        if (n >= 2) {
            PUT("maker %02X%02X:", p[1], p[0]); /* company id, as registered */
            skip = 2;
        } else {
            PUT("maker data:");
        }
        break;
    default:
        PUT("type %02X:", type);
        break;
    }
    for (size_t j = skip; j < n; j++)
        PUT(" %02X", p[j]);
#undef PUT
    if (sz)
        out[sz - 1] = 0;
}

/* A network name: why it's here (evil twin, Wi-Fi news), then the access
 * points using it, grouped by maker prefix (the first three bytes of the
 * address), with the new or copied ones marked. */
static void detail_twin(void)
{
    char line[200];
    beh_news_t nw[BEH_NEWS_MAX];
    size_t nn = behaviour_wifi_news(nw, BEH_NEWS_MAX, now_ms32());
    for (size_t k = 0; k < nn; k++) {
        if (strcmp(nw[k].ssid, s_det.ssid) != 0)
            continue;
        char age[5];
        fmt_age(now_ms32() - nw[k].at_ms, age);
        const uint8_t *b = nw[k].bssid;
        if (nw[k].kind == BEH_NEWS_CLONE)
            snprintf(line, sizeof(line),
                     "%02X:%02X:%02X:%02X:%02X:%02X was heard twice at once, on another channel or with other "
                     "security: the address has been copied. Real hardware doesn't do that.",
                     b[0], b[1], b[2], b[3], b[4], b[5]);
        else
            snprintf(line, sizeof(line),
                     "New access point ..%02X:%02X:%02X on ch%u, %s ago, first heard at %d dBm. Usually a reboot or "
                     "a hotspot; be careful if it's much louder than the rest or its security differs.",
                     b[3], b[4], b[5], nw[k].channel, age, nw[k].rssi);
        dl_add(line, COLOR_YELLOW);
    }
    if (!s_det.has_twin) {
        /* not an evil twin: the news above is the reason */
    } else if (s_det.strong)
        dl_add("This name is offered both open and with a password. An open copy of a secured network is how an "
               "evil twin catches logins.",
               COLOR_YELLOW);
    else
        dl_add("Radios from different makers use this name. Big networks (offices, venues) mix hardware, so this "
               "is usually harmless. It doesn't raise an alert.",
               COLOR_WHITE);
    if (settings_ssid_ignored(s_det.ssid))
        dl_add("You ignore this network: it never raises an alert.", COLOR_AMBER);
    if (s_det.gone)
        dl_add("Nothing flagged about this name any more.", COLOR_AMBER);

    /* The access points with this name, in the latest results, by maker. */
    size_t wn = wifi_scan_get_results(s_wifi, WIFI_SCAN_MAX_RESULTS);
    bool done[WIFI_SCAN_MAX_RESULTS] = {false};
    int shown = 0;
    for (size_t i = 0; i < wn; i++) {
        if (done[i] || strcmp(s_wifi[i].ssid, s_det.ssid) != 0)
            continue;
        const uint8_t *m = s_wifi[i].bssid;
        int count = 0;
        for (size_t j = i; j < wn; j++)
            count += strcmp(s_wifi[j].ssid, s_det.ssid) == 0 && memcmp(s_wifi[j].bssid, m, 3) == 0;
        if (m[0] & 0x02)
            snprintf(line, sizeof(line), "%02X:%02X:%02X (local address, no maker), %d:", m[0], m[1], m[2], count);
        else
            snprintf(line, sizeof(line), "Maker %02X:%02X:%02X, %d:", m[0], m[1], m[2], count);
        dl_add("", COLOR_WHITE);
        dl_add(line, COLOR_YELLOW);
        for (size_t j = i; j < wn; j++) {
            const wifi_scan_entry_t *w = &s_wifi[j];
            if (done[j] || strcmp(w->ssid, s_det.ssid) != 0 || memcmp(w->bssid, m, 3) != 0)
                continue;
            done[j] = true;
            shown++;
            bool open = w->auth == 0;
            const char *mark = "";
            for (size_t k = 0; k < nn; k++)
                if (memcmp(nw[k].bssid, w->bssid, 6) == 0)
                    mark = nw[k].kind == BEH_NEWS_CLONE ? " CLONE" : " NEW";
            snprintf(line, sizeof(line), "..%02X:%02X:%02X ch%u %ddBm %s%s", w->bssid[3], w->bssid[4], w->bssid[5],
                     w->channel, w->rssi, auth_name(w->auth), mark);
            dl_add(line, mark[0] ? COLOR_YELLOW : open ? COLOR_AMBER : COLOR_WHITE);
        }
    }
    dl_add("", COLOR_WHITE);
    if (!shown)
        dl_add("None of its access points are in the latest results.", COLOR_GRAY);
    else
        dl_add("From the last scan (the strongest networks are kept).", COLOR_GRAY);
}

/* Is this deauth flood's network ignored? By name, or by address while
 * nothing has named it. */
static bool deauth_ignored(void)
{
    return s_det.ssid[0] ? settings_ssid_ignored(s_det.ssid) : behaviour_is_mine(s_det.addr);
}

/* A deauth flood: what is happening, how hard, at whom, whether the frames
 * are forged, and what protects against it. */
static void detail_deauth(void)
{
    const beh_alert_t *a = &s_det.flood;
    char line[160], mac[18];
    dl_add("Someone is disconnecting devices from this network, with a flood of deauth frames.", COLOR_YELLOW);
    dl_add("Experimental detector, untested against real attacks.", COLOR_AMBER);
    if (a->rate)
        snprintf(line, sizeof(line), "Channel %u, %u frames a second", a->channel, (unsigned)a->rate);
    else
        snprintf(line, sizeof(line), "Channel %u, a burst", a->channel);
    dl_add(line, COLOR_WHITE);
    snprintf(line, sizeof(line), "%lu frames heard, %lu to everyone", (unsigned long)a->frames,
             (unsigned long)a->broadcast);
    dl_add(line, COLOR_WHITE);
    dl_add(a->broadcast * 2 >= a->frames ? "Broadcast: every device on it is knocked off."
                                         : "Aimed at the devices below.",
           COLOR_WHITE);
    if (a->forged) {
        int diff = a->ap_rssi - a->beacon_rssi;
        snprintf(line, sizeof(line),
                 "Probably forged: the frames are %d dB %s than the network's own beacons, so another radio sends "
                 "them.",
                 diff < 0 ? -diff : diff, diff > 0 ? "louder" : "quieter");
        dl_add(line, COLOR_YELLOW);
    }
    snprintf(line, sizeof(line), "Signal: %d dBm, %s", a->rssi, rssi_words(a->rssi));
    dl_add(line, COLOR_WHITE);
    if (a->has_beacon) {
        snprintf(line, sizeof(line), "Network: %s%s", wf_security_name(a->security),
                 a->pmf_required ? ", PMF required" : "");
        dl_add(line, COLOR_WHITE);
    }
    dl_add(a->pmf_required ? "This network requires protected management frames (PMF), so its devices should "
                             "ignore these."
                           : "WPA3, or protected management frames (PMF), make devices ignore forged deauths.",
           COLOR_WHITE);
    dl_add("It can't tell who is sending them.", COLOR_GRAY);
    if (deauth_ignored())
        dl_add("You ignore this network: it never raises an alert.", COLOR_AMBER);
    if (s_det.gone)
        dl_add("No flood heard lately (last copy shown).", COLOR_AMBER);

    /* The devices hit, most first. Full addresses where they fit on a line. */
    if (a->clients_n) {
        dl_add("", COLOR_WHITE);
        dl_add("Devices hit:", COLOR_YELLOW);
    }
    for (int i = 0; i < a->clients_n; i++) {
        const uint8_t *c = a->clients[i].addr;
        if (s_dl_cols >= 17)
            fmt_mac(c, false, mac);
        else
            snprintf(mac, sizeof(mac), "%02X%02X%02X%02X%02X%02X", c[0], c[1], c[2], c[3], c[4], c[5]);
        dl_add(mac, COLOR_WHITE);
        sig_confidence_t conf;
        sig_category_t cat = classifier_wifi("", c, &conf, NULL);
        snprintf(line, sizeof(line), " %u frames%s%s%s", (unsigned)a->clients[i].frames,
                 cat != SIG_CAT_NONE ? ", " : "", cat != SIG_CAT_NONE ? sig_labels[cat] : "",
                 cat != SIG_CAT_NONE && conf == SIG_CONF_LOW ? "?"
                 : c[0] & 0x02                               ? ", random address"
                                                             : "");
        dl_add(line, COLOR_GRAY);
    }
    dl_add("", COLOR_WHITE);
    fmt_mac(s_det.addr, false, mac);
    snprintf(line, sizeof(line), "Network address: %s", mac);
    dl_add(line, COLOR_GRAY);
}

static void detail_packet(void)
{
    char line[112], why[56] = "";
    uint8_t want = 0;
    bool wifi = s_det.radio == 'W';
    uint16_t cat = wifi ? s_det.wifi.category : s_det.ble.category;
    if (cat != SIG_CAT_NONE) {
        sig_match_t m = {.entry = wifi ? s_det.wifi.match_entry : s_det.ble.match_entry,
                         .alt = wifi ? s_det.wifi.match_alt : s_det.ble.match_alt};
        classifier_describe(m, why, sizeof(why), &want);
    }

    if (wifi) {
        const wifi_scan_entry_t *w = &s_det.wifi;
        bool by_name = strstr(why, "network name") != NULL, by_addr = strstr(why, "address") != NULL;
        char mac[18];
        fmt_mac(w->bssid, false, mac);
        dl_add("What the Wi-Fi scan reports:", COLOR_GRAY);
        snprintf(line, sizeof(line), "Name: %.32s", w->ssid[0] ? w->ssid : "(hidden)");
        dl_add(line, by_name ? COLOR_YELLOW : COLOR_WHITE);
        snprintf(line, sizeof(line), "Address: %s", mac);
        dl_add(line, by_addr ? COLOR_YELLOW : COLOR_WHITE);
        snprintf(line, sizeof(line), "(%.8s = who made the radio)", mac);
        dl_add(line, COLOR_GRAY);
        unsigned ch = w->channel, mhz = ch == 14 ? 2484 : 2407 + 5 * ch;
        snprintf(line, sizeof(line), "Channel: %u (%u MHz)", ch, mhz);
        dl_add(line, COLOR_WHITE);
        snprintf(line, sizeof(line), "Security: %s", auth_name(w->auth));
        dl_add(line, COLOR_WHITE);
        snprintf(line, sizeof(line), "Signal: %d dBm", w->rssi);
        dl_add(line, COLOR_WHITE);
        if (cat != SIG_CAT_NONE)
            dl_add("Yellow = what the signature matched", COLOR_YELLOW);
        return;
    }

    const ble_scan_entry_t *b = &s_det.ble;
    if (b->adv_len == 0) {
        dl_add("No advert kept for this device yet.", COLOR_GRAY);
        return;
    }
    if (b->adv_full > b->adv_len)
        snprintf(line, sizeof(line),
                 "%s advert, first %u of %u bytes:", b->flags & BLE_ENTRY_CODED ? "Long-range" : "Extended", b->adv_len,
                 b->adv_full);
    else
        snprintf(line, sizeof(line), "%sdvert, %u bytes. Each line is one field:",
                 b->flags & BLE_ENTRY_CODED      ? "Long-range a"
                 : b->flags & BLE_ENTRY_EXTENDED ? "Extended a"
                                                 : "A",
                 b->adv_len);
    dl_add(line, COLOR_GRAY);
    bool any = false;
    size_t i = 0;
    while (i + 1 < b->adv_len) {
        uint8_t flen = b->adv[i];
        if (flen == 0 || i + flen >= b->adv_len)
            break;
        uint8_t type = b->adv[i + 1];
        fmt_ad_field(type, &b->adv[i + 2], flen - 1, line, sizeof(line));
        bool hit = ad_type_matches(type, want);
        any |= hit;
        dl_add(line, hit ? COLOR_YELLOW : COLOR_WHITE);
        i += flen + 1;
    }
    if (cat != SIG_CAT_NONE)
        dl_add(any ? "Yellow = what the signature matched" : "Matched on its address", COLOR_YELLOW);
}

/* DRONE page: what a drone says about itself over Remote ID. It arrives
 * in pieces, so lines appear as their message does. We have no GPS, so
 * positions are shown as coordinates, plus the one distance we can work
 * out: drone to pilot. */
static void detail_drone(void)
{
    const remoteid_t *r = &s_det.rid;
    char line[96], pos[28];
#define DRONE_LINE(color) dl_add(line, (color))

    snprintf(line, sizeof(line), "%s, %s",
             (r->have & REMOTEID_HAVE_ID) ? remoteid_ua_type_name(r->ua_type) : "Aircraft",
             (r->have & REMOTEID_HAVE_LOCATION) ? remoteid_status_name(r->status) : "waiting for its position");
    DRONE_LINE(r->status == 3 || r->status == 4 ? COLOR_RED : COLOR_WHITE);

    if (r->have & REMOTEID_HAVE_ID) {
        snprintf(line, sizeof(line), "%s: %s", remoteid_id_type_name(r->id_type), r->id[0] ? r->id : "(blank)");
        DRONE_LINE(COLOR_YELLOW);
    }
    if (r->have & REMOTEID_HAVE_LOCATION) {
        if (r->has_position) {
            remoteid_format_position(r->lat_e7, r->lon_e7, pos, sizeof(pos));
            snprintf(line, sizeof(line), "Drone: %s", pos);
        } else {
            snprintf(line, sizeof(line), "Drone: no position fix");
        }
        DRONE_LINE(COLOR_WHITE);
        size_t at = 0;
        line[0] = 0;
        if (r->height_m != REMOTEID_UNKNOWN)
            at += (size_t)snprintf(line + at, sizeof(line) - at, "%d m above %s  ", r->height_m,
                                   r->height_above_ground ? "ground" : "takeoff");
        if (r->speed_dms != REMOTEID_UNKNOWN && at < sizeof(line))
            at += (size_t)snprintf(line + at, sizeof(line) - at, "%d.%d m/s", r->speed_dms / 10, r->speed_dms % 10);
        if (r->heading_deg != REMOTEID_UNKNOWN && r->speed_dms > 0 && at < sizeof(line)) {
            static const char *const pt[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
            snprintf(line + at, sizeof(line) - at, " heading %s", pt[((r->heading_deg * 2 + 45) / 90) % 8]);
        }
        if (line[0])
            DRONE_LINE(COLOR_WHITE);
    }
    if (r->have & REMOTEID_HAVE_SYSTEM) {
        static const char *const where[4] = {"takeoff point", "live", "fixed point", ""};
        if (r->has_op_position) {
            remoteid_format_position(r->op_lat_e7, r->op_lon_e7, pos, sizeof(pos));
            snprintf(line, sizeof(line), "Pilot: %s", pos);
            DRONE_LINE(COLOR_MINT);
            int32_t d = r->has_position ? remoteid_distance_m(r->lat_e7, r->lon_e7, r->op_lat_e7, r->op_lon_e7) : -1;
            if (d >= 0)
                snprintf(line, sizeof(line), "  (%s) %ld m from the drone", where[r->op_location_type & 3], (long)d);
            else
                snprintf(line, sizeof(line), "  (%s)", where[r->op_location_type & 3]);
            DRONE_LINE(COLOR_MINT);
        } else {
            snprintf(line, sizeof(line), "Pilot: position not sent");
            DRONE_LINE(COLOR_GRAY);
        }
    }
    if (r->have & REMOTEID_HAVE_OPERATOR) {
        snprintf(line, sizeof(line), "Operator: %s", r->operator_id);
        DRONE_LINE(COLOR_WHITE);
    }
    if (r->have & REMOTEID_HAVE_SELF) {
        snprintf(line, sizeof(line), "Says: %s", r->description);
        DRONE_LINE(COLOR_WHITE);
    }
    char age[5];
    fmt_age(s_det.rid_age_ms, age);
    snprintf(line, sizeof(line), "Self-reported, unverified. Heard: %s", age);
    DRONE_LINE(COLOR_GRAY);
#undef DRONE_LINE
}

static void detail_tick(void)
{
    detail_refresh();
    int y0 = content_y0(), strip_y = DISPLAY_H - DET_STRIP_H;
    display_fill_rect(0, y0, content_w(), content_h(), COLOR_BLACK);

    /* Fixed header: icon, label, severity. */
    if (s_det.twin) {
        display_blit_sprite(art_find("icon_wifi"), 4, y0 + 2, 2);
        char name[24];
        snprintf(name, sizeof(name), "%.*s", (content_w() - 24 - 56) / (FONT_CELL_W * 2), s_det.ssid);
        if (s_det.deauth && !s_det.ssid[0]) /* not named yet: the end of its address */
            snprintf(name, sizeof(name), "..%02X:%02X:%02X", s_det.addr[3], s_det.addr[4], s_det.addr[5]);
        display_blit_text(4 + 16 + 4, y0 + 2, name, COLOR_WHITE, COLOR_BLACK, 2);
        bool ign = s_det.deauth ? deauth_ignored() : settings_ssid_ignored(s_det.ssid);
        const char *w = ign ? "IGNORED" : s_det.strong || s_det.deauth ? "ALERT" : "INFO";
        uint8_t wsc =
            SMALL_SCREEN && 24 + FONT_CELL_W * 2 * (int)(strlen(name) + strlen(w)) + 14 <= content_w() ? 2 : 1;
        display_blit_text(content_w() - FONT_CELL_W * wsc * (int)strlen(w) - 6, wsc == 2 ? y0 + 2 : y0 + 6, w,
                          ign                            ? COLOR_GRAY
                          : s_det.strong || s_det.deauth ? COLOR_RED
                                                         : COLOR_MED_PURPLE,
                          COLOR_BLACK, wsc);
    }
    bool wifi = s_det.radio == 'W';
    uint16_t cat = wifi ? s_det.wifi.category : s_det.ble.category;
    uint8_t conf = wifi ? s_det.wifi.confidence : s_det.ble.confidence;
    const sprite_t *icon = cat != SIG_CAT_NONE ? cat_icon(cat) : art_find(wifi ? "icon_wifi" : "icon_ble");
    char label[24];
    if (cat != SIG_CAT_NONE)
        snprintf(label, sizeof(label), "%s%s", sig_labels[cat], conf == SIG_CONF_LOW ? "?" : "");
    else
        snprintf(label, sizeof(label), "%s", wifi ? "Wi-Fi network" : "Bluetooth");
    if (!s_det.twin) {
        display_blit_sprite(icon, 4, y0 + 2, 2);
        display_blit_text(4 + 16 + 4, y0 + 2, label, COLOR_WHITE, COLOR_BLACK, 2);
    }
    if (cat != SIG_CAT_NONE && !s_det.twin) {
        static const char *const sev[] = {"INFO", "WARN", "ALERT"};
        const char *w = sev[sig_severities[cat] > 2 ? 2 : sig_severities[cat]];
        uint8_t wsc =
            SMALL_SCREEN && 24 + FONT_CELL_W * 2 * (int)(strlen(label) + strlen(w)) + 14 <= content_w() ? 2 : 1;
        display_blit_text(content_w() - FONT_CELL_W * wsc * (int)strlen(w) - 6, wsc == 2 ? y0 + 2 : y0 + 6, w,
                          sev_color(cat), COLOR_BLACK, wsc);
    }

    /* The page, as lines, from the scroll position. */
    s_dl_n = 0;
    s_dl_cols = (content_w() - 12) / (FONT_CELL_W * DET_SC);
    if (s_det.page == DET_PAGE_DEAUTH)
        detail_deauth();
    else if (s_det.page == DET_PAGE_TWIN)
        detail_twin();
    else if (s_det.page == DET_PAGE_INFO)
        detail_info();
    else if (s_det.page == DET_PAGE_DRONE)
        detail_drone();
    else
        detail_packet();
    int ty0 = y0 + DET_HEADER_H, visible = (strip_y - 2 - ty0) / DET_LH;
    int max_scroll = s_dl_n > visible ? s_dl_n - visible : 0;
    if (s_det.scroll > max_scroll)
        s_det.scroll = max_scroll;
    s_det.lines_n = s_dl_n;
    s_det.visible = visible;
    for (int i = 0; i < visible && s_det.scroll + i < s_dl_n; i++)
        display_blit_text(4, ty0 + i * DET_LH, s_dl[s_det.scroll + i].text, s_dl[s_det.scroll + i].color, COLOR_BLACK,
                          DET_SC);
    if (max_scroll) { /* scroll bar down the right-hand edge */
        int track = visible * DET_LH, x = content_w() - 4;
        display_fill_rect(x, ty0, 3, track, COLOR_DKGRAY);
        int th = track * visible / s_dl_n, ty = ty0 + (track - th) * s_det.scroll / max_scroll;
        display_fill_rect(x, ty, 3, th, COLOR_WHITE);
    }
    bool more = s_det.scroll < max_scroll;

    /* Action strip: tappable, and a legend for the buttons. */
    bool mine = s_det.deauth ? deauth_ignored()
                : s_det.twin ? settings_ssid_ignored(s_det.ssid)
                             : behaviour_is_mine(s_det.addr);
    char l0[16], l1[20];
    if (more)
        snprintf(l0, sizeof(l0), "bot: more");
    else if (s_det.twin)
        snprintf(l0, sizeof(l0), "bot: top");
    else
        snprintf(l0, sizeof(l0), "bot:%s", detail_page_name(detail_next_page(s_det.page)));
    snprintf(l1, sizeof(l1), "hold top:%s", mine ? "UNIGNORE" : "IGNORE");
    const char *labels[3] = {l0, l1, "hold bot:BACK"};
    if (SMALL_SCREEN) {
        snprintf(l0, sizeof(l0), "%s",
                 more         ? "more"
                 : s_det.twin ? "top"
                              : detail_page_name(detail_next_page(s_det.page)));
        snprintf(l1, sizeof(l1), "%s", mine ? "UNIGNORE" : "IGNORE");
        int hw = content_w() / 2;
        for (int i = 0; i < 2; i++) {
            int x = i * hw, w = i == 1 ? content_w() - x : hw, tw = FONT_CELL_W * 2 * (int)strlen(labels[i]);
            display_fill_rect(x + 1, strip_y, w - 2, DET_STRIP_H, COLOR_MED_PURPLE);
            display_blit_text(x + (w - tw) / 2, strip_y + 2, labels[i], COLOR_WHITE, COLOR_MED_PURPLE, 2);
        }
    }
    int bw = content_w() / 3;
    for (int i = 0; i < 3 && !SMALL_SCREEN; i++) {
        int x = i * bw, w = i == 2 ? content_w() - x : bw;
        display_fill_rect(x + 1, strip_y, w - 2, DET_STRIP_H, COLOR_MED_PURPLE);
        int tw = FONT_CELL_W * (int)strlen(labels[i]);
        display_blit_text(x + (w - tw) / 2, strip_y + 4, labels[i], COLOR_WHITE, COLOR_MED_PURPLE, 1);
    }

    if (s_det.confirm && SMALL_SCREEN) {
        small_question(mine         ? "Stop ignoring it?"
                       : s_det.twin ? "Ignore this network?"
                                    : "Ignore this device?",
                       mine           ? "It can raise alerts again."
                       : s_det.deauth ? "It won't raise alerts."
                       : s_det.twin   ? "Its name won't raise twin alerts."
                                      : "It won't raise alerts or follow alarms.");
    } else if (s_det.confirm) { /* the ignore question, over the page */
        int bw2 = content_w() - 24, bh = FONT_CELL_H * 6 + 16, bx = 12, by = y0 + (strip_y - y0 - bh) / 2;
        display_fill_rect(bx - 2, by - 2, bw2 + 4, bh + 4, COLOR_WHITE);
        display_fill_rect(bx, by, bw2, bh, COLOR_NAVY);
        const char *q = mine ? "Stop ignoring it?" : s_det.twin ? "Ignore this network?" : "Ignore this device?";
        display_blit_text(bx + (bw2 - FONT_CELL_W * 2 * (int)strlen(q)) / 2, by + 6, q, COLOR_WHITE, COLOR_NAVY, 2);
        const char *sub = mine           ? "It can raise alerts again."
                          : s_det.deauth ? "It won't raise alerts."
                          : s_det.twin   ? "Its name won't raise twin alerts."
                                         : "It won't raise alerts or follow alarms.";
        display_blit_text(bx + (bw2 - FONT_CELL_W * (int)strlen(sub)) / 2, by + 6 + FONT_CELL_H * 2 + 6, sub,
                          COLOR_LAVENDER, COLOR_NAVY, 1);
        int half = bw2 / 2, yb = by + bh - FONT_CELL_H * 2 - 6;
        display_fill_rect(bx + 4, yb, half - 8, FONT_CELL_H * 2 + 2, COLOR_DKGRAY);
        display_fill_rect(bx + half + 4, yb, half - 8, FONT_CELL_H * 2 + 2, COLOR_RED);
        const char *no = "hold bottom: no", *yes = "hold top: yes";
        display_blit_text(bx + 4 + (half - 8 - FONT_CELL_W * (int)strlen(no)) / 2, yb + 5, no, COLOR_WHITE,
                          COLOR_DKGRAY, 1);
        display_blit_text(bx + half + 4 + (half - 8 - FONT_CELL_W * (int)strlen(yes)) / 2, yb + 5, yes, COLOR_WHITE,
                          COLOR_RED, 1);
    }

    draw_status(SMALL_SCREEN && s_det.confirm  ? "hold top: yes"
                : s_det.deauth                 ? "DEAUTH FLOOD"
                : s_det.twin                   ? (s_det.has_twin ? "EVIL TWIN?" : "WI-FI NEWS")
                : s_det.page == DET_PAGE_INFO  ? "WHAT IS THIS?"
                : s_det.page == DET_PAGE_DRONE ? "DRONE REMOTE ID"
                                               : "WHAT IT SENT",
                COLOR_DKGRAY);
    draw_bar(bar_index(s_det.from));
    display_flush();
}

static void detail_back(void)
{
    int keep = s_list_sel; /* come back to the row we left (list_reselect() finds it if it moved) */
    screen_switch(s_det.from);
    s_list_sel = keep;
    s_reselect.pending = true;
}

/* Tap bottom: the next screenful, or the next page at the end. Tap top:
 * back the same way, landing at the end of the previous page. */
static void detail_scroll(bool down)
{
    int step = s_det.visible > 1 ? s_det.visible - 1 : 1; /* keep a line of context */
    if (down) {
        if (s_det.scroll + s_det.visible < s_det.lines_n) {
            s_det.scroll += step;
        } else {
            s_det.page = detail_next_page(s_det.page);
            s_det.scroll = 0;
        }
    } else if (s_det.scroll > 0) {
        s_det.scroll = s_det.scroll > step ? s_det.scroll - step : 0;
    } else {
        s_det.page = detail_prev_page(s_det.page);
        s_det.scroll = DET_LINES_MAX; /* clamped to the last screenful when drawn */
    }
}

static void detail_input(const input_event_t *ev)
{
    if (s_det.confirm) { /* "ignore this device?": hold top / YES = yes (hold bottom is back, below) */
        bool yes = ev->touch ? is_tap(ev) && ev->x >= content_w() / 2 : ev->evt == BTN_EVT_LONG && ev->id == BTN_UP;
        bool no = ev->touch && is_tap(ev) && ev->x < content_w() / 2;
        if (yes && s_det.twin && s_det.ssid[0])
            toggle_ignore_ssid(s_det.ssid);
        else if (yes && s_det.deauth) /* not named: by its address */
            toggle_ignore_addr(s_det.addr, SIG_CAT_NONE);
        else if (yes)
            toggle_ignore_addr(s_det.addr, s_det.radio == 'W' ? s_det.wifi.category : s_det.ble.category);
        if (yes || no)
            s_det.confirm = false;
        return;
    }
    if (ev->touch) {
        int strip_y = DISPLAY_H - DET_STRIP_H;
        if (!is_tap(ev))
            return;
        if (ev->y < strip_y - 4) { /* the text: lower half scrolls down, upper half up */
            detail_scroll(ev->y >= (content_y0() + DET_HEADER_H + strip_y) / 2);
            return;
        }
        int action = ev->x / (content_w() / 3); /* 0 = more / other page, 1 = ignore, 2 = back */
        if (action == 0)
            detail_scroll(true);
        else if (action == 1)
            s_det.confirm = true;
        else
            detail_back();
        return;
    }
    if (ev->evt == BTN_EVT_LONG && ev->id == BTN_UP)
        s_det.confirm = true;
    else if (is_tap(ev))
        detail_scroll(ev->id == BTN_DOWN);
}

/* ---------- SETTINGS ----------
 * Turning experimental deauth detection on the first time shows what it
 * can't do, and needs hold top (or ENABLE) to confirm.
 */

enum { SET_TIMEOUT, SET_CHARACTER, SET_STAKEOUT, SET_TOUR, SET_RADIOS, SET_DEAUTH, SET_IGNORED, SET_ABOUT, SET_COUNT };

static bool s_set_confirm_deauth; /* the experimental notice is showing */
static bool s_set_about;          /* the About page is showing */
static int s_set_row;             /* the row SETTINGS reopens on: the last one you were on */
static int s_set_row_h = 1;       /* for touch hit-testing */
static int s_set_top;             /* first row shown, where they don't all fit (v1.1) */
static bool s_tour_active;        /* (defined with the tour, below) */

static void set_enter(void)
{
    s_list_sel = s_set_row;
    s_set_confirm_deauth = false;
    s_set_about = false;
}

/* One centred line, at scale 2 if it fits (and the screen is tall enough
 * for every line at 2: the S3; the v1.1 lays its page out to fit), else 1.
 * Returns the next y. */
static int about_line(int y, const char *txt, uint16_t fg)
{
    bool tall = SMALL_SCREEN || content_h() >= 140;
    uint8_t sc = tall && FONT_CELL_W * 2 * (int)strlen(txt) <= content_w() - 8 ? 2 : 1;
    display_blit_text((content_w() - FONT_CELL_W * sc * (int)strlen(txt)) / 2, y, txt, fg, COLOR_BLACK, sc);
    return y + FONT_CELL_H * sc + 4;
}

/* About: what this is, which version, who made it, the licence and where
 * the source is. */
static void set_draw_about(void)
{
    char ver[48];
    snprintf(ver, sizeof(ver), "version %s", esp_app_get_description()->version);
    display_fill_rect(0, content_y0(), content_w(), content_h(), COLOR_BLACK);
    int y = content_y0() + (SMALL_SCREEN ? 4 : 6);
    y = about_line(y, "fish-n-chips", COLOR_CYAN);
    y = about_line(y, ver, COLOR_WHITE);
    y = about_line(y, "by " FNC_AUTHOR, COLOR_HOT_PINK);
    if (SMALL_SCREEN) { /* the nickname without "aka" fits at 2x; the address on one line */
        y = about_line(y, FNC_AUTHOR_NICK, COLOR_LAVENDER);
        y = about_line(y, "GPL-3.0-or-later", COLOR_WHITE);
        about_line(y, "github.com/nekosoft/fish-n-chips", COLOR_MINT);
    } else {
        y = about_line(y, "aka " FNC_AUTHOR_NICK, COLOR_LAVENDER);
        y = about_line(y, "GPL-3.0-or-later", COLOR_WHITE);
        y = about_line(y, "github.com/nekosoft/", COLOR_MINT);
        about_line(y, "fish-n-chips", COLOR_MINT);
    }
    draw_status("hold bottom: back", COLOR_DKGRAY);
    draw_bar(bar_index(SCR_SETTINGS));
    display_flush();
}

/* Experimental deauth detection: what it is and what it can't do, before it
 * starts. */
static void set_draw_notice(void)
{
    display_fill_rect(0, content_y0(), content_w(), content_h(), COLOR_BLACK);
    if (SMALL_SCREEN) { /* 2x, a heading and five lines; the status bar says how to answer */
        int y = content_y0() + 4;
        display_blit_text(6, y, "Experimental!", COLOR_YELLOW, COLOR_BLACK, 2);
        draw_wrapped_on(6, y + FONT_CELL_H * 2 + 4,
                        "Untested: may miss floods or false-alarm. Best with Radios on Wi-Fi only.",
                        (content_w() - 12) / (FONT_CELL_W * 2), 5, COLOR_WHITE, COLOR_BLACK, 2);
        draw_status("hold top: yes", COLOR_DKGRAY);
        draw_bar(bar_index(SCR_SETTINGS));
        display_flush();
        return;
    }
    static const char *const lines[] = {
        "Deauth detection is EXPERIMENTAL.",
        "It is untested against real attacks: it",
        "can miss a flood, or alert on a busy network.",
        "It listens to Wi-Fi management frames and",
        "sends nothing. It works best with Radios",
        "on Wi-Fi only: then it also hops channels",
        "between scans.",
    };
    int y = content_y0() + 4;
    for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); i++, y += FONT_CELL_H + 4)
        display_blit_text(6, y, lines[i], i == 0 ? COLOR_YELLOW : COLOR_WHITE, COLOR_BLACK, 1);
    /* Answer buttons: touch the left / right half, or hold bottom / top. */
    int by = DISPLAY_H - FONT_CELL_H * 2 - 10, half = content_w() / 2;
    display_fill_rect(4, by, half - 8, FONT_CELL_H * 2 + 6, COLOR_DKGRAY);
    display_fill_rect(half + 4, by, half - 8, FONT_CELL_H * 2 + 6, COLOR_RED);
    display_blit_text(4 + (half - 8 - 6 * FONT_CELL_W * 2) / 2, by + 3, "CANCEL", COLOR_WHITE, COLOR_DKGRAY, 2);
    display_blit_text(half + 4 + (half - 8 - 6 * FONT_CELL_W * 2) / 2, by + 3, "ENABLE", COLOR_WHITE, COLOR_RED, 2);
    draw_status("top: yes  bottom: no", COLOR_DKGRAY);
    draw_bar(bar_index(SCR_SETTINGS));
    display_flush();
}

/* Save the deauth setting and apply it at once (it only listens while
 * Wi-Fi does). */
static void set_deauth(bool on)
{
    settings_set_deauth(on);
    scanner_set_deauth(on);
}

static void set_tick(void)
{
    if (s_set_confirm_deauth) {
        set_draw_notice();
        return;
    }
    if (s_set_about) {
        set_draw_about();
        return;
    }
    const settings_t *st = settings_get();
    char rows[SET_COUNT][40];
    uint16_t to = SETTINGS_TIMEOUTS_S[st->screen_timeout];
    char to_txt[8];
    if (to == 0)
        snprintf(to_txt, sizeof(to_txt), "never");
    else if (to < 60)
        snprintf(to_txt, sizeof(to_txt), "%us", (unsigned)to);
    else
        snprintf(to_txt, sizeof(to_txt), "%um", (unsigned)(to / 60));
    /* Label, padded, then the value: 15 + 6 chars, or 10 + 6 on the v1.1 so
     * its rows fit at 2x. */
    const int lw = SMALL_SCREEN ? 10 : 15;
    snprintf(rows[SET_TIMEOUT], sizeof(rows[0]), "%-*s%6s", lw, SMALL_SCREEN ? "Timeout" : "Screen timeout", to_txt);
    snprintf(rows[SET_CHARACTER], sizeof(rows[0]), "%-*s%6s", lw, "Character", SETTINGS_CHARACTER_NAMES[st->character]);
    snprintf(rows[SET_STAKEOUT], sizeof(rows[0]), "%s", SMALL_SCREEN ? "Surveillance >" : "Start surveillance >");
    snprintf(rows[SET_TOUR], sizeof(rows[0]), "Take the tour >");
    /* "Wi-Fi only" is wider than the other values: a narrower label. */
    snprintf(rows[SET_RADIOS], sizeof(rows[0]), "%-*s%*s", SMALL_SCREEN ? 6 : 11, "Radios", 10,
             SETTINGS_RADIOS_NAMES[st->radios < RADIOS_COUNT ? st->radios : RADIOS_OFF]);
    snprintf(rows[SET_DEAUTH], sizeof(rows[0]), "%-*s%6s", lw, SMALL_SCREEN ? "Deauth exp" : "Deauth (exp)",
             st->deauth ? "on" : "off");
    snprintf(rows[SET_IGNORED], sizeof(rows[0]), "Ignored (%u) >", (unsigned)settings_mine_count());
    snprintf(rows[SET_ABOUT], sizeof(rows[0]), "About >");

    if (s_list_sel >= SET_COUNT || s_list_sel < 0)
        s_list_sel = 0;
    s_set_row = s_list_sel;
    /* Rows are 21 chars + margin: scale 2 where 22 cols fit beside the rail
     * (S3: 23). The v1.1's rows are 16 chars, at 2x too, and scroll. */
    const uint8_t sc = SMALL_SCREEN || content_w() / (FONT_CELL_W * 2) >= 22 ? 2 : 1;
    int row_h = SMALL_SCREEN ? FONT_CELL_H * sc + 6 : FONT_CELL_H * sc + 8;
    int shown = SET_COUNT;
    if (SMALL_SCREEN) { /* a window of rows that keeps the selected one in view */
        shown = (content_h() - 4) / row_h;
        if (s_tour_active) /* the tour's panel sits below: keep the row it talks about on top */
            s_set_top = s_list_sel;
        if (s_list_sel < s_set_top)
            s_set_top = s_list_sel;
        if (s_list_sel >= s_set_top + shown)
            s_set_top = s_list_sel - shown + 1;
    } else if (row_h * SET_COUNT > content_h() - 4) { /* squeeze rows that don't fit */
        row_h = (content_h() - 4) / SET_COUNT;
    }
    s_set_row_h = row_h;
    display_fill_rect(0, content_y0(), content_w(), content_h(), COLOR_BLACK);
    for (int i = s_set_top; i < s_set_top + shown && i < SET_COUNT; i++) {
        int y = content_y0() + 4 + (i - s_set_top) * row_h;
        uint16_t bg = i == s_list_sel ? COLOR_BLUE : COLOR_BLACK;
        display_fill_rect(0, y, content_w(), row_h, bg);
        char line[48];
        snprintf(line, sizeof(line), "%.*s", content_w() / (FONT_CELL_W * sc) - 1, rows[i]);
        /* Rows that do something (rather than hold a value) are cyan. */
        bool action = i == SET_STAKEOUT || i == SET_TOUR || i == SET_IGNORED || i == SET_ABOUT;
        uint16_t fg = action && i != s_list_sel ? COLOR_CYAN : COLOR_WHITE;
        display_blit_text(4, y + (row_h - FONT_CELL_H * sc) / 2, line, fg, bg, sc);
    }
    if (shown < SET_COUNT) { /* scroll bar down the right-hand edge */
        int track = shown * row_h, x = content_w() - 4, y = content_y0() + 4;
        display_fill_rect(x, y, 3, track, COLOR_DKGRAY);
        display_fill_rect(x, y + track * s_set_top / SET_COUNT, 3, track * shown / SET_COUNT, COLOR_WHITE);
    }
    draw_status(s_list_sel == SET_STAKEOUT || s_list_sel == SET_TOUR   ? "hold top: start"
                : s_list_sel == SET_IGNORED || s_list_sel == SET_ABOUT ? "hold top: open"
                                                                       : "hold top: change",
                COLOR_DKGRAY);
    draw_bar(bar_index(SCR_SETTINGS));
    display_flush();
}

static void set_input(const input_event_t *ev)
{
    if (s_set_about) { /* a tap anywhere or hold top closes it; hold bottom is back */
        if (is_tap(ev) || (ev->evt == BTN_EVT_LONG && ev->id == BTN_UP))
            s_set_about = false;
        return;
    }
    if (s_set_confirm_deauth) { /* hold top / ENABLE = turn it on; hold bottom is back (cancel) */
        if (ev->touch ? is_tap(ev) && ev->x >= content_w() / 2 : ev->evt == BTN_EVT_LONG && ev->id == BTN_UP)
            set_deauth(true);
        if (ev->touch ? is_tap(ev) : ev->evt == BTN_EVT_LONG && ev->id == BTN_UP)
            s_set_confirm_deauth = false;
        return;
    }
    if (ev->touch) { /* tap a row: select it and change it */
        if (!is_tap(ev))
            return;
        int i = s_set_top + (ev->y - content_y0() - 4) / s_set_row_h;
        if (ev->y < content_y0() + 4 || i >= SET_COUNT)
            return;
        s_list_sel = i;
    } else if (is_tap(ev)) { /* down (bottom) / up (top), wrapping */
        s_list_sel = (s_list_sel + (ev->id == BTN_DOWN ? 1 : SET_COUNT - 1)) % SET_COUNT;
        return;
    } else if (!(ev->evt == BTN_EVT_LONG && ev->id == BTN_UP)) {
        return; /* hold top changes the row */
    }
    switch (s_list_sel) {
    case SET_TIMEOUT:
        settings_cycle_screen_timeout();
        break;
    case SET_CHARACTER:
        settings_cycle_character();
        break;
    case SET_STAKEOUT:
        screen_switch(SCR_STAKEOUT);
        break;
    case SET_TOUR:
        tour_start();
        break;
    case SET_RADIOS: { /* off -> on -> Wi-Fi only -> BT only -> off, at once */
        radios_t r = (radios_t)((settings_get()->radios + 1) % RADIOS_COUNT);
        settings_set_radios(r);
        scanner_set_radios(RADIOS_WIFI_ON(r), RADIOS_BT_ON(r));
        break;
    }
    case SET_DEAUTH: /* on shows the experimental notice the first time */
        if (!settings_get()->deauth && !settings_get()->deauth_seen)
            s_set_confirm_deauth = true;
        else
            set_deauth(!settings_get()->deauth);
        break;
    case SET_IGNORED:
        screen_switch(SCR_IGNORED);
        break;
    case SET_ABOUT:
        s_set_about = true;
        break;
    }
}

/* ---------- SURVEILLANCE: gone fishing ----------
 * For long runs on the battery. The screen sits dim on a night-time pond
 * with a bobber, redrawn once a second. Something serious that appears (what
 * wakes the screen elsewhere, a new behaviour alert included) is a catch:
 * full brightness, the fish on the hook, what it is and a line about it, for
 * STAKE_CATCH_MS. Something notable is a nibble: the bobber twitches and
 * names it, and the screen stays dim. The run (time, catches, battery) is
 * saved every STAKE_SAVE_MS, so the next boot can say how long the battery
 * lasted, and the mode itself survives a restart.
 *
 * Tap (button or touch): peek at full brightness, or put a catch away.
 * Hold (either button, or a long touch): reel in, back to HOME. */

#define STAKE_DIM_PCT    3                /* backlight while waiting */
#define STAKE_CATCH_MS   (30 * 1000)      /* a catch stays up this long */
#define STAKE_PEEK_MS    (10 * 1000)      /* full brightness after a tap */
#define STAKE_NIBBLE_MS  (15 * 1000)      /* a nibble shows this long */
#define STAKE_DRAW_TICKS 10               /* while dim: redraw once a second */
#define STAKE_SAVE_MS    (10 * 60 * 1000) /* save the run record this often */
#define STAKE_SKY        0x0000
#define STAKE_WATER      0x0848 /* very dark blue */
#define STAKE_RIPPLE     0x190E
#define STAKE_LINE       0x4208

static struct {
    uint32_t start_ms, last_save_ms, catch_until, peek_until, nibble_until;
    uint32_t tick;
    uint16_t catches, nibbles;
    uint16_t shown; /* catches put on screen so far: the "#n" */
    uint8_t backlight;
    bool redraw;
    bool have_catch;
    sighting_t caught, nibble; /* the one on screen (or the last), the latest nibble */
    sighting_t queue[4];       /* caught together, waiting their turn */
    size_t queue_n;
    const char *flavour; /* the line shown with the catch */
    settings_run_t prev; /* the run record from before this run */
} s_stake;

/* What the catch card says, by the signature's icon (or behaviour alert).
 * One is picked at random per catch. */
static const struct {
    const char *icon;
    const char *lines[3];
} s_flavour[] = {
    {"camera",
     {"A camera on the reef. Smile, you're the bait.", "Something with a lens is watching the water.",
      "Hooked a camera. It was probably filming us first."}},
    {"glasses",
     {"Camera glasses! Someone nearby can record with a blink.", "Eyes on a face, lens on the eyes: smart glasses.",
      "Hooked some spectacles. They might be recording you."}},
    {"bodycam",
     {"A body camera swam by. Police or security kit nearby.", "Hooked a badge cam. Best behaviour, everyone.",
      "Police gear on the line: body cam, Taser or dock."}},
    {"flock",
     {"Plate reader on the line. It logs every car that passes.", "Caught a Flock: it never forgets a number plate.",
      "A licence-plate camera is fishing for cars nearby."}},
    {"drone",
     {"Something is flying over the pond: a drone.", "Hooked a drone. Look up!",
      "A drone is broadcasting its ID nearby."}},
    {"hacktool",
     {"A hacker's multitool took the bait.", "Hacking kit in the water. Probably just someone having fun.",
      "Caught a radio toolkit. Watch your phone for odd popups."}},
    {"skimmer",
     {"A Bluetooth serial board. Fine in a gadget, not in a card reader.",
      "Caught a cheap serial module. Check the card reader before you pay."}},
    {"car", {"A vehicle modem cruised past: police car, bus or van.", "Something with wheels and an LTE router."}},
    {"wifi", {"A suspicious network surfaced.", "Something odd on the Wi-Fi line."}},
};
static const char *const s_flavour_tag[] = {
    "A tracker has been swimming with you. Check bags, pockets and coat.",
    "This tag won't leave your side. If it isn't yours, look for it.",
    "Something is tailing you: same tracker, minutes on end.",
};
static const char *const s_flavour_spam[] = {
    "A shoal of fake pairing popups. Someone is spamming Bluetooth.",
    "Popup flood! A Flipper or an app is spamming phones nearby.",
};
static const char *const s_flavour_twin[] = {
    "Two networks, one name. It could be an evil twin fishing for logins.",
    "A twin network surfaced. Don't take that bait.",
};
static const char *const s_flavour_deauth[] = {
    "Someone is knocking devices off a Wi-Fi network nearby.",
    "A deauth flood: phones and laptops are being kicked off the Wi-Fi.",
};

#define PICK(arr) ((arr)[esp_random() % (sizeof(arr) / sizeof((arr)[0]))])

static const char *stake_flavour(const sighting_t *c)
{
    if (c->beh && c->kind == BEH_ALERT_BLE_SPAM)
        return PICK(s_flavour_spam);
    if (c->beh && c->kind == BEH_ALERT_EVIL_TWIN)
        return PICK(s_flavour_twin);
    if (c->beh && c->kind == BEH_ALERT_DEAUTH)
        return PICK(s_flavour_deauth);
    if ((c->beh && c->kind == BEH_ALERT_FOLLOWING) || sig_is_tracker[c->cat])
        return PICK(s_flavour_tag);
    for (size_t i = 0; i < sizeof(s_flavour) / sizeof(s_flavour[0]); i++)
        if (strcmp(s_flavour[i].icon, sig_icons[c->cat]) == 0) {
            size_t n = 0;
            while (n < 3 && s_flavour[i].lines[n])
                n++;
            return s_flavour[i].lines[esp_random() % n];
        }
    return "Something fishy just surfaced.";
}

static const sprite_t *stake_icon(const sighting_t *c)
{
    if (c->beh && c->kind == BEH_ALERT_BLE_SPAM)
        return art_find("icon_ble");
    if (c->beh && (c->kind == BEH_ALERT_EVIL_TWIN || c->kind == BEH_ALERT_DEAUTH))
        return art_find("icon_wifi");
    return cat_icon(c->cat);
}

/* "3h12m", "12m". */
static void fmt_duration(uint32_t minutes, char *out, size_t sz)
{
    if (minutes >= 60)
        snprintf(out, sz, "%luh%02lum", (unsigned long)(minutes / 60), (unsigned long)(minutes % 60));
    else
        snprintf(out, sz, "%lum", (unsigned long)minutes);
}

static void draw_line(int x0, int y0, int x1, int y1, uint16_t c)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        display_pixel(x0, y0, c);
        if (x0 == x1 && y0 == y1)
            break;
        int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

static void stake_save(void)
{
    settings_run_t run = {
        .minutes = (uint16_t)((now_ms32() - s_stake.start_ms) / 60000u),
        .catches = s_stake.catches,
        .battery = (uint8_t)battery_percent(),
    };
    settings_save_run(&run);
    s_stake.last_save_ms = now_ms32();
}

static void stake_enter(void)
{
    if (!settings_get()->stakeout)
        settings_set_stakeout(true);
    memset(&s_stake, 0, sizeof(s_stake));
    s_stake.prev = *settings_run();
    s_stake.start_ms = s_stake.last_save_ms = now_ms32();
    s_stake.redraw = true;
    ESP_LOGI(TAG, "surveillance: line in the water");
}

static void stake_leave(void)
{
    stake_save();
    settings_set_stakeout(false);
    display_backlight(BACKLIGHT_ON);
    ESP_LOGI(TAG, "surveillance: reeled in after %u min, %u caught, %u nibbles",
             (unsigned)((now_ms32() - s_stake.start_ms) / 60000u), s_stake.catches, s_stake.nibbles);
}

/* Put the next waiting catch on screen. */
static void stake_show_next(uint32_t now)
{
    s_stake.caught = s_stake.queue[0];
    memmove(&s_stake.queue[0], &s_stake.queue[1], --s_stake.queue_n * sizeof(s_stake.queue[0]));
    s_stake.have_catch = true;
    s_stake.shown++;
    s_stake.flavour = stake_flavour(&s_stake.caught);
    s_stake.catch_until = now + STAKE_CATCH_MS;
    s_stake.redraw = true;
}

#ifdef FNC_DEMO_CATCHES
/* Bench demo, off unless built with -DFNC_DEMO_CATCHES: in surveillance
 * mode, plays one catch of each kind (and a nibble) so every card can be
 * checked without the real thing. The next starts 5 s after the last one is
 * put away or times out. Nothing is transmitted. Never ship it. */
static const struct {
    bool beh, nibble, with_next; /* with_next: arrives together with the next one */
    beh_alert_kind_t kind;
    sig_category_t cat;
    int8_t rssi;
    const char *label; /* behaviour alerts: as fmt_alert() would say it */
} s_demo[] = {
    {false, false, false, 0, SIG_CAT_RING, -58, NULL},
    {false, false, false, 0, SIG_CAT_META_GLASSES, -49, NULL},
    {false, false, false, 0, SIG_CAT_AXON, -63, NULL},
    {false, false, false, 0, SIG_CAT_FLOCK, -71, NULL},
    {false, false, false, 0, SIG_CAT_DRONE_RID, -77, NULL},
    {false, false, false, 0, SIG_CAT_FLIPPER, -44, NULL},
    {false, false, false, 0, SIG_CAT_BLE_SERIAL, -52, NULL},
    {true, false, false, BEH_ALERT_FOLLOWING, SIG_CAT_AIRTAG, -61, "21m Apple away!"},
    {true, false, false, BEH_ALERT_BLE_SPAM, SIG_CAT_NONE, 0, "BLE SPAM x12!"},
    {true, false, false, BEH_ALERT_EVIL_TWIN, SIG_CAT_NONE, 0, "TWIN! CafeFreeWiFi"},
    {false, false, true, 0, SIG_CAT_GENETEC, -66, NULL},
    {false, false, false, 0, SIG_CAT_VERKADA, -73, NULL},
    {false, true, false, 0, SIG_CAT_TILE, -68, NULL},
};
static size_t s_demo_i;
static uint32_t s_demo_next;

static void demo_sighting(size_t i, sighting_t *c, uint32_t now)
{
    sighting_of(c, s_demo[i].cat, s_demo[i].rssi, now);
    if (s_demo[i].beh) {
        c->beh = true;
        c->kind = s_demo[i].kind;
        snprintf(c->label, sizeof(c->label), "%s", s_demo[i].label);
    }
}

static void demo_step(uint32_t now)
{
    if ((int32_t)(s_demo_next - now) > 0 || s_stake.queue_n || (int32_t)(s_stake.catch_until - now) > 0)
        return;
    if (!s_demo_next) { /* give the pond a moment first */
        s_demo_next = now + 5000;
        return;
    }
    size_t i = s_demo_i, n = sizeof(s_demo) / sizeof(s_demo[0]);
    sighting_t c;
    demo_sighting(i, &c, now);
    if (s_demo[i].nibble) {
        s_stake.nibble = c;
        s_stake.nibbles++;
        s_stake.nibble_until = now + STAKE_NIBBLE_MS;
        ESP_LOGW(TAG, "DEMO %u/%u: nibble %s", (unsigned)(i + 1), (unsigned)n, c.label);
    } else {
        do {
            demo_sighting(i, &c, now);
            s_stake.queue[s_stake.queue_n++] = c;
            s_stake.catches++;
            ESP_LOGW(TAG, "DEMO %u/%u: catch %s", (unsigned)(i + 1), (unsigned)n, c.label);
        } while (s_demo[i].with_next && ++i < n);
        stake_show_next(now);
    }
    s_demo_i = (i + 1) % n;
    s_demo_next = now + (s_demo[i].nibble ? STAKE_NIBBLE_MS : 0) + 5000;
}
#endif

/* After every assessment while in surveillance mode. */
static void stake_assessed(void)
{
    uint32_t now = now_ms32();
    size_t cap = sizeof(s_stake.queue) / sizeof(s_stake.queue[0]);
    for (size_t i = 0; i < s_seen.fresh_n; i++) {
        s_stake.catches++;
        ESP_LOGW(TAG, "surveillance: caught %s", s_seen.fresh[i].label);
        if (s_stake.queue_n < cap)
            s_stake.queue[s_stake.queue_n++] = s_seen.fresh[i];
    }
    if (s_stake.queue_n && (int32_t)(s_stake.catch_until - now) <= 0)
        stake_show_next(now);
    if (s_seen.new_notable) {
        s_stake.nibble = s_seen.newest_notable;
        s_stake.nibbles++;
        s_stake.nibble_until = now + STAKE_NIBBLE_MS;
        ESP_LOGI(TAG, "surveillance: nibble from %s (%d dBm)", s_stake.nibble.label, s_stake.nibble.rssi);
    }
    if (now - s_stake.last_save_ms >= STAKE_SAVE_MS)
        stake_save();
#ifdef FNC_DEMO_CATCHES
    demo_step(now);
#endif
}

/* The pond at night: dim, mostly black, a bobber on the water. */
static void stake_draw_wait(uint32_t now)
{
    int y_w = DISPLAY_H * 55 / 100; /* waterline */
    int sc = DISPLAY_H >= 160 ? 3 : 2;
    bool nibbling = (int32_t)(s_stake.nibble_until - now) > 0;
    uint32_t t = s_stake.tick / STAKE_DRAW_TICKS; /* seconds-ish */

    display_fill_rect(0, 0, DISPLAY_W, y_w, STAKE_SKY);
    display_fill_rect(0, y_w, DISPLAY_W, DISPLAY_H - y_w, STAKE_WATER);
    for (size_t i = 0; i < sizeof(s_stars) / sizeof(s_stars[0]); i++)
        if (s_stars[i].x > 500) /* right half only: the text lives on the left */
            display_pixel(s_stars[i].x * DISPLAY_W / 1000, s_stars[i].y * y_w / 1000, COLOR_DKGRAY);

    /* Bobber: floats with its white half under water; a nibble dips it. */
    int bw = BOBBER_W * sc, bx = DISPLAY_W * 70 / 100;
    int by = y_w - 4 * sc + (nibbling ? ((t & 1) ? 3 * sc : 0) : (int)(t & 1));
    draw_line(DISPLAY_W - 1, 0, bx + bw / 2, by, STAKE_LINE);
    display_blit_sprite(&bobber_sprite, bx, by, (uint8_t)sc);
    int ring = nibbling ? 2 + (int)(t % 3) : 1;
    for (int r = 1; r <= ring; r++)
        display_hline(bx - r * 2 * sc, y_w + r * sc, bw + r * 4 * sc, STAKE_RIPPLE);

    /* The numbers, top left, at 2x so they read at a glance in the dim. */
    const int tsc = 2, lh = FONT_CELL_H * tsc + 2, cols = (DISPLAY_W - 8) / (FONT_CELL_W * tsc);
    char dur[12], line[48];
    int x = 4, y = 4;
    fmt_duration((now - s_stake.start_ms) / 60000u, dur, sizeof(dur));
    snprintf(line, sizeof(line), "SURVEILLANCE %s", dur);
    display_blit_text(x, y, line, COLOR_WHITE, STAKE_SKY, tsc);
    y += lh;
    snprintf(line, sizeof(line), "%u caught, %u nibble%s", s_stake.catches, s_stake.nibbles,
             s_stake.nibbles == 1 ? "" : "s");
    line[cols] = 0;
    display_blit_text(x, y, line, COLOR_LAVENDER, STAKE_SKY, tsc);
    y += lh;
    char bat[8];
    battery_text(bat, sizeof(bat));
    snprintf(line, sizeof(line), "battery %s", bat);
    display_blit_text(x, y, line, COLOR_LAVENDER, STAKE_SKY, tsc);
    y += lh;
    if (s_stake.prev.minutes && y + FONT_CELL_H * tsc <= y_w) {
        fmt_duration(s_stake.prev.minutes, dur, sizeof(dur));
        snprintf(line, sizeof(line), "last run %s %u%%", dur, s_stake.prev.battery);
        display_blit_text(x, y, line, COLOR_GRAY, STAKE_SKY, tsc);
    }

    /* Under the water: the nibble or the last catch, then how to get out. */
    int yb = DISPLAY_H - 2 * lh;
    if (nibbling) {
        snprintf(line, sizeof(line), "nibble: %s", s_stake.nibble.label);
    } else if (s_stake.have_catch) {
        char age[5];
        fmt_age(now - s_stake.caught.at_ms, age);
        snprintf(line, sizeof(line), "last: %s %s", s_stake.caught.label, age[0] == ' ' ? age + 1 : age);
    } else {
        snprintf(line, sizeof(line), "waiting for a bite");
    }
    line[cols] = 0;
    display_blit_text(x, yb, line, nibbling ? COLOR_AMBER : COLOR_LAVENDER, STAKE_WATER, tsc);
    display_blit_text(x, yb + lh, "hold bottom: exit", COLOR_YELLOW, STAKE_WATER, tsc);
}

/* A catch: the fish on the hook, what it is, and a line about it. */
static void stake_draw_catch(uint32_t now)
{
    const sighting_t *c = &s_stake.caught;
    uint16_t sev = c->beh ? COLOR_RED : sev_color(c->cat);
    int hdr_h = FONT_CELL_H * 2 + 6;
    display_fill_rect(0, 0, DISPLAY_W, DISPLAY_H, COLOR_NAVY);
    display_fill_rect(0, 0, DISPLAY_W, hdr_h, sev);
    display_blit_text(4, 3, "CAUGHT!", COLOR_WHITE, sev, 2);
    char n[12];
    if (s_stake.queue_n) /* more waiting: "#3 +1" */
        snprintf(n, sizeof(n), "#%u +%u", s_stake.shown, (unsigned)s_stake.queue_n);
    else
        snprintf(n, sizeof(n), "#%u", s_stake.shown);
    display_blit_text(DISPLAY_W - FONT_CELL_W * 2 * (int)strlen(n) - 4, 3, n, COLOR_WHITE, sev, 2);

    /* The fish, hanging from the line by its mouth and wriggling. */
    int fsc = DISPLAY_H >= 160 ? 3 : 2;
    int fw = FISH_W * fsc, fh = FISH_H * fsc;
    int fx = 6, fy = hdr_h + (DISPLAY_H - hdr_h - fh) / 2 + 4 + ((s_stake.tick / 3) & 1 ? fsc : 0);
    int mx = fx + 29 * fsc, my = fy + 12 * fsc; /* the mouth, in fish.json */
    int hx = mx - 3 * fsc, hy = my - 5 * fsc;
    display_vline(hx + 3 * fsc + fsc / 2, hdr_h, hy - hdr_h, COLOR_LAVENDER);
    display_blit_sprite(&fish_anim.frames[(s_stake.tick / 2) % fish_anim.count], fx, fy, (uint8_t)fsc);
    display_blit_sprite(&hook_sprite, hx, hy, (uint8_t)fsc);

    /* What it is: icon and label, then the flavour line. */
    int rx = fx + fw + 8, rw = DISPLAY_W - rx - 4, y = hdr_h + 6;
    const sprite_t *icon = stake_icon(c);
    int isc = 3, iw = 8 * isc;
    if (icon)
        display_blit_sprite(icon, rx, y, (uint8_t)isc);
    uint8_t lsc = (rw - iw - 6) / (FONT_CELL_W * 2) >= 8 ? 2 : 1;
    char label[24];
    snprintf(label, sizeof(label), "%.*s", (rw - iw - 6) / (FONT_CELL_W * lsc), c->label);
    display_blit_text(rx + iw + 6, y + (iw - FONT_CELL_H * lsc) / 2, label, COLOR_WHITE, COLOR_NAVY, lsc);
    y += iw + 8;

    uint8_t tsc = SMALL_SCREEN || rw / (FONT_CELL_W * 2) >= 16 ? 2 : 1;
    int strip_y = DISPLAY_H - FONT_CELL_H * 2 - 3; /* the bottom strip: how to put it away */
    int lines = (strip_y - 2 - y) / ((FONT_CELL_H + 1) * tsc);
    draw_wrapped_on(rx, y, s_stake.flavour, rw / (FONT_CELL_W * tsc), lines, COLOR_LT_PINK, COLOR_NAVY, tsc);

    char age[5], foot[40];
    fmt_age(now - c->at_ms, age);
    if (c->beh && c->kind != BEH_ALERT_FOLLOWING) /* spam, twin, deauth: not one device, no signal */
        snprintf(foot, sizeof(foot), "%s ago", age);
    else
        snprintf(foot, sizeof(foot), "%d dBm, %s ago", c->rssi, age);
    display_blit_text(4, strip_y, "tap: put away", COLOR_YELLOW, COLOR_NAVY, 2);
    if (SMALL_SCREEN) { /* shorter, so it doesn't run into "tap: put away"; left out if it still won't fit */
        if (c->beh && c->kind != BEH_ALERT_FOLLOWING)
            snprintf(foot, sizeof(foot), "%s ago", age);
        else
            snprintf(foot, sizeof(foot), "%ddBm %s", c->rssi, age);
        int room = DISPLAY_W - (4 + FONT_CELL_W * 2 * 13) - 8;
        if (FONT_CELL_W * (int)strlen(foot) <= room)
            display_blit_text(DISPLAY_W - FONT_CELL_W * (int)strlen(foot) - 4, strip_y + FONT_CELL_H, foot, COLOR_GRAY,
                              COLOR_NAVY, 1);
        return;
    }
    display_blit_text(DISPLAY_W - FONT_CELL_W * (int)strlen(foot) - 4, strip_y + FONT_CELL_H, foot, COLOR_GRAY,
                      COLOR_NAVY, 1);
}

static void stake_tick(void)
{
    uint32_t now = now_ms32();
    if (s_stake.queue_n && (int32_t)(s_stake.catch_until - now) <= 0)
        stake_show_next(now);
    bool catching = (int32_t)(s_stake.catch_until - now) > 0;
    bool bright = catching || (int32_t)(s_stake.peek_until - now) > 0;
    uint8_t want = bright ? BACKLIGHT_ON : STAKE_DIM_PCT;
    if (want != s_stake.backlight) {
        display_backlight(want);
        s_stake.backlight = want;
        s_stake.redraw = true;
    }
    /* Dim and waiting: once a second is plenty, and saves the CPU. */
    if (!catching && !s_stake.redraw && s_stake.tick++ % STAKE_DRAW_TICKS)
        return;
    if (catching)
        s_stake.tick++;
    s_stake.redraw = false;
    if (catching)
        stake_draw_catch(now);
    else
        stake_draw_wait(now);
    display_flush();
}

static void stake_input(const input_event_t *ev)
{
    if (ev->evt == BTN_EVT_LONG) { /* long touch: reel in. Hold bottom is "back"; hold top does nothing yet */
        if (ev->touch)
            screen_switch(SCR_HOME);
        return;
    }
    if (!is_tap(ev))
        return;
    uint32_t now = now_ms32();
    if ((int32_t)(s_stake.catch_until - now) > 0)
        s_stake.catch_until = now; /* put it away */
    else
        s_stake.peek_until = now + STAKE_PEEK_MS;
    s_stake.redraw = true;
}

/* ---------- IGNORED: what you've told it to ignore ----------
 * Opened from SETTINGS ("Ignored (n) >"). A "Clear all" row, then the
 * ignored network names, then the ignored devices, named by what they were
 * recognised as when ignored ("device" for entries older than that). Taps
 * move; hold top asks to stop ignoring the selected one, or all of them;
 * hold bottom goes back to SETTINGS. Touch: tap a row, tap it again to ask. */

static struct {
    int sel;
    bool confirm;
} s_ign;

/* Rows: 0 = clear all, then the names, then the devices; none if empty. */
static int ign_rows(void)
{
    size_t n = settings_ssid_count() + settings_mine_devices();
    return n ? (int)n + 1 : 0;
}

static bool cat_is_wifi(uint16_t cat)
{
    for (size_t i = 0; i < sig_table_count; i++)
        if (sig_table[i].category == cat)
            return sig_table[i].radio == SIG_RADIO_WIFI;
    return false; /* unknown: most ignored things are Bluetooth tags */
}

static const sprite_t *ign_row(int i, char *out, size_t sz)
{
    size_t ns = settings_ssid_count();
    if (i == 0) {
        snprintf(out, sz, "Clear all (%d)", ign_rows() - 1);
        return NULL;
    }
    if ((size_t)(i - 1) < ns) {
        snprintf(out, sz, "%s", settings_ssid_at(i - 1));
        return art_find("icon_wifi");
    }
    uint8_t a[6];
    uint16_t cat;
    char mac[18];
    settings_mine_device(i - 1 - ns, a, &cat);
    bool known = cat != SIG_CAT_NONE && cat < SIG_CAT__COUNT, wifi = known && cat_is_wifi(cat);
    fmt_mac(a, !wifi, mac);
    snprintf(out, sz, "%s %s", known ? sig_labels[cat] : "device", mac + 9); /* the last 3 bytes */
    return known ? cat_icon(cat) : art_find(wifi ? "icon_wifi" : "icon_ble");
}

static void ign_enter(void)
{
    s_ign.sel = 0;
    s_ign.confirm = false;
}

static void ign_tick(void)
{
    const uint8_t sc = 2;
    const int row_h = FONT_CELL_H * sc + 4, text_x = 6 + 8 * sc + 4;
    int n = ign_rows(), visible = content_h() / row_h;
    if (s_ign.sel >= n)
        s_ign.sel = n ? n - 1 : 0;
    int top = s_ign.sel - visible / 2;
    if (top > n - visible)
        top = n - visible;
    if (top < 0)
        top = 0;
    display_fill_rect(0, content_y0(), content_w(), content_h(), COLOR_BLACK);
    if (!n) {
        int y = content_y0() + 8;
        display_blit_text(6, y, "Nothing ignored", COLOR_WHITE, COLOR_BLACK, 2);
        y += FONT_CELL_H * 2 + 8;
        draw_wrapped_on(6, y,
                        "Ignore a device from its detail screen (hold top), or a network from its evil twin page.",
                        (content_w() - 12) / FONT_CELL_W, 4, COLOR_GRAY, COLOR_BLACK, 1);
    }
    char text[48];
    for (int k = 0; k < visible && top + k < n; k++) {
        int i = top + k, y = content_y0() + k * row_h;
        uint16_t bg = i == s_ign.sel ? COLOR_BLUE : COLOR_BLACK;
        display_fill_rect(0, y, content_w(), row_h, bg);
        const sprite_t *icon = ign_row(i, text, sizeof(text));
        int x = 6;
        if (icon) {
            display_blit_sprite(icon, 6, y + 2, sc);
            x = text_x;
        }
        text[(content_w() - x) / (FONT_CELL_W * sc)] = 0;
        display_blit_text(x, y + 2, text, i == 0 && i != s_ign.sel ? COLOR_CYAN : COLOR_WHITE, bg, sc);
    }

    if (s_ign.confirm && n && SMALL_SCREEN) {
        char q[32];
        if (s_ign.sel == 0)
            snprintf(q, sizeof(q), "Forget all %d?", n - 1);
        else
            snprintf(q, sizeof(q), "Stop ignoring it?");
        small_question(q, s_ign.sel == 0 ? "They can all raise alerts again." : "It can raise alerts again.");
    } else if (s_ign.confirm && n) { /* "stop ignoring?" over the list */
        int bw = content_w() - 24, bh = FONT_CELL_H * 6 + 16, bx = 12;
        int by = content_y0() + (content_h() - bh) / 2;
        display_fill_rect(bx - 2, by - 2, bw + 4, bh + 4, COLOR_WHITE);
        display_fill_rect(bx, by, bw, bh, COLOR_NAVY);
        char q[32];
        if (s_ign.sel == 0)
            snprintf(q, sizeof(q), "Forget all %d?", n - 1);
        else
            snprintf(q, sizeof(q), "Stop ignoring it?");
        display_blit_text(bx + (bw - FONT_CELL_W * 2 * (int)strlen(q)) / 2, by + 6, q, COLOR_WHITE, COLOR_NAVY, 2);
        const char *sub = "It can raise alerts again.";
        if (s_ign.sel == 0)
            sub = "They can all raise alerts again.";
        display_blit_text(bx + (bw - FONT_CELL_W * (int)strlen(sub)) / 2, by + 6 + FONT_CELL_H * 2 + 6, sub,
                          COLOR_LAVENDER, COLOR_NAVY, 1);
        int half = bw / 2, yb = by + bh - FONT_CELL_H * 2 - 6;
        display_fill_rect(bx + 4, yb, half - 8, FONT_CELL_H * 2 + 2, COLOR_DKGRAY);
        display_fill_rect(bx + half + 4, yb, half - 8, FONT_CELL_H * 2 + 2, COLOR_RED);
        const char *no = "hold bottom: no", *yes = "hold top: yes";
        display_blit_text(bx + 4 + (half - 8 - FONT_CELL_W * (int)strlen(no)) / 2, yb + 5, no, COLOR_WHITE,
                          COLOR_DKGRAY, 1);
        display_blit_text(bx + half + 4 + (half - 8 - FONT_CELL_W * (int)strlen(yes)) / 2, yb + 5, yes, COLOR_WHITE,
                          COLOR_RED, 1);
    }
    draw_status(!n                              ? "hold bottom: back"
                : SMALL_SCREEN && s_ign.confirm ? "hold top: yes"
                : s_ign.sel == 0                ? "hold top: clear all"
                                                : "hold top: unignore",
                COLOR_DKGRAY);
    draw_bar(bar_index(SCR_SETTINGS));
    display_flush();
}

/* Stop ignoring the selected row (0 = all). */
static void ign_forget(void)
{
    size_t ns = settings_ssid_count();
    esp_err_t err;
    if (s_ign.sel == 0)
        err = settings_mine_clear();
    else if ((size_t)(s_ign.sel - 1) < ns)
        err = settings_ssid_remove((size_t)(s_ign.sel - 1));
    else
        err = settings_mine_remove_device((size_t)(s_ign.sel - 1) - ns);
    toast(err != ESP_OK ? "save failed" : s_ign.sel == 0 ? "all forgotten" : "not ignored");
}

static void ign_input(const input_event_t *ev)
{
    int n = ign_rows();
    if (s_ign.confirm) { /* hold top / right half = yes; hold bottom (back) or left half = no */
        bool yes = ev->touch ? is_tap(ev) && ev->x >= content_w() / 2 : ev->evt == BTN_EVT_LONG && ev->id == BTN_UP;
        bool no = ev->touch && is_tap(ev) && ev->x < content_w() / 2;
        if (yes)
            ign_forget();
        if (yes || no)
            s_ign.confirm = false;
        return;
    }
    if (!n)
        return;
    if (ev->touch) {
        if (!is_tap(ev))
            return;
        int i = (ev->y - content_y0()) / (FONT_CELL_H * 2 + 4);
        int visible = content_h() / (FONT_CELL_H * 2 + 4), top = s_ign.sel - visible / 2;
        if (top > n - visible)
            top = n - visible;
        if (top < 0)
            top = 0;
        if (i < 0 || top + i >= n)
            return;
        if (top + i == s_ign.sel)
            s_ign.confirm = true; /* tap the selected row again: ask */
        s_ign.sel = top + i;
        return;
    }
    if (ev->evt == BTN_EVT_LONG && ev->id == BTN_UP)
        s_ign.confirm = true;
    else if (is_tap(ev))
        s_ign.sel = (s_ign.sel + (ev->id == BTN_DOWN ? 1 : n - 1)) % n;
}

/* ---------- TOUR: a guided demo over the real screens ----------
 * Started from SETTINGS ("Take the tour >"). Not a screen of its own: a
 * panel drawn over whatever screen is up, while the tour watches the
 * buttons. When a press is what the step asks for it goes through to the
 * real screen, so the frame really moves, SNIFF really opens, back really
 * goes back, the food really drops; anything else gets a hint and goes
 * nowhere. The alert steps set the level the bell, pet and lantern show.
 * It always starts with the fish (bowl and lantern on show); the pet is
 * chosen the real way, on SETTINGS' Character row, then fed. Leaving early
 * puts the old pet back. Hold bottom leaves, except on its own lessons. */

/* TW_PICK: hold top goes through (and may repeat), a tap moves on. */
typedef enum { TW_ANY, TW_TAP_DOWN, TW_TAP_UP, TW_HOLD_UP, TW_HOLD_DOWN, TW_PICK } tour_wait_t;
enum { TOUR_SWALLOW, TOUR_PASS, TOUR_PASS_NEXT };

static const struct {
    const char *text, *task;
    tour_wait_t wait;
    int8_t level; /* alert level to show (s_level_override) */
} s_tour[] = {
    {"Hi! fish-n-chips spots trackers and cameras around you.", "Tap a button to start", TW_ANY, 0},
    {"Two buttons on the end. BOTTOM moves the frame down the icons.", "Tap BOTTOM", TW_TAP_DOWN, 0},
    {"Again: down to the bell.", "Tap BOTTOM", TW_TAP_DOWN, 0},
    {"TOP moves the frame up.", "Tap TOP", TW_TAP_UP, 0},
    {"Holding TOP opens what's framed.", "Hold TOP", TW_HOLD_UP, 0},
    {"This is SNIFF: 2.4 GHz devices it detects, Bluetooth and Wi-Fi. Known ones come first, under MATCHED.",
     "Tap to go on", TW_ANY, 0},
    {"The top row sorts the list. BOTTOM steps down to a device; hold TOP on one to see what it is.", "Tap BOTTOM",
     TW_TAP_DOWN, 0},
    {"Holding BOTTOM goes back.", "Hold BOTTOM", TW_HOLD_DOWN, 0},
    {"Down to the bell.", "Tap BOTTOM", TW_TAP_DOWN, 0},
    {"Grey bell: all quiet, and your pet relaxes.", "Tap to go on", TW_ANY, 0},
    {"Amber: maybe something filming, like a doorbell camera.", "Tap to go on", TW_ANY, 1},
    {"Red: police kit, plate readers or a tag following you.", "Tap to go on", TW_ANY, 2},
    {"Down to the gear: SETTINGS.", "Tap BOTTOM", TW_TAP_DOWN, 0},
    {"Open SETTINGS.", "Hold TOP", TW_HOLD_UP, 0},
    {"Down to Character.", "Tap BOTTOM", TW_TAP_DOWN, 0},
    {"Hold TOP here to swap between the fish and the cat.", "Tap when you're happy", TW_PICK, 0},
    {"Holding BOTTOM goes back home.", "Hold BOTTOM", TW_HOLD_DOWN, 0},
    {"Down to the heart.", "Tap BOTTOM", TW_TAP_DOWN, 0},
    {"Your pet is hungry!", "Hold TOP to feed", TW_HOLD_UP, 0},
    {"That's the tour. Have fun spotting!", "Tap to finish", TW_ANY, 0},
};
#define TOUR_N ((int)(sizeof(s_tour) / sizeof(s_tour[0])))

static bool s_tour_active;
static int s_tour_step;
static uint8_t s_tour_prev_char; /* put back if they leave early */

static void tour_goto(int step)
{
    s_tour_step = step;
    s_level_override = s_tour[step].level;
    ESP_LOGI(TAG, "tour: step %d/%d", step + 1, TOUR_N);
}

static void tour_start(void)
{
    s_tour_prev_char = settings_get()->character;
    settings_set_character(CHARACTER_FISH);
    screen_switch(SCR_HOME);
    s_bar_sel = -1; /* start with nothing framed */
    s_set_row = 0;  /* SETTINGS opens at the top, so Character is one step down */
    s_tour_active = true;
    tour_goto(0);
}

static void tour_leave(bool finished)
{
    s_tour_active = false;
    s_level_override = -1;
    if (!finished)
        settings_set_character((character_t)s_tour_prev_char);
    screen_switch(SCR_HOME);
    toast(finished ? "tour done" : "tour ended");
    ESP_LOGI(TAG, "tour: %s", finished ? "finished" : "left early");
}

static void tour_next(void)
{
    if (s_tour_step + 1 >= TOUR_N)
        tour_leave(true);
    else
        tour_goto(s_tour_step + 1);
}

/* Lines `text` wraps to at `cols` columns (as draw_wrapped_on() wraps it). */
static int wrapped_lines(const char *text, int cols)
{
    int lines = 0;
    while (*text) {
        int len = (int)strlen(text), take = len;
        if (len > cols) {
            take = cols;
            while (take > 0 && text[take] != ' ')
                take--;
            if (take == 0)
                take = cols;
        }
        text += take;
        while (*text == ' ')
            text++;
        lines++;
    }
    return lines;
}

/* tour_draw() on the v1.1: the step's text and task both wrap at 2x, and
 * the counter has a line of its own. The panel may cover the status bar;
 * a step too long for 2x even then (the SNIFF ones) is drawn at 1x. */
static void tour_draw_small(const char *text)
{
    const char *task = s_tour[s_tour_step].task;
    uint8_t sc = 2;
    int cols, tl, kl, ph, py;
    for (;;) {
        int lh = (FONT_CELL_H + 1) * sc;
        cols = (content_w() - 16) / (FONT_CELL_W * sc);
        tl = wrapped_lines(text, cols);
        kl = wrapped_lines(task, cols);
        ph = (tl + kl) * lh + FONT_CELL_H + 14;
        py = s_current == SCR_SETTINGS || s_current == SCR_SNIFF ? DISPLAY_H - ph - 2 : content_y0() + 2;
        if (py + ph > DISPLAY_H - 1)
            py = DISPLAY_H - 1 - ph;
        /* In SETTINGS, never over the selected row (set_tick() puts it on top). */
        int min_py = s_current == SCR_SETTINGS ? content_y0() + 4 + s_set_row_h : 2;
        if (py >= min_py || sc == 1)
            break;
        sc = 1;
    }
    display_fill_rect(2, py, content_w() - 4, ph, COLOR_WHITE);
    display_fill_rect(4, py + 2, content_w() - 8, ph - 4, COLOR_NAVY);
    int y = draw_wrapped_on(8, py + 5, text, cols, tl, COLOR_WHITE, COLOR_NAVY, sc);
    draw_wrapped_on(8, y, task, cols, kl, COLOR_YELLOW, COLOR_NAVY, sc);
    char n[32];
    if (s_tour[s_tour_step].wait == TW_HOLD_DOWN)
        snprintf(n, sizeof(n), "%d/%d", s_tour_step + 1, TOUR_N);
    else
        snprintf(n, sizeof(n), "hold BOTTOM: exit  %d/%d", s_tour_step + 1, TOUR_N);
    display_blit_text(content_w() - 8 - FONT_CELL_W * (int)strlen(n), py + ph - FONT_CELL_H - 5, n, COLOR_GRAY,
                      COLOR_NAVY, 1);
}

/* The panel, over the top of whatever screen is up (from draw_popup()). */
static void tour_draw(void)
{
    if (!s_tour_active)
        return;
    const uint8_t sc = 2;
    const int lh = (FONT_CELL_H + 1) * sc, cols = (content_w() - 16) / (FONT_CELL_W * sc), y0 = content_y0();
    char text[128];
    if (s_tour_step == TOUR_N - 2) /* the feeding step names the pet they chose */
        snprintf(text, sizeof(text), "Your %s is hungry!",
                 settings_get()->character == CHARACTER_FISH ? "fish" : "cat");
    else
        snprintf(text, sizeof(text), "%s", s_tour[s_tour_step].text);
    int lines = wrapped_lines(text, cols), ph = (lines + 1) * lh + 10;
    /* In SETTINGS and SNIFF: at the bottom, so the rows at the top show. */
    int py = s_current == SCR_SETTINGS || s_current == SCR_SNIFF ? DISPLAY_H - ph - 2 : y0 + 2;
    if (SMALL_SCREEN) {
        tour_draw_small(text);
        return;
    }
    display_fill_rect(2, py, content_w() - 4, ph, COLOR_WHITE);
    display_fill_rect(4, py + 2, content_w() - 8, ph - 4, COLOR_NAVY);
    int y = draw_wrapped_on(8, py + 5, text, cols, lines, COLOR_WHITE, COLOR_NAVY, sc);
    display_blit_text(8, y, s_tour[s_tour_step].task, COLOR_YELLOW, COLOR_NAVY, sc);
    char n[32]; /* the step, and how to get out where holding bottom does that */
    if (s_tour[s_tour_step].wait == TW_HOLD_DOWN)
        snprintf(n, sizeof(n), "%d/%d", s_tour_step + 1, TOUR_N);
    else
        snprintf(n, sizeof(n), "hold BOTTOM: exit  %d/%d", s_tour_step + 1, TOUR_N);
    display_blit_text(content_w() - 8 - FONT_CELL_W * (int)strlen(n), py + ph - FONT_CELL_H - 4, n, COLOR_GRAY,
                      COLOR_NAVY, 1);
}

/* Decide what a press does while the tour runs: swallow it (with a hint if
 * it was the wrong one), let it through, or let it through and move on. */
static int tour_filter(const input_event_t *ev)
{
    tour_wait_t w = s_tour[s_tour_step].wait;
    bool tap = is_tap(ev), hold = ev->evt == BTN_EVT_LONG, down = ev->id == BTN_DOWN;
    if (ev->touch) { /* touch can tap along; the lessons are about the buttons */
        if (!tap)
            return TOUR_SWALLOW;
        if (w != TW_ANY && w != TW_PICK) {
            toast("use the buttons on the end");
            return TOUR_SWALLOW;
        }
        tour_next();
        return TOUR_SWALLOW;
    }
    if (!tap && !hold)
        return TOUR_PASS; /* presses and long releases: nothing acts on them */
    if (hold && down && w != TW_HOLD_DOWN) {
        tour_leave(false);
        return TOUR_SWALLOW;
    }
    switch (w) {
    case TW_ANY:
        if (tap)
            tour_next();
        return TOUR_SWALLOW;
    case TW_TAP_DOWN:
    case TW_TAP_UP:
        if (tap && down == (w == TW_TAP_DOWN))
            return TOUR_PASS_NEXT;
        toast(w == TW_TAP_DOWN ? "tap the BOTTOM button" : "tap the TOP button");
        return TOUR_SWALLOW;
    case TW_HOLD_UP:
        if (hold && !down)
            return TOUR_PASS_NEXT;
        toast("keep TOP held down");
        return TOUR_SWALLOW;
    case TW_HOLD_DOWN:
        if (hold && down)
            return TOUR_PASS_NEXT;
        toast("keep BOTTOM held down");
        return TOUR_SWALLOW;
    case TW_PICK: /* hold top really swaps the pet (as often as they like); a tap is "done" */
        if (hold && !down)
            return TOUR_PASS;
        if (tap)
            tour_next();
        return TOUR_SWALLOW;
    }
    return TOUR_SWALLOW;
}

/* ---------- screen registry ---------- */

static const screen_t s_screens[SCR_COUNT] = {
    [SCR_HOME] = {"HOME", home_enter, home_tick, home_input},
    [SCR_SNIFF] = {"SNIFF", sniff_enter, sniff_tick, sniff_input},
    [SCR_ALERT] = {"ALERT", list_enter, alert_tick, alert_input},
    [SCR_SETTINGS] = {"SETTINGS", set_enter, set_tick, set_input},
    [SCR_DETAIL] = {"DETAIL", NULL, detail_tick, detail_input},
    [SCR_STAKEOUT] = {"SURVEILLANCE", stake_enter, stake_tick, stake_input},
    [SCR_IGNORED] = {"IGNORED", ign_enter, ign_tick, ign_input},
};

static void screen_switch(screen_id_t next)
{
    if (next == s_current)
        return;
    ESP_LOGI(TAG, "screen %s -> %s", s_screens[s_current].name, s_screens[next].name);
    if (s_current == SCR_STAKEOUT)
        stake_leave();
    s_prev_screen = s_current;
    s_current = next;
    if (s_screens[s_current].on_enter)
        s_screens[s_current].on_enter();
}

/* ---------- main UI task: input, backlight timeout, rendering ---------- */

static bool s_screen_on = true;
static int64_t s_last_input_us;
static bool s_swallow[BTN_COUNT]; /* rest of the press that woke the screen */

static void screen_wake(const char *why)
{
    if (!s_screen_on) {
        display_backlight(BACKLIGHT_ON);
        s_screen_on = true;
        ESP_LOGI(TAG, "screen on (%s)", why);
    }
    s_last_input_us = esp_timer_get_time();
}

/* Hold bottom: back out one level. */
static void go_back(void)
{
    if (s_current == SCR_DETAIL && s_det.confirm)
        s_det.confirm = false;
    else if (s_current == SCR_DETAIL)
        detail_back();
    else if (s_current == SCR_SETTINGS && s_set_confirm_deauth)
        s_set_confirm_deauth = false;
    else if (s_current == SCR_SETTINGS && s_set_about)
        s_set_about = false;
    else if (s_current == SCR_IGNORED && s_ign.confirm)
        s_ign.confirm = false;
    else if (s_current == SCR_IGNORED)
        screen_switch(SCR_SETTINGS); /* back into the menu it came from */
    else if (s_current != SCR_HOME)
        screen_switch(SCR_HOME); /* lists, SETTINGS, surveillance (reels in) */
    else if (s_screen_on) {      /* HOME: nowhere further out, so the screen goes off */
        display_backlight(0);
        s_screen_on = false;
        s_swallow[BTN_DOWN] = true; /* the release of this hold must not wake it */
        ESP_LOGI(TAG, "screen off (hold bottom on HOME)");
    }
}

static void route_input(const input_event_t *ev);

static void handle_input(const input_event_t *ev)
{
    ESP_LOGD(TAG, "input %s %s %lums touch=%d (%d,%d) on %s", ev->id == BTN_DOWN ? "LEFT" : "RIGHT",
             ev->evt == BTN_EVT_PRESS  ? "press"
             : ev->evt == BTN_EVT_LONG ? "LONG"
                                       : "release",
             (unsigned long)ev->press_ms, ev->touch, ev->x, ev->y, s_screens[s_current].name);

    if (!s_screen_on && s_swallow[ev->id] && ev->evt == BTN_EVT_RELEASE) {
        s_swallow[ev->id] = false; /* end of the hold that turned it off */
        return;
    }
    if (!s_screen_on) { /* first press only wakes the screen */
        screen_wake("input");
        s_swallow[ev->id] = ev->evt != BTN_EVT_RELEASE;
        return;
    }
    s_last_input_us = esp_timer_get_time();
    if (s_swallow[ev->id]) {
        if (ev->evt == BTN_EVT_RELEASE)
            s_swallow[ev->id] = false;
        return;
    }

    if (s_tour_active) { /* the tour decides whether a press goes through */
        int t = tour_filter(ev);
        if (t == TOUR_SWALLOW)
            return;
        route_input(ev);
        if (t == TOUR_PASS_NEXT)
            tour_next();
        return;
    }
    route_input(ev);
}

/* What a press does, once it's past waking the screen (and the tour). */
static void route_input(const input_event_t *ev)
{
    if (ev->evt == BTN_EVT_LONG && ev->id == BTN_DOWN && !ev->touch) {
        go_back();
        return;
    }
    /* Touch on the navigation bar, from any screen but surveillance (no bar): go there. */
    int item = s_current == SCR_STAKEOUT ? -1 : bar_hit(ev);
    if (item >= 0) {
        if (is_tap(ev)) {
            s_set_confirm_deauth = false;
            s_set_about = false;
            open_bar_item(item);
        }
        return;
    }
    if (s_screens[s_current].on_input)
        s_screens[s_current].on_input(ev);
}

/* The start-up screen: the name, who made it and the version. */
static void draw_splash(void)
{
    display_clear(COLOR_BLACK);
    static const char title[] = "fish-n-chips";
    static const char by[] = "by " FNC_AUTHOR_NICK;
    static const char name[] = FNC_AUTHOR;
    char sub[48]; /* the release, from `git describe` at build time */
    snprintf(sub, sizeof(sub), "%s  booting...", esp_app_get_description()->version);
    if (SMALL_SCREEN) { /* every line at 2x where it fits, evenly spaced */
        const char *lines[] = {title, by, name, sub};
        const uint16_t fg[] = {COLOR_CYAN, COLOR_HOT_PINK, COLOR_LAVENDER, COLOR_GRAY};
        int lh = FONT_CELL_H * 2 + 8, y = (DISPLAY_H - 4 * lh + 8) / 2;
        for (int i = 0; i < 4; i++, y += lh) {
            uint8_t sc = FONT_CELL_W * 2 * (int)strlen(lines[i]) <= DISPLAY_W - 8 ? 2 : 1;
            display_blit_text((DISPLAY_W - FONT_CELL_W * sc * (int)strlen(lines[i])) / 2,
                              y + (sc == 1 ? FONT_CELL_H / 2 : 0), lines[i], fg[i], COLOR_BLACK, sc);
        }
        display_flush();
        return;
    }
    int ty = DISPLAY_H / 2 - FONT_CELL_H * 4;
    display_blit_text((DISPLAY_W - FONT_CELL_W * 2 * (int)(sizeof(title) - 1)) / 2, ty, title, COLOR_CYAN, COLOR_BLACK,
                      2);
    display_blit_text((DISPLAY_W - FONT_CELL_W * 2 * (int)(sizeof(by) - 1)) / 2, ty + 28, by, COLOR_HOT_PINK,
                      COLOR_BLACK, 2);
    display_blit_text((DISPLAY_W - FONT_CELL_W * (int)(sizeof(name) - 1)) / 2, ty + 50, name, COLOR_LAVENDER,
                      COLOR_BLACK, 1);
    display_blit_text((DISPLAY_W - FONT_CELL_W * (int)strlen(sub)) / 2, ty + 72, sub, COLOR_GRAY, COLOR_BLACK, 1);
    display_flush();
}

static void ui_task(void *arg)
{
    (void)arg;
    battery_init();

    draw_splash();
    vTaskDelay(pdMS_TO_TICKS(1500)); /* long enough to read who made it */

    if (settings_get()->stakeout)
        s_current = SCR_STAKEOUT; /* a surveillance run carries on after a restart */
#ifdef FNC_DEMO_CATCHES
    ESP_LOGW(TAG, "DEMO BUILD: scripted surveillance catches");
    s_current = SCR_STAKEOUT;
#endif
    s_screens[s_current].on_enter();
    s_last_input_us = esp_timer_get_time();

    QueueHandle_t q = input_queue();
    TickType_t last = xTaskGetTickCount();
    uint32_t tick = 0;

    for (;;) {
        input_event_t ev;
        while (xQueueReceive(q, &ev, 0) == pdTRUE)
            handle_input(&ev);

        /* Keep assessing even with the screen off: a NEW serious alert wakes it. */
        if (tick++ % ASSESS_TICKS == 0) {
            assess();
            if (s_current == SCR_STAKEOUT)
                stake_assessed(); /* it runs its own backlight */
            else if (s_seen.new_serious)
                screen_wake("new alert");
        }

        uint16_t timeout_s = SETTINGS_TIMEOUTS_S[settings_get()->screen_timeout];
        if (s_current != SCR_STAKEOUT && !s_tour_active && s_screen_on && timeout_s &&
            esp_timer_get_time() - s_last_input_us > (int64_t)timeout_s * 1000 * 1000) {
            display_backlight(0);
            s_screen_on = false;
            ESP_LOGI(TAG, "screen off (no input for %us)", timeout_s);
        }

        if (s_screen_on && s_screens[s_current].on_tick) {
            /* Start every frame from black: screens only fill their own
             * regions, and gaps between them (e.g. the row between a list
             * and the hint bar) kept pixels from the previous screen. */
            display_clear(COLOR_BLACK);
            s_screens[s_current].on_tick();
        }
        vTaskDelayUntil(&last, pdMS_TO_TICKS(UI_TICK_MS));
    }
}

esp_err_t ui_start(void)
{
    xTaskCreate(ui_task, "ui", 6144, NULL, 5, NULL);
    return ESP_OK;
}
