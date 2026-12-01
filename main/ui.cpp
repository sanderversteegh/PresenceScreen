#include "ui.h"

#include <stdio.h>
#include <string.h>
#include <math.h>
#include <string>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "lvgl.h"

#include "board_config.h"
#include "touch.h"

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
#define COL_RAIN      lv_color_hex(0x38BDF8)
#define COL_EVENING   lv_color_hex(0x16A34A)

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
static lv_obj_t *s_title;
static lv_obj_t *s_subtitle;
static lv_obj_t *s_tap;          // onzichtbaar vlak over de agendapagina: aanraken = persoonlijke pagina
static lv_obj_t *s_back;         // knop "Agenda" op de persoonlijke pagina
static lv_obj_t *s_personal;
static lv_obj_t *s_rain_text;
static lv_obj_t *s_rain_bars[24];
static lv_obj_t *s_rain_from;
static lv_obj_t *s_rain_to;
static lv_obj_t *s_mail_value;
static lv_obj_t *s_mail_sub;
static lv_obj_t *s_talk_value;
static lv_obj_t *s_talk_sub;
static lv_obj_t *s_route_value;
static lv_obj_t *s_route_sub;
static lv_obj_t *s_evening;
static void (*s_on_tap)();
static void (*s_on_back)();

static void create_personal_page(lv_obj_t *scr);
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
    s_title = make_label(scr, &lv_font_montserrat_28, COL_TEXT);
    lv_label_set_text(s_title, "Kantoordagen");
    lv_obj_set_pos(s_title, 24, 26);

    s_subtitle = make_label(scr, &lv_font_montserrat_14, COL_ACCENT);
    lv_label_set_text(s_subtitle, "PrimeConnect");
    lv_obj_set_pos(s_subtitle, 26, 62);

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

    create_personal_page(scr);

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

// ---------------------------------------------------------------------------
// Persoonlijke pagina
// ---------------------------------------------------------------------------

static lv_obj_t *make_card(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *card = lv_obj_create(parent);
    plain_container(card);
    lv_obj_set_pos(card, x, y);
    lv_obj_set_size(card, w, h);
    lv_obj_set_style_bg_color(card, COL_CARD, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 14, 0);
    return card;
}

static lv_obj_t *card_title(lv_obj_t *card, const char *text)
{
    lv_obj_t *l = make_label(card, &lv_font_montserrat_14, COL_MUTED);
    lv_label_set_text(l, text);
    lv_obj_set_pos(l, 14, 10);
    return l;
}

// Kaartje met een groot getal en een regel eronder (mail, Talk)
static void make_count_card(lv_obj_t *parent, int x, const char *title, lv_obj_t **value, lv_obj_t **sub)
{
    lv_obj_t *card = make_card(parent, x, 128, 215, 72);
    card_title(card, title);
    *value = make_label(card, &lv_font_montserrat_28, COL_TEXT);
    lv_label_set_text(*value, "-");
    lv_obj_set_pos(*value, 14, 30);
    *sub = make_label(card, &lv_font_montserrat_14, COL_DIM);
    lv_obj_set_width(*sub, 130);
    lv_label_set_long_mode(*sub, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(*sub, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(*sub, LV_ALIGN_BOTTOM_RIGHT, -12, -14);
}

static void tap_event(lv_event_t *)
{
    if (s_on_tap)
        s_on_tap();
}

static void back_event(lv_event_t *)
{
    if (s_on_back)
        s_on_back();
}

static void create_personal_page(lv_obj_t *scr)
{
    s_personal = lv_obj_create(scr);
    plain_container(s_personal);
    lv_obj_set_size(s_personal, LCD_H_RES - 40, 320);
    lv_obj_set_pos(s_personal, 20, 110);
    lv_obj_set_hidden(s_personal, true);

    // Buienradar: samenvatting + staafjes per 5 minuten
    lv_obj_t *rain = make_card(s_personal, 0, 0, LCD_H_RES - 40, 118);
    card_title(rain, "Buienradar");
    s_rain_text = make_label(rain, &lv_font_montserrat_20, COL_TEXT);
    lv_label_set_text(s_rain_text, "Laden...");
    lv_obj_set_pos(s_rain_text, 14, 30);
    for (int i = 0; i < 24; i++)
    {
        s_rain_bars[i] = lv_obj_create(rain);
        plain_container(s_rain_bars[i]);
        lv_obj_set_size(s_rain_bars[i], 12, 2);
        lv_obj_set_style_bg_color(s_rain_bars[i], COL_PILL, 0);
        lv_obj_set_style_bg_opa(s_rain_bars[i], LV_OPA_COVER, 0);
        lv_obj_set_style_radius(s_rain_bars[i], 2, 0);
        lv_obj_align(s_rain_bars[i], LV_ALIGN_BOTTOM_LEFT, 14 + i * 17, -26);
    }
    s_rain_from = make_label(rain, &lv_font_montserrat_14, COL_DIM);
    lv_obj_align(s_rain_from, LV_ALIGN_BOTTOM_LEFT, 14, -6);
    s_rain_to = make_label(rain, &lv_font_montserrat_14, COL_DIM);
    lv_obj_align(s_rain_to, LV_ALIGN_BOTTOM_RIGHT, -14, -6);

    make_count_card(s_personal, 0, "Mail", &s_mail_value, &s_mail_sub);
    make_count_card(s_personal, 225, "Talk", &s_talk_value, &s_talk_sub);

    // Reistijd naar huis
    lv_obj_t *route = make_card(s_personal, 0, 210, LCD_H_RES - 40, 58);
    lv_obj_t *route_title = card_title(route, "Naar huis");
    lv_obj_align(route_title, LV_ALIGN_LEFT_MID, 14, 0);
    s_route_value = make_label(route, &lv_font_montserrat_20, COL_TEXT);
    lv_label_set_text(s_route_value, "-");
    lv_obj_align(s_route_value, LV_ALIGN_LEFT_MID, 100, 0);
    s_route_sub = make_label(route, &lv_font_montserrat_14, COL_DIM);
    lv_obj_align(s_route_sub, LV_ALIGN_RIGHT_MID, -14, 0);

    // Groene balk aan het eind van de dag
    s_evening = lv_obj_create(s_personal);
    plain_container(s_evening);
    lv_obj_set_size(s_evening, LCD_H_RES - 40, 42);
    lv_obj_set_pos(s_evening, 0, 278);
    lv_obj_set_style_bg_color(s_evening, COL_EVENING, 0);
    lv_obj_set_style_bg_opa(s_evening, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_evening, 14, 0);
    lv_obj_t *ev = make_label(s_evening, &lv_font_montserrat_20, lv_color_white());
    lv_label_set_text(ev, "Goedenavond");
    lv_obj_center(ev);
    lv_obj_set_hidden(s_evening, true);

    // Knop terug naar de agenda (op de plek van de titel)
    s_back = lv_button_create(scr);
    lv_obj_set_size(s_back, 150, 44);
    lv_obj_set_pos(s_back, 20, 12);
    lv_obj_set_style_bg_color(s_back, COL_PILL, 0);
    lv_obj_set_style_radius(s_back, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_shadow_width(s_back, 0, 0);
    lv_obj_t *bl = make_label(s_back, &lv_font_montserrat_20, COL_TEXT);
    lv_label_set_text(bl, LV_SYMBOL_LEFT " Agenda");
    lv_obj_center(bl);
    lv_obj_add_event_cb(s_back, back_event, LV_EVENT_CLICKED, nullptr);
    lv_obj_set_hidden(s_back, true);

    // Aanraakvlak over de agendapagina (bovenop alles, onder de zwarte nachtlaag)
    s_tap = lv_obj_create(scr);
    plain_container(s_tap);
    lv_obj_set_size(s_tap, LCD_H_RES, LCD_V_RES);
    lv_obj_add_event_cb(s_tap, tap_event, LV_EVENT_CLICKED, nullptr);
    lv_obj_set_hidden(s_tap, true); // pas actief met ui_enable_touch
}

static void indev_read(lv_indev_t *, lv_indev_data_t *data)
{
    int x, y;
    bool pressed = touch_read(&x, &y);
    data->point.x = x;
    data->point.y = y;
    data->state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void set_hidden(lv_obj_t *o, bool hidden)
{
    if (hidden)
        lv_obj_set_hidden(o, true);
    else
        lv_obj_set_hidden(o, false);
}

void ui_enable_touch(void (*on_agenda_tap)(), void (*on_back)())
{
    s_on_tap = on_agenda_tap;
    s_on_back = on_back;
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, indev_read);
    set_hidden(s_tap, !lv_obj_is_hidden(s_personal));
}

void ui_show_personal(bool show)
{
    set_hidden(s_personal, !show);
    set_hidden(s_back, !show);
    set_hidden(s_list, show);
    set_hidden(s_title, show);
    set_hidden(s_tap, show || !s_on_tap);
    if (!show)
        lv_label_set_text(s_subtitle, "PrimeConnect");
}

void ui_set_workday(int start_min, int end_min)
{
    lv_label_set_text_fmt(s_subtitle, "Gestart %02d:%02d  -  einde werkdag %02d:%02d", start_min / 60, start_min % 60,
                          (end_min / 60) % 24, end_min % 60);
}

void ui_set_rain(const RainInfo &r, const std::string &summary)
{
    lv_label_set_text(s_rain_text, summary.c_str());
    lv_obj_set_style_text_color(s_rain_text, r.ok ? COL_TEXT : COL_ERROR, 0);
    for (int i = 0; i < 24; i++)
    {
        float mm = i < r.count ? r.mm[i] : 0;
        // Hoogte: 2 px = droog, tot 40 px bij 5 mm/u of meer
        int h = mm < 0.1f ? 2 : 6 + (int)(34 * fminf(mm, 5.0f) / 5.0f);
        lv_obj_set_height(s_rain_bars[i], h);
        lv_obj_set_style_bg_color(s_rain_bars[i], mm < 0.1f ? COL_PILL : COL_RAIN, 0);
    }
    lv_label_set_text(s_rain_from, r.count > 0 ? r.time[0] : "");
    lv_label_set_text(s_rain_to, r.count > 0 ? r.time[r.count - 1] : "");
}

static void set_count(lv_obj_t *value, lv_obj_t *sub, const CountInfo &c, const char *sub_text)
{
    if (c.ok)
    {
        lv_label_set_text_fmt(value, "%d", c.count);
        lv_obj_set_style_text_color(value, c.count > 0 ? COL_ACCENT : COL_TEXT, 0);
        lv_label_set_text(sub, sub_text);
        lv_obj_set_style_text_color(sub, COL_DIM, 0);
    }
    else
    {
        lv_label_set_text(value, "-");
        lv_obj_set_style_text_color(value, COL_DIM, 0);
        lv_label_set_text(sub, c.error.c_str());
        lv_obj_set_style_text_color(sub, c.error == "Niet ingesteld" ? COL_DIM : COL_ERROR, 0);
    }
}

void ui_set_mail(const CountInfo &c)
{
    set_count(s_mail_value, s_mail_sub, c, "ongelezen");
}

void ui_set_talk(const CountInfo &c)
{
    char sub[40];
    if (c.groups > 0)
        snprintf(sub, sizeof(sub), "in %d gesprek%s", c.groups, c.groups == 1 ? "" : "ken");
    else
        snprintf(sub, sizeof(sub), "ongelezen");
    set_count(s_talk_value, s_talk_sub, c, sub);
}

void ui_set_route(const char *value, const char *sub, bool warn)
{
    lv_label_set_text(s_route_value, value);
    lv_label_set_text(s_route_sub, sub);
    lv_obj_set_style_text_color(s_route_sub, warn ? COL_ERROR : COL_DIM, 0);
}

void ui_set_evening(bool show)
{
    set_hidden(s_evening, !show);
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
        lv_obj_set_hidden(s_blank, false);
    else
        lv_obj_set_hidden(s_blank, true);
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
