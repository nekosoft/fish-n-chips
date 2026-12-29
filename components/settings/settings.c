#include "settings.h"

#include <stdio.h>
#include <string.h>

#include "board.h"
#include "esp_log.h"
#include "nvs.h"

static const char *TAG = "settings";
#define NS "fnc_settings"

const uint16_t SETTINGS_TIMEOUTS_S[SETTINGS_TIMEOUT_COUNT] = {30, 60, 300, 0};
const char *const SETTINGS_CHARACTER_NAMES[CHARACTER_COUNT] = {"cat", "fish"};
const char *const SETTINGS_RADIOS_NAMES[RADIOS_COUNT] = {"off", "on", "Wi-Fi only", "BT only"};

static settings_t s_settings;
static settings_run_t s_run;
static uint8_t s_mine[BEH_MINE_MAX][6];
static uint16_t s_mine_cat[BEH_MINE_MAX]; /* what each was recognised as; 0 = unknown (older entries) */
static size_t s_mine_n;
static char s_ssid[SETTINGS_SSID_MAX][33];
static size_t s_ssid_n;

static bool load_bool(nvs_handle_t h, const char *key, bool dflt)
{
    uint8_t v;
    return nvs_get_u8(h, key, &v) == ESP_OK ? v != 0 : dflt;
}

static esp_err_t save_bool(const char *key, bool v)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK)
        return err;
    err = nvs_set_u8(h, key, v ? 1 : 0);
    if (err == ESP_OK)
        err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK)
        ESP_LOGE(TAG, "save %s failed: %s", key, esp_err_to_name(err));
    else
        ESP_LOGI(TAG, "saved %s=%d", key, v);
    return err;
}

static esp_err_t save_u8(const char *key, uint8_t v)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK)
        return err;
    err = nvs_set_u8(h, key, v);
    if (err == ESP_OK)
        err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK)
        ESP_LOGI(TAG, "saved %s=%u", key, v);
    else
        ESP_LOGE(TAG, "save %s failed: %s", key, esp_err_to_name(err));
    return err;
}

static esp_err_t save_mine(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK)
        return err;
    err = s_mine_n ? nvs_set_blob(h, "mine", s_mine, s_mine_n * 6) : nvs_erase_key(h, "mine");
    if (err == ESP_ERR_NVS_NOT_FOUND)
        err = ESP_OK;
    if (err == ESP_OK) {
        err = s_mine_n ? nvs_set_blob(h, "mine_cat", s_mine_cat, s_mine_n * sizeof(s_mine_cat[0]))
                       : nvs_erase_key(h, "mine_cat");
        if (err == ESP_ERR_NVS_NOT_FOUND)
            err = ESP_OK;
    }
    if (err == ESP_OK)
        err = nvs_commit(h);
    nvs_close(h);
    behaviour_set_mine((const uint8_t(*)[6])s_mine, s_mine_n);
    return err;
}

static esp_err_t save_ssids(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK)
        return err;
    err = s_ssid_n ? nvs_set_blob(h, "mine_ssid", s_ssid, s_ssid_n * sizeof(s_ssid[0])) : nvs_erase_key(h, "mine_ssid");
    if (err == ESP_ERR_NVS_NOT_FOUND)
        err = ESP_OK;
    if (err == ESP_OK)
        err = nvs_commit(h);
    nvs_close(h);
    return err;
}

esp_err_t settings_init(void)
{
    s_settings = (settings_t){
        .screen_timeout = SETTINGS_TIMEOUT_DEFAULT,
        .character = CHARACTER_FISH,
        .deauth = false,
        .stakeout = false,
        .radios = RADIOS_OFF, /* off until the owner turns them on */
    };
    memset(&s_run, 0, sizeof(s_run));
    s_mine_n = 0;
    s_ssid_n = 0;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        uint8_t to;
        if (nvs_get_u8(h, "scr_timeout", &to) == ESP_OK && to < SETTINGS_TIMEOUT_COUNT)
            s_settings.screen_timeout = to;
        uint8_t ch;
        if (nvs_get_u8(h, "character", &ch) == ESP_OK && ch < CHARACTER_COUNT)
            s_settings.character = ch;
        s_settings.deauth = load_bool(h, "deauth_exp", s_settings.deauth);
        s_settings.deauth_seen = load_bool(h, "deauth_seen", s_settings.deauth_seen);
        s_settings.stakeout = load_bool(h, "stakeout", s_settings.stakeout);
        uint8_t r;
        if (nvs_get_u8(h, "radios", &r) == ESP_OK && r < RADIOS_COUNT)
            s_settings.radios = r;
        else if (!load_bool(h, "radios_off", true))
            s_settings.radios = RADIOS_ON; /* older firmware's on */
        size_t run_len = sizeof(s_run);
        if (nvs_get_blob(h, "run", &s_run, &run_len) != ESP_OK || run_len != sizeof(s_run))
            memset(&s_run, 0, sizeof(s_run));
        size_t len = sizeof(s_mine);
        if (nvs_get_blob(h, "mine", s_mine, &len) == ESP_OK)
            s_mine_n = len / 6;
        memset(s_mine_cat, 0, sizeof(s_mine_cat));
        len = sizeof(s_mine_cat);
        if (nvs_get_blob(h, "mine_cat", s_mine_cat, &len) != ESP_OK || len != s_mine_n * sizeof(s_mine_cat[0]))
            memset(s_mine_cat, 0, sizeof(s_mine_cat)); /* missing or out of step: names unknown */
        len = sizeof(s_ssid);
        if (nvs_get_blob(h, "mine_ssid", s_ssid, &len) == ESP_OK)
            s_ssid_n = len / sizeof(s_ssid[0]);
        nvs_close(h);
    } /* else: first boot, namespace doesn't exist yet -> defaults */
    behaviour_set_mine((const uint8_t(*)[6])s_mine, s_mine_n);
    ESP_LOGI(TAG, "screen_timeout=%us character=%s deauth=%d stakeout=%d radios=%s mine=%u",
             SETTINGS_TIMEOUTS_S[s_settings.screen_timeout], SETTINGS_CHARACTER_NAMES[s_settings.character],
             s_settings.deauth, s_settings.stakeout, SETTINGS_RADIOS_NAMES[s_settings.radios],
             (unsigned)(s_mine_n + s_ssid_n));
    if (s_run.minutes)
        ESP_LOGI(TAG, "last surveillance run: %u min, %u caught, battery %u%%", s_run.minutes, s_run.catches,
                 s_run.battery);
    return ESP_OK;
}

const settings_t *settings_get(void)
{
    return &s_settings;
}

esp_err_t settings_cycle_screen_timeout(void)
{
    s_settings.screen_timeout = (uint8_t)((s_settings.screen_timeout + 1) % SETTINGS_TIMEOUT_COUNT);
    return save_u8("scr_timeout", s_settings.screen_timeout);
}

esp_err_t settings_cycle_character(void)
{
    s_settings.character = (uint8_t)((s_settings.character + 1) % CHARACTER_COUNT);
    return save_u8("character", s_settings.character);
}

esp_err_t settings_set_character(character_t c)
{
    if (c >= CHARACTER_COUNT)
        return ESP_ERR_INVALID_ARG;
    s_settings.character = (uint8_t)c;
    return save_u8("character", s_settings.character);
}

esp_err_t settings_set_deauth(bool on)
{
    s_settings.deauth = on;
    if (on && !s_settings.deauth_seen) {
        s_settings.deauth_seen = true;
        save_bool("deauth_seen", true);
    }
    return save_bool("deauth_exp", on);
}

esp_err_t settings_set_radios(radios_t r)
{
    if (r >= RADIOS_COUNT)
        return ESP_ERR_INVALID_ARG;
    s_settings.radios = (uint8_t)r;
    return save_u8("radios", s_settings.radios);
}

esp_err_t settings_set_stakeout(bool on)
{
    s_settings.stakeout = on;
    return save_bool("stakeout", on);
}

const settings_run_t *settings_run(void)
{
    return &s_run;
}

esp_err_t settings_save_run(const settings_run_t *run)
{
    s_run = *run;
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK)
        return err;
    err = nvs_set_blob(h, "run", &s_run, sizeof(s_run));
    if (err == ESP_OK)
        err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK)
        ESP_LOGE(TAG, "save run failed: %s", esp_err_to_name(err));
    return err;
}

esp_err_t settings_mine_remove_device(size_t i)
{
    if (i >= s_mine_n)
        return ESP_ERR_INVALID_ARG;
    memmove(&s_mine[i], &s_mine[i + 1], (s_mine_n - i - 1) * 6);
    memmove(&s_mine_cat[i], &s_mine_cat[i + 1], (s_mine_n - i - 1) * sizeof(s_mine_cat[0]));
    s_mine_n--;
    return save_mine();
}

esp_err_t settings_mine_toggle(const uint8_t addr[6], uint16_t cat, bool *now_mine)
{
    for (size_t i = 0; i < s_mine_n; i++) {
        if (memcmp(s_mine[i], addr, 6) == 0) {
            if (now_mine)
                *now_mine = false;
            return settings_mine_remove_device(i);
        }
    }
    if (s_mine_n >= BEH_MINE_MAX)
        return ESP_ERR_NO_MEM;
    memcpy(s_mine[s_mine_n], addr, 6);
    s_mine_cat[s_mine_n++] = cat;
    if (now_mine)
        *now_mine = true;
    return save_mine();
}

size_t settings_mine_devices(void)
{
    return s_mine_n;
}

void settings_mine_device(size_t i, uint8_t addr[6], uint16_t *cat)
{
    memcpy(addr, s_mine[i], 6);
    *cat = s_mine_cat[i];
}

size_t settings_mine_count(void)
{
    return s_mine_n + s_ssid_n;
}

esp_err_t settings_mine_clear(void)
{
    s_mine_n = 0;
    s_ssid_n = 0;
    esp_err_t err = save_mine();
    esp_err_t err2 = save_ssids();
    return err != ESP_OK ? err : err2;
}

bool settings_ssid_ignored(const char *ssid)
{
    for (size_t i = 0; i < s_ssid_n; i++)
        if (strcmp(s_ssid[i], ssid) == 0)
            return true;
    return false;
}

size_t settings_ssid_count(void)
{
    return s_ssid_n;
}

const char *settings_ssid_at(size_t i)
{
    return i < s_ssid_n ? s_ssid[i] : "";
}

esp_err_t settings_ssid_remove(size_t i)
{
    if (i >= s_ssid_n)
        return ESP_ERR_INVALID_ARG;
    memmove(&s_ssid[i], &s_ssid[i + 1], (s_ssid_n - i - 1) * sizeof(s_ssid[0]));
    s_ssid_n--;
    return save_ssids();
}

esp_err_t settings_ssid_toggle(const char *ssid, bool *now_ignored)
{
    for (size_t i = 0; i < s_ssid_n; i++) {
        if (strcmp(s_ssid[i], ssid) == 0) {
            memmove(&s_ssid[i], &s_ssid[i + 1], (s_ssid_n - i - 1) * sizeof(s_ssid[0]));
            s_ssid_n--;
            if (now_ignored)
                *now_ignored = false;
            return save_ssids();
        }
    }
    if (s_ssid_n >= SETTINGS_SSID_MAX)
        return ESP_ERR_NO_MEM;
    snprintf(s_ssid[s_ssid_n++], sizeof(s_ssid[0]), "%s", ssid);
    if (now_ignored)
        *now_ignored = true;
    return save_ssids();
}
