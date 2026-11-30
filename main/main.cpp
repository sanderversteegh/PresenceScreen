#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"

#include "calendar.h"
#include "lcd.h"
#include "net.h"
#include "ota.h"
#include "portal.h"
#include "settings.h"
#include "touch.h"
#include "ui.h"

static const char *TAG = "APP";

// Afspraken waarvan de titel dit bevat (hoofdletterongevoelig) tellen als kantoordag
#define CALENDAR_MATCH      "primeconnect"
#define REFRESH_MINUTES     15
#define TIMEZONE            "CET-1CEST,M3.5.0,M10.5.0/3" // Europe/Amsterdam

// GitHub repo (eigenaar/naam) met de firmware releases
#define OTA_GITHUB_REPO     "sanderversteegh/PresenceScreen"
#define OTA_CHECK_HOURS     6

// Instelportaal: na zoveel minuten zonder bezoek opnieuw proberen te verbinden
#define PORTAL_RETRY_MINUTES    10
// Bij opstarten: zo lang kan het scherm aangeraakt worden om het portaal te openen,
// en zo lang moet je dan blijven aanraken
#define TOUCH_WINDOW_MS         3000
#define TOUCH_HOLD_MS           2000
// Tijdens gebruik: na zoveel minuten zonder WiFi herstarten (daarna eventueel het portaal)
#define OFFLINE_RESTART_MINUTES 10

static void show_status(const char *text, bool error)
{
    ui_set_status(text, error);
    ui_refresh_now();
}

// Aanraken tijdens het opstarten (en vasthouden) opent het instelportaal
static bool touch_requests_portal()
{
    if (!touch_init())
        return false;

    show_status("Scherm aanraken = instellingen openen", false);
    int64_t start = esp_timer_get_time();
    int64_t pressed_since = 0;
    while (esp_timer_get_time() - start < (int64_t)TOUCH_WINDOW_MS * 1000 || pressed_since)
    {
        int64_t now = esp_timer_get_time();
        if (touch_pressed())
        {
            if (!pressed_since)
            {
                pressed_since = now;
                show_status("Blijf aanraken om de instellingen te openen...", false);
            }
            else if (now - pressed_since >= (int64_t)TOUCH_HOLD_MS * 1000)
                return true;
        }
        else if (pressed_since)
        {
            pressed_since = 0;
            show_status("Scherm aanraken = instellingen openen", false);
        }
        ui_run_for(50);
    }
    return false;
}

// Scherm 's nachts uit (tijden uit de instellingen). Zonder geldige tijd blijft het aan.
static void apply_screen_schedule(const Settings &settings)
{
    static int state = -1; // -1 = nog niet gezet, 0 = aan, 1 = uit
    bool off = false;
    time_t now = time(nullptr);
    if (now > 1700000000)
    {
        struct tm tm;
        localtime_r(&now, &tm);
        off = settings_screen_off_at(settings, tm.tm_hour * 60 + tm.tm_min);
    }
    if (state == (int)off)
        return;
    state = off;
    ESP_LOGI(TAG, "Scherm %s", off ? "uit" : "aan");
    if (off)
    {
        lcd_backlight(false);
        ui_set_blank(true);
    }
    else
    {
        ui_set_blank(false);
        lcd_backlight(true);
    }
}

// Wacht `ms` milliseconden en controleert ondertussen of het scherm aan/uit moet
static void wait_ms(const Settings &settings, uint32_t ms)
{
    while (ms > 0)
    {
        uint32_t step = ms < 15000 ? ms : 15000;
        apply_screen_schedule(settings);
        ui_run_for(step);
        ms -= step;
    }
    apply_screen_schedule(settings);
}

static void app_task(void *)
{
    setenv("TZ", TIMEZONE, 1);
    tzset();

    ESP_LOGI(TAG, "Firmware versie %s", ota_current_version());

    uint16_t *fb = lcd_init();
    ui_init(fb);
    ui_set_version(ota_current_version());

    lcd_backlight(true);

    // Eerst de instellingen: dat initialiseert NVS, en de WiFi-driver heeft NVS nodig
    Settings settings;
    bool have_settings = settings_load(settings);
    net_init();

    if (!have_settings)
        portal_run(settings, 0, "Nog geen instellingen"); // wachten op het portaal

    if (touch_requests_portal())
        portal_run(settings, PORTAL_RETRY_MINUTES, "Instellingen geopend via aanraken");

    show_status("Verbinden met WiFi...", false);

    if (net_connect(settings.wifi_ssid.c_str(), settings.wifi_password.c_str(), 30000))
    {
        // Netwerk werkt: nieuwe firmware (na OTA) is in orde
        ota_mark_valid();
    }
    else
    {
        if (ota_pending_verify())
        {
            show_status("Nieuwe firmware werkt niet, terug naar vorige versie...", true);
            vTaskDelay(pdMS_TO_TICKS(2000));
            ota_rollback();
        }
        portal_run(settings, PORTAL_RETRY_MINUTES, "Kan geen verbinding maken met de WiFi");
    }

    show_status("Tijd synchroniseren...", false);
    net_sync_time(20000);

    int64_t last_ota_check_us = 0;
    bool ota_checked = false;
    int64_t offline_since_us = 0;

    while (true)
    {
        uint32_t next_ms = REFRESH_MINUTES * 60 * 1000;

        if (net_is_connected())
            offline_since_us = 0;

        if (!net_is_connected())
        {
            // Lang geen WiFi: herstarten, dan volgt zo nodig het instelportaal
            int64_t now_us = esp_timer_get_time();
            if (offline_since_us == 0)
                offline_since_us = now_us;
            else if (now_us - offline_since_us > (int64_t)OFFLINE_RESTART_MINUTES * 60 * 1000000)
                esp_restart();

            ui_set_status("Geen WiFi verbinding", true);
            next_ms = 30 * 1000;
        }
        else if (time(nullptr) < 1700000000)
        {
            ui_set_status("Wachten op tijdsynchronisatie...", true);
            next_ms = 10 * 1000;
        }
        else
        {
            // Bij opstarten en daarna elke OTA_CHECK_HOURS uur op updates controleren
            int64_t now_us = esp_timer_get_time();
            if (!ota_checked || now_us - last_ota_check_us >= (int64_t)OTA_CHECK_HOURS * 3600 * 1000000)
            {
                ota_checked = true;
                last_ota_check_us = now_us;
                show_status("Controleren op updates...", false);
                ota_check_and_update(OTA_GITHUB_REPO, show_status); // herstart bij een update
            }

            show_status("Agenda ophalen...", false);

            CalResult r = calendar_fetch(settings.calendar_url.c_str(), CALENDAR_MATCH);
            if (r.ok)
            {
                ui_show_events(r.events);
            }
            else
            {
                ESP_LOGE(TAG, "Agenda ophalen mislukt: %s", r.error.c_str());
                ui_set_status(("Ophalen mislukt: " + r.error).c_str(), true);
                next_ms = 60 * 1000;
            }
        }

        wait_ms(settings, next_ms);
    }
}

extern "C" void app_main()
{
    // Eigen task met ruime stack: LVGL + TLS (HTTPS) + OTA hebben meer nodig dan de main task
    xTaskCreatePinnedToCore(app_task, "app", 16 * 1024, nullptr, 5, nullptr, 1);
}
