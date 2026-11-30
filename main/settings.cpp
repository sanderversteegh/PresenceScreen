#include "settings.h"

#include <string.h>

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
    for (const char *s : {WIFI_SSID, WIFI_PASSWORD, CALENDAR_ICS_URL})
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
            write_strings(h, Settings{WIFI_SSID, WIFI_PASSWORD, CALENDAR_ICS_URL});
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
    esp_err_t err = nvs_commit(h);
    nvs_close(h);
    ESP_LOGI(TAG, "Instellingen opgeslagen via portaal");
    return err == ESP_OK;
}
