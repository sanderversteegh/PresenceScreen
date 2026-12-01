#include "settings.h"

#include <string.h>
#include <utility>

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

// Lokale builds gebruiken secrets.h; builds op GitHub hebben dat bestand niet
// en vallen terug op het voorbeeld (met placeholders).
#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

// Optionele velden voor de persoonlijke pagina (oudere secrets.h heeft ze niet)
#ifndef WORK_LOCATION
#define WORK_LOCATION ""
#endif
#ifndef HOME_LOCATION
#define HOME_LOCATION ""
#endif
#ifndef GOOGLE_MAPS_API_KEY
#define GOOGLE_MAPS_API_KEY ""
#endif
#ifndef IMAP_HOST
#define IMAP_HOST ""
#endif
#ifndef IMAP_PORT
#define IMAP_PORT 993
#endif
#ifndef IMAP_USER
#define IMAP_USER ""
#endif
#ifndef IMAP_PASSWORD
#define IMAP_PASSWORD ""
#endif
#ifndef NEXTCLOUD_URL
#define NEXTCLOUD_URL ""
#endif
#ifndef NEXTCLOUD_USER
#define NEXTCLOUD_USER ""
#endif
#ifndef NEXTCLOUD_APP_PASSWORD
#define NEXTCLOUD_APP_PASSWORD ""
#endif

static const char *TAG = "SETTINGS";
static const char *NVS_NS = "settings";

static bool is_placeholder(const char *s)
{
    return s[0] == '\0' || strstr(s, "JOUW") != nullptr;
}

static std::string nvs_read(nvs_handle_t h, const char *key)
{
    size_t len = 0;
    if (nvs_get_str(h, key, nullptr, &len) != ESP_OK || len == 0)
        return "";
    std::string s(len, '\0');
    nvs_get_str(h, key, s.data(), &len);
    s.resize(len - 1); // zonder afsluitende '\0'
    return s;
}

static void nvs_init()
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

// FNV-1a over de waarden uit secrets.h, om te zien of die sinds de vorige keer veranderd zijn
static uint32_t secrets_hash()
{
    uint32_t h = 2166136261u;
    for (const char *s : {WIFI_SSID, WIFI_PASSWORD, CALENDAR_ICS_URL, WORK_LOCATION, HOME_LOCATION, GOOGLE_MAPS_API_KEY,
                          IMAP_HOST, IMAP_USER, IMAP_PASSWORD, NEXTCLOUD_URL, NEXTCLOUD_USER, NEXTCLOUD_APP_PASSWORD})
    {
        for (const char *p = s;; p++)
        {
            h = (h ^ (uint8_t)*p) * 16777619u;
            if (*p == '\0')
                break;
        }
    }
    return h;
}

static void write_strings(nvs_handle_t h, const Settings &s)
{
    nvs_set_str(h, "ssid", s.wifi_ssid.c_str());
    nvs_set_str(h, "pass", s.wifi_password.c_str());
    nvs_set_str(h, "ics", s.calendar_url.c_str());
}

// Persoonlijke velden; met only_filled worden lege waarden overgeslagen (secrets.h)
static void write_personal(nvs_handle_t h, const Settings &s, bool only_filled)
{
    const std::pair<const char *, const std::string *> fields[] = {
        {"work", &s.work_loc}, {"home", &s.home_loc}, {"maps_key", &s.maps_key},
        {"imap_host", &s.imap_host}, {"imap_user", &s.imap_user}, {"imap_pass", &s.imap_pass},
        {"nc_url", &s.nc_url}, {"nc_user", &s.nc_user}, {"nc_pass", &s.nc_pass},
    };
    for (const auto &f : fields)
        if (!only_filled || !f.second->empty())
            nvs_set_str(h, f.first, f.second->c_str());
    nvs_set_u16(h, "imap_port", (uint16_t)s.imap_port);
}

static int read_minutes(nvs_handle_t h, const char *key, int fallback)
{
    uint16_t v = 0;
    if (nvs_get_u16(h, key, &v) != ESP_OK || v >= 24 * 60)
        return fallback;
    return v;
}

bool settings_screen_off_at(const Settings &s, int minute_of_day)
{
    int off = s.screen_off_min, on = s.screen_on_min;
    if (off == on)
        return false;
    if (off < on)
        return minute_of_day >= off && minute_of_day < on;
    return minute_of_day >= off || minute_of_day < on; // over middernacht
}

bool settings_load(Settings &out)
{
    nvs_init();

    nvs_handle_t h;
    ESP_ERROR_CHECK(nvs_open(NVS_NS, NVS_READWRITE, &h));

    if (!is_placeholder(WIFI_SSID) && !is_placeholder(CALENDAR_ICS_URL))
    {
        // Alleen schrijven als secrets.h veranderd is; anders blijven de waarden
        // die via het instelportaal zijn ingevoerd staan
        uint32_t hash = secrets_hash(), stored = 0;
        if (nvs_get_u32(h, "sec", &stored) != ESP_OK || stored != hash)
        {
            Settings from_secrets;
            from_secrets.wifi_ssid = WIFI_SSID;
            from_secrets.wifi_password = WIFI_PASSWORD;
            from_secrets.calendar_url = CALENDAR_ICS_URL;
            from_secrets.work_loc = WORK_LOCATION;
            from_secrets.home_loc = HOME_LOCATION;
            from_secrets.maps_key = GOOGLE_MAPS_API_KEY;
            from_secrets.imap_host = IMAP_HOST;
            from_secrets.imap_port = IMAP_PORT;
            from_secrets.imap_user = IMAP_USER;
            from_secrets.imap_pass = IMAP_PASSWORD;
            from_secrets.nc_url = NEXTCLOUD_URL;
            from_secrets.nc_user = NEXTCLOUD_USER;
            from_secrets.nc_pass = NEXTCLOUD_APP_PASSWORD;
            write_strings(h, from_secrets);
            write_personal(h, from_secrets, true);
            nvs_set_u32(h, "sec", hash);
            nvs_commit(h);
            ESP_LOGI(TAG, "Instellingen uit secrets.h opgeslagen in NVS");
        }
    }

    out.wifi_ssid = nvs_read(h, "ssid");
    out.wifi_password = nvs_read(h, "pass");
    out.calendar_url = nvs_read(h, "ics");
    Settings defaults;
    out.screen_off_min = read_minutes(h, "off", defaults.screen_off_min);
    out.screen_on_min = read_minutes(h, "on", defaults.screen_on_min);
    out.work_loc = nvs_read(h, "work");
    out.home_loc = nvs_read(h, "home");
    out.maps_key = nvs_read(h, "maps_key");
    out.imap_host = nvs_read(h, "imap_host");
    out.imap_user = nvs_read(h, "imap_user");
    out.imap_pass = nvs_read(h, "imap_pass");
    out.nc_url = nvs_read(h, "nc_url");
    out.nc_user = nvs_read(h, "nc_user");
    out.nc_pass = nvs_read(h, "nc_pass");
    uint16_t port = 0;
    out.imap_port = nvs_get_u16(h, "imap_port", &port) == ESP_OK && port > 0 ? port : 993;
    ESP_LOGI(TAG, "Instellingen gelezen uit NVS (%s)", out.wifi_ssid.empty() ? "leeg" : "ok");

    nvs_close(h);
    return !out.wifi_ssid.empty() && !out.calendar_url.empty();
}

bool settings_save(const Settings &s)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK)
        return false;
    write_strings(h, s);
    nvs_set_u16(h, "off", (uint16_t)s.screen_off_min);
    nvs_set_u16(h, "on", (uint16_t)s.screen_on_min);
    write_personal(h, s, false);
    esp_err_t err = nvs_commit(h);
    nvs_close(h);
    ESP_LOGI(TAG, "Instellingen opgeslagen via portaal");
    return err == ESP_OK;
}

bool workday_load(int &date, int &start_min)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK)
        return false;
    uint32_t d = 0;
    uint16_t m = 0;
    bool ok = nvs_get_u32(h, "wd_date", &d) == ESP_OK && nvs_get_u16(h, "wd_start", &m) == ESP_OK;
    nvs_close(h);
    if (ok)
    {
        date = (int)d;
        start_min = m;
    }
    return ok;
}

void workday_save(int date, int start_min)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK)
        return;
    nvs_set_u32(h, "wd_date", (uint32_t)date);
    nvs_set_u16(h, "wd_start", (uint16_t)start_min);
    nvs_commit(h);
    nvs_close(h);
}
