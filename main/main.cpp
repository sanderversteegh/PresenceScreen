#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <atomic>
#include <vector>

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
#include "services.h"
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

// Persoonlijke pagina
#define WORKDAY_MINUTES         (8 * 60 + 30) // einde werkdag = start + 8:30, naar boven afgerond op een half uur
#define PERSONAL_REFRESH_MIN    5             // Buienradar, mail en Talk
#define ROUTE_BEFORE_END_MIN    30            // reistijd tonen vanaf zo lang voor het einde
#define ROUTE_REFRESH_MIN       5

static constexpr int64_t US_PER_MIN = 60LL * 1000000;

static Settings s_settings;
static bool s_office_today;       // vandaag staat er een kantoordag in de agenda
static int s_work_date;           // JJJJMMDD van de opgeslagen starttijd (0 = geen)
static int s_work_start = -1;     // starttijd in minuten na middernacht
static bool s_personal;           // persoonlijke pagina zichtbaar
static std::atomic<bool> s_wake{false}; // wachten afbreken (na aanraken)
static int64_t s_next_personal_us;
static int64_t s_next_route_us;

static void show_status(const char *text, bool error)
{
    ui_set_status(text, error);
    ui_refresh_now();
}

static bool time_valid()
{
    return time(nullptr) > 1700000000;
}

static struct tm local_now()
{
    time_t now = time(nullptr);
    struct tm tm;
    localtime_r(&now, &tm);
    return tm;
}

static int date_key(const struct tm &tm)
{
    return (tm.tm_year + 1900) * 10000 + (tm.tm_mon + 1) * 100 + tm.tm_mday;
}

static int date_key(time_t t)
{
    struct tm tm;
    localtime_r(&t, &tm);
    return date_key(tm);
}

static int work_end_min()
{
    return (s_work_start + WORKDAY_MINUTES + 29) / 30 * 30;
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
        if (touch_read())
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

// ---------------------------------------------------------------------------
// Persoonlijke pagina
// ---------------------------------------------------------------------------

static void show_personal(bool show)
{
    s_personal = show;
    ui_show_personal(show);
    if (show)
    {
        ui_set_workday(s_work_start, work_end_min());
        s_next_personal_us = 0; // meteen gegevens ophalen
        s_next_route_us = 0;
        s_wake = true;
    }
    ui_refresh_now();
}

// Aanraken van de agendapagina
static void on_agenda_tap()
{
    if (!time_valid())
        return;
    struct tm tm = local_now();
    int today = date_key(tm);

    if (!s_office_today && s_work_date != today)
    {
        ui_set_status("Vandaag is geen kantoordag", false);
        return;
    }
    if (s_work_date != today)
    {
        // Eerste aanraking vandaag: starttijd vastleggen
        s_work_date = today;
        s_work_start = tm.tm_hour * 60 + tm.tm_min;
        workday_save(s_work_date, s_work_start);
        ESP_LOGI(TAG, "Werkdag gestart om %02d:%02d", tm.tm_hour, tm.tm_min);
    }
    show_personal(true);
}

static void on_back()
{
    show_personal(false);
}

static void update_route(int now_min)
{
    int end = work_end_min();
    if (now_min < end - ROUTE_BEFORE_END_MIN)
    {
        char from[24];
        int t = end - ROUTE_BEFORE_END_MIN;
        snprintf(from, sizeof(from), "vanaf %02d:%02d", t / 60, t % 60);
        ui_set_route("-", from, false);
        return;
    }

    RouteInfo r = route_fetch(s_settings.work_loc, s_settings.home_loc, s_settings.maps_key);
    if (!r.ok)
    {
        ui_set_route("-", r.error.c_str(), r.error != "Niet ingesteld");
        return;
    }
    char value[24], sub[40];
    snprintf(value, sizeof(value), "%d min", r.minutes);
    if (r.delay_minutes > 0)
        snprintf(sub, sizeof(sub), "+%d min door files", r.delay_minutes);
    else
        snprintf(sub, sizeof(sub), "geen vertraging");
    ui_set_route(value, sub, r.delay_minutes >= 10);
}

// Ververst wat er op de persoonlijke pagina moet (alleen als die zichtbaar is)
static void update_personal(bool screen_on)
{
    if (!s_personal || !screen_on)
        return;
    int64_t now_us = esp_timer_get_time();
    struct tm tm = local_now();
    int now_min = tm.tm_hour * 60 + tm.tm_min;

    ui_set_evening(now_min >= work_end_min());

    if (now_us >= s_next_personal_us)
    {
        s_next_personal_us = now_us + PERSONAL_REFRESH_MIN * US_PER_MIN;
        RainInfo rain = rain_fetch(s_settings.work_loc);
        ui_set_rain(rain, rain_summary(rain));
        ui_refresh_now();
        // Mail via Nextcloud, tenzij er een eigen IMAP-server is ingevuld
        if (!s_settings.imap_host.empty())
            ui_set_mail(mail_unread(s_settings.imap_host, s_settings.imap_port, s_settings.imap_user, s_settings.imap_pass));
        else
            ui_set_mail(nc_mail_unread(s_settings.nc_url, s_settings.nc_user, s_settings.nc_pass));
        ui_refresh_now();
        ui_set_talk(talk_unread(s_settings.nc_url, s_settings.nc_user, s_settings.nc_pass));
        ui_refresh_now();
    }
    if (now_us >= s_next_route_us)
    {
        s_next_route_us = now_us + ROUTE_REFRESH_MIN * US_PER_MIN;
        update_route(now_min);
        ui_refresh_now();
    }
}

// Nieuwe dag: terug naar de agendapagina
static void check_new_day()
{
    if (s_personal && time_valid() && date_key(local_now()) != s_work_date)
        show_personal(false);
}

// ---------------------------------------------------------------------------
// Scherm 's nachts uit
// ---------------------------------------------------------------------------

// Scherm 's nachts uit (tijden uit de instellingen). Zonder geldige tijd blijft het aan.
// Geeft true terug als het scherm aan staat.
static bool apply_screen_schedule()
{
    static int state = -1; // -1 = nog niet gezet, 0 = aan, 1 = uit
    bool off = false;
    if (time_valid())
    {
        struct tm tm = local_now();
        off = settings_screen_off_at(s_settings, tm.tm_hour * 60 + tm.tm_min);
    }
    if (state != (int)off)
    {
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
    return !off;
}

// Wacht `ms` milliseconden (of tot er iets aangeraakt is) en houdt het scherm bij
static void wait_ms(uint32_t ms)
{
    int64_t until = esp_timer_get_time() + (int64_t)ms * 1000;
    int64_t next_check = 0;
    while (esp_timer_get_time() < until && !s_wake)
    {
        if (esp_timer_get_time() >= next_check)
        {
            apply_screen_schedule();
            next_check = esp_timer_get_time() + 15 * 1000000LL;
        }
        ui_run_for(100);
    }
    s_wake = false;
    apply_screen_schedule();
}

// ---------------------------------------------------------------------------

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
    bool have_settings = settings_load(s_settings);
    net_init();

    if (!have_settings)
        portal_run(s_settings, 0, "Nog geen instellingen"); // wachten op het portaal

    if (touch_requests_portal())
        portal_run(s_settings, PORTAL_RETRY_MINUTES, "Instellingen geopend via aanraken");

    show_status("Verbinden met WiFi...", false);

    if (net_connect(s_settings.wifi_ssid.c_str(), s_settings.wifi_password.c_str(), 30000))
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
        portal_run(s_settings, PORTAL_RETRY_MINUTES, "Kan geen verbinding maken met de WiFi");
    }

    show_status("Tijd synchroniseren...", false);
    net_sync_time(20000);

    // Werkdag van vandaag na een herstart: meteen weer de persoonlijke pagina
    workday_load(s_work_date, s_work_start);
    ui_enable_touch(on_agenda_tap, on_back);

    int64_t last_ota_check_us = 0;
    bool ota_checked = false;
    int64_t offline_since_us = 0;
    int64_t next_calendar_us = 0;
    bool restored = false;

    while (true)
    {
        uint32_t next_ms = 15 * 1000;
        bool screen_on = apply_screen_schedule();

        if (net_is_connected())
            offline_since_us = 0;

        if (!net_is_connected())
        {
            // Lang geen WiFi: herstarten, dan volgt zo nodig het instelportaal
            int64_t now_us = esp_timer_get_time();
            if (offline_since_us == 0)
                offline_since_us = now_us;
            else if (now_us - offline_since_us > (int64_t)OFFLINE_RESTART_MINUTES * US_PER_MIN)
                esp_restart();

            ui_set_status("Geen WiFi verbinding", true);
            next_ms = 30 * 1000;
        }
        else if (!time_valid())
        {
            ui_set_status("Wachten op tijdsynchronisatie...", true);
            next_ms = 10 * 1000;
        }
        else
        {
            if (!restored)
            {
                restored = true;
                if (s_work_date == date_key(local_now()) && s_work_start >= 0)
                    show_personal(true);
            }
            check_new_day();

            // Bij opstarten en daarna elke OTA_CHECK_HOURS uur op updates controleren
            int64_t now_us = esp_timer_get_time();
            if (!ota_checked || now_us - last_ota_check_us >= (int64_t)OTA_CHECK_HOURS * 60 * US_PER_MIN)
            {
                ota_checked = true;
                last_ota_check_us = now_us;
                show_status("Controleren op updates...", false);
                ota_check_and_update(OTA_GITHUB_REPO, show_status); // herstart bij een update
            }

            if (now_us >= next_calendar_us)
            {
                show_status("Agenda ophalen...", false);
                CalResult r = calendar_fetch(s_settings.calendar_url.c_str(), CALENDAR_MATCH);
                if (r.ok)
                {
                    int today = date_key(time(nullptr));
                    s_office_today = false;
                    for (const auto &e : r.events)
                        if (date_key(e.start) <= today && today <= date_key(e.all_day ? e.end - 1 : e.end))
                            s_office_today = true;
                    ui_show_events(r.events);
                    next_calendar_us = esp_timer_get_time() + REFRESH_MINUTES * US_PER_MIN;
                }
                else
                {
                    ESP_LOGE(TAG, "Agenda ophalen mislukt: %s", r.error.c_str());
                    ui_set_status(("Ophalen mislukt: " + r.error).c_str(), true);
                    next_calendar_us = esp_timer_get_time() + US_PER_MIN;
                }
            }

            update_personal(screen_on);
        }

        wait_ms(next_ms);
    }
}

extern "C" void app_main()
{
    // Eigen task met ruime stack: LVGL + TLS (HTTPS) + OTA hebben meer nodig dan de main task
    xTaskCreatePinnedToCore(app_task, "app", 16 * 1024, nullptr, 5, nullptr, 1);
}
