#include "ui.h"

#include <stdio.h>
#include <string.h>
#include <string>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "lvgl.h"

#include "board_config.h"

// ---------------------------------------------------------------------------
// Kleuren
// ---------------------------------------------------------------------------
#define COL_BG        lv_color_hex(0x0F172A)
#define COL_CARD      lv_color_hex(0x1E293B)
#define COL_TEXT      lv_color_hex(0xF8FAFC)
#define COL_MUTED     lv_color_hex(0x94A3B8)
#define COL_DIM       lv_color_hex(0x64748B)
#define COL_ACCENT    lv_color_hex(0x38BDF8)
#define COL_BADGE     lv_color_hex(0x0369A1)
#define COL_TODAY     lv_color_hex(0x22C55E)
#define COL_TODAY_TXT lv_color_hex(0x052E16)
#define COL_PILL      lv_color_hex(0x334155)
#define COL_ERROR     lv_color_hex(0xF87171)

static constexpr int MAX_ROWS = 5;

static const char *const WEEKDAYS[] = {"Zondag", "Maandag", "Dinsdag", "Woensdag", "Donderdag", "Vrijdag", "Zaterdag"};
static const char *const WEEKDAYS_SHORT[] = {"zo", "ma", "di", "wo", "do", "vr", "za"};
static const char *const MONTHS[] = {"januari", "februari", "maart", "april", "mei", "juni",
                                     "juli", "augustus", "september", "oktober", "november", "december"};
static const char *const MONTHS_SHORT[] = {"jan", "feb", "mrt", "apr", "mei", "jun",
                                           "jul", "aug", "sep", "okt", "nov", "dec"};

static lv_obj_t *s_clock;
static lv_obj_t *s_date;
static lv_obj_t *s_list;
static lv_obj_t *s_status;
static lv_obj_t *s_version;
static lv_obj_t *s_blank;
static int s_last_minute = -1;

// ---------------------------------------------------------------------------

static uint32_t tick_cb()
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static void flush_cb(lv_display_t *disp, const lv_area_t *, uint8_t *)
{
    // Direct mode: LVGL tekent rechtstreeks in de framebuffer van het RGB panel
    lv_display_flush_ready(disp);
}

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_label_set_text(l, "");
    return l;
}

static void plain_container(lv_obj_t *o)
{
    lv_obj_remove_style_all(o);
    lv_obj_set_scrollable(o, false);
}

static bool time_valid()
{
    return time(nullptr) > 1700000000; // na 2023 => SNTP heeft gesynchroniseerd
}

static void update_clock()
{
    if (!time_valid())
        return;
    time_t now = time(nullptr);
    struct tm tm;
    localtime_r(&now, &tm);
    if (tm.tm_min == s_last_minute)
        return;
    s_last_minute = tm.tm_min;

    lv_label_set_text_fmt(s_clock, "%02d:%02d", tm.tm_hour, tm.tm_min);
    lv_label_set_text_fmt(s_date, "%s %d %s", WEEKDAYS_SHORT[tm.tm_wday], tm.tm_mday, MONTHS_SHORT[tm.tm_mon]);
}

void ui_init(uint16_t *framebuffer)
{
    lv_init();
    lv_tick_set_cb(tick_cb);

    lv_display_t *disp = lv_display_create(LCD_H_RES, LCD_V_RES);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(disp, framebuffer, nullptr, LCD_H_RES * LCD_V_RES * 2,
                           LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(disp, flush_cb);

    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, COL_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(scr, false);

    // Header
    lv_obj_t *title = make_label(scr, &lv_font_montserrat_28, COL_TEXT);
    lv_label_set_text(title, "Kantoordagen");
    lv_obj_set_pos(title, 24, 26);

    lv_obj_t *subtitle = make_label(scr, &lv_font_montserrat_14, COL_ACCENT);
    lv_label_set_text(subtitle, "PrimeConnect");
    lv_obj_set_pos(subtitle, 26, 62);

    s_clock = make_label(scr, &lv_font_montserrat_28, COL_TEXT);
    lv_label_set_text(s_clock, "--:--");
    lv_obj_align(s_clock, LV_ALIGN_TOP_RIGHT, -24, 26);

    s_date = make_label(scr, &lv_font_montserrat_14, COL_MUTED);
    lv_obj_align(s_date, LV_ALIGN_TOP_RIGHT, -24, 62);

    // Scheidingslijn
    lv_obj_t *line = lv_obj_create(scr);
    plain_container(line);
    lv_obj_set_size(line, LCD_H_RES - 48, 2);
    lv_obj_set_pos(line, 24, 94);
    lv_obj_set_style_bg_color(line, COL_CARD, 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);

    // Lijst
    s_list = lv_obj_create(scr);
    plain_container(s_list);
    lv_obj_set_size(s_list, LCD_H_RES - 40, 320);
    lv_obj_set_pos(s_list, 20, 110);
    lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_list, 10, 0);

    // Status/footer
    s_status = make_label(scr, &lv_font_montserrat_14, COL_DIM);
    lv_obj_align(s_status, LV_ALIGN_BOTTOM_MID, 0, -16);

    s_version = make_label(scr, &lv_font_montserrat_14, lv_color_hex(0x475569));
    lv_obj_align(s_version, LV_ALIGN_BOTTOM_RIGHT, -12, -4);

    update_clock();
}

void ui_set_version(const char *version)
{
    lv_label_set_text(s_version, version);
}

void ui_set_status(const char *text, bool error)
{
    lv_obj_set_style_text_color(s_status, error ? COL_ERROR : COL_DIM, 0);
    lv_label_set_text(s_status, text);
}

static void add_row(const CalEvent &e, time_t now)
{
    struct tm st, en, nw;
    localtime_r(&e.start, &st);
    time_t end_incl = e.all_day ? e.end - 1 : e.end;
    localtime_r(&end_incl, &en);
    localtime_r(&now, &nw);

    // Dagverschil op basis van kalenderdagen (middag-tot-middag voorkomt DST-randgevallen)
    struct tm a = st, b = nw;
    a.tm_hour = b.tm_hour = 12;
    a.tm_min = b.tm_min = a.tm_sec = b.tm_sec = 0;
    a.tm_isdst = b.tm_isdst = -1;
    int days_until = (int)((mktime(&a) - mktime(&b) + 43200) / 86400);
    if (days_until < 0)
        days_until = 0; // event loopt nog (begonnen op een eerdere dag)

    bool today = days_until == 0;

    lv_obj_t *card = lv_obj_create(s_list);
    plain_container(card);
    lv_obj_set_size(card, lv_pct(100), 56);
    lv_obj_set_style_bg_color(card, COL_CARD, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 14, 0);
    if (today)
    {
        lv_obj_set_style_border_color(card, COL_TODAY, 0);
        lv_obj_set_style_border_width(card, 2, 0);
    }

    // Datum-badge
    lv_obj_t *badge = lv_obj_create(card);
    plain_container(badge);
    lv_obj_set_size(badge, 42, 42);
    lv_obj_align(badge, LV_ALIGN_LEFT_MID, 7, 0);
    lv_obj_set_style_radius(badge, 10, 0);
    lv_obj_set_style_bg_color(badge, today ? COL_TODAY : COL_BADGE, 0);
    lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);

    lv_obj_t *daynum = make_label(badge, &lv_font_montserrat_20, today ? COL_TODAY_TXT : COL_TEXT);
    lv_label_set_text_fmt(daynum, "%d", st.tm_mday);
    lv_obj_center(daynum);

    // Dagnaam + datum/tijd
    lv_obj_t *name = make_label(card, &lv_font_montserrat_20, COL_TEXT);
    lv_label_set_text(name, WEEKDAYS[st.tm_wday]);
    lv_obj_set_pos(name, 62, 6);

    char when[64];
    if (e.all_day)
        snprintf(when, sizeof(when), "%d %s", st.tm_mday, MONTHS[st.tm_mon]);
    else
        snprintf(when, sizeof(when), "%d %s, %02d:%02d - %02d:%02d", st.tm_mday, MONTHS[st.tm_mon],
                 st.tm_hour, st.tm_min, en.tm_hour, en.tm_min);
    lv_obj_t *sub = make_label(card, &lv_font_montserrat_14, COL_MUTED);
    lv_label_set_text(sub, when);
    lv_obj_set_pos(sub, 62, 32);

    // Label rechts: Vandaag / Morgen / over N dagen
    if (days_until <= 1)
    {
        lv_obj_t *pill = make_label(card, &lv_font_montserrat_14, today ? COL_TODAY_TXT : COL_TEXT);
        lv_label_set_text(pill, today ? "Vandaag" : "Morgen");
        lv_obj_set_style_bg_color(pill, today ? COL_TODAY : COL_PILL, 0);
        lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(pill, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_pad_hor(pill, 12, 0);
        lv_obj_set_style_pad_ver(pill, 4, 0);
        lv_obj_align(pill, LV_ALIGN_RIGHT_MID, -12, 0);
    }
    else
    {
        lv_obj_t *in = make_label(card, &lv_font_montserrat_14, COL_DIM);
        lv_label_set_text_fmt(in, "over %d dagen", days_until);
        lv_obj_align(in, LV_ALIGN_RIGHT_MID, -14, 0);
    }
}

void ui_show_events(const std::vector<CalEvent> &events)
{
    lv_obj_clean(s_list);
    time_t now = time(nullptr);

    if (events.empty())
    {
        lv_obj_t *empty = make_label(s_list, &lv_font_montserrat_20, COL_MUTED);
        lv_label_set_text(empty, "Geen kantoordagen gepland");
        lv_obj_set_style_pad_top(empty, 120, 0);
        lv_obj_set_width(empty, lv_pct(100));
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
    }

    int shown = 0;
    for (const auto &e : events)
    {
        if (shown == MAX_ROWS)
            break;
        add_row(e, now);
        shown++;
    }

    struct tm tm;
    localtime_r(&now, &tm);
    char status[64];
    int more = (int)events.size() - shown;
    if (more > 0)
        snprintf(status, sizeof(status), "+%d meer gepland   -   bijgewerkt %02d:%02d", more, tm.tm_hour, tm.tm_min);
    else
        snprintf(status, sizeof(status), "Bijgewerkt %02d:%02d", tm.tm_hour, tm.tm_min);
    ui_set_status(status);
}

void ui_show_setup(const char *ap_ssid, const char *ap_pass, const char *address)
{
    lv_obj_clean(s_list);

    lv_obj_t *box = lv_obj_create(s_list);
    plain_container(box);
    lv_obj_set_size(box, lv_pct(100), 320);

    lv_obj_t *title = make_label(box, &lv_font_montserrat_20, COL_TEXT);
    lv_label_set_text(title, "Instellen via je telefoon");
    lv_obj_set_pos(title, 4, 4);

    // QR-code om direct met het netwerk te verbinden (camera-app op iOS/Android)
    lv_obj_t *qr_bg = lv_obj_create(box);
    plain_container(qr_bg);
    lv_obj_set_size(qr_bg, 180, 180);
    lv_obj_set_pos(qr_bg, 4, 48);
    lv_obj_set_style_bg_color(qr_bg, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(qr_bg, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(qr_bg, 10, 0);

    char qr_data[96];
    snprintf(qr_data, sizeof(qr_data), "WIFI:T:WPA;S:%s;P:%s;;", ap_ssid, ap_pass);
    lv_obj_t *qr = lv_qrcode_create(qr_bg);
    lv_qrcode_set_size(qr, 160);
    lv_qrcode_set_dark_color(qr, lv_color_black());
    lv_qrcode_set_light_color(qr, lv_color_white());
    lv_qrcode_update(qr, qr_data, strlen(qr_data));
    lv_obj_center(qr);

    lv_obj_t *hint = make_label(box, &lv_font_montserrat_14, COL_MUTED);
    lv_label_set_text(hint, "Scan met de camera");
    lv_obj_set_width(hint, 180);
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(hint, 4, 236);

    // Uitleg rechts
    lv_obj_t *col = lv_obj_create(box);
    plain_container(col);
    lv_obj_set_size(col, 236, 260);
    lv_obj_set_pos(col, 204, 48);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 4, 0);

    auto line = [col](const lv_font_t *font, lv_color_t color, const char *text, int gap_before)
    {
        lv_obj_t *l = make_label(col, font, color);
        lv_label_set_text(l, text);
        lv_obj_set_width(l, lv_pct(100));
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_pad_top(l, gap_before, 0);
    };

    char pass_text[40];
    snprintf(pass_text, sizeof(pass_text), "Wachtwoord: %s", ap_pass);

    line(&lv_font_montserrat_14, COL_MUTED, "1. Verbind met WiFi-netwerk", 0);
    line(&lv_font_montserrat_20, COL_TEXT, ap_ssid, 0);
    line(&lv_font_montserrat_14, COL_TEXT, pass_text, 0);
    line(&lv_font_montserrat_14, COL_MUTED, "2. Open in de browser", 18);
    line(&lv_font_montserrat_20, COL_ACCENT, address, 0);
    line(&lv_font_montserrat_14, COL_DIM, "Meestal opent de pagina vanzelf.", 0);
}

void ui_set_blank(bool blank)
{
    if (!s_blank)
    {
        // Zwart vlak over alles heen (top layer ligt boven elk scherm)
        s_blank = lv_obj_create(lv_layer_top());
        plain_container(s_blank);
        lv_obj_set_size(s_blank, LCD_H_RES, LCD_V_RES);
        lv_obj_set_style_bg_color(s_blank, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(s_blank, LV_OPA_COVER, 0);
    }
    if (blank)
        lv_obj_remove_flag(s_blank, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(s_blank, LV_OBJ_FLAG_HIDDEN);
    lv_refr_now(nullptr);
}

void ui_refresh_now()
{
    update_clock();
    lv_refr_now(nullptr);
}

void ui_run_for(uint32_t ms)
{
    int64_t until = esp_timer_get_time() + (int64_t)ms * 1000;
    while (esp_timer_get_time() < until)
    {
        update_clock();
        uint32_t wait = lv_timer_handler();
        if (wait > 200)
            wait = 200;
        vTaskDelay(pdMS_TO_TICKS(wait) > 0 ? pdMS_TO_TICKS(wait) : 1);
    }
}
