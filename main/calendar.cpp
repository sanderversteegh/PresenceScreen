#include "calendar.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <algorithm>

#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"

static const char *TAG = "CAL";

// Hoe ver vooruit herhalende afspraken worden uitgevouwen
static constexpr int HORIZON_DAYS = 90;

// ---------------------------------------------------------------------------
// Datum/tijd
// ---------------------------------------------------------------------------

// Aantal dagen sinds 1970-01-01 (proleptisch Gregoriaans), H. Hinnant.
static int64_t days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const int yoe = y - era * 400;
    const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t)era * 146097 + doe - 719468;
}

static void civil_from_days(int64_t z, int &y, int &m, int &d)
{
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int doe = (int)(z - era * 146097);
    const int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    y = (int)(yoe + era * 400) + (m <= 2);
}

// 0 = zondag ... 6 = zaterdag (zelfde als tm_wday). 1970-01-01 was een donderdag.
static int weekday_from_days(int64_t z)
{
    return (int)(((z % 7) + 7 + 4) % 7);
}

static int days_in_month(int y, int m)
{
    int ny = m == 12 ? y + 1 : y;
    int nm = m == 12 ? 1 : m + 1;
    return (int)(days_from_civil(ny, nm, 1) - days_from_civil(y, m, 1));
}

// Ondersteunt: 20261201 (hele dag), 20261201T090000 (lokale tijd / TZID),
// 20261201T080000Z (UTC). TZID wordt verondersteld gelijk te zijn aan de TZ van het apparaat.
static bool parse_ical_time(const std::string &val, time_t &out, bool &all_day)
{
    int Y, M, D, h = 0, mi = 0, s = 0;
    if (val.size() < 8 || sscanf(val.c_str(), "%4d%2d%2d", &Y, &M, &D) != 3)
        return false;

    all_day = val.find('T') == std::string::npos;
    if (!all_day && sscanf(val.c_str() + 9, "%2d%2d%2d", &h, &mi, &s) < 2)
        return false;

    if (!all_day && val.back() == 'Z')
    {
        out = (time_t)(days_from_civil(Y, M, D) * 86400 + h * 3600 + mi * 60 + s);
        return true;
    }

    struct tm tm = {};
    tm.tm_year = Y - 1900;
    tm.tm_mon = M - 1;
    tm.tm_mday = D;
    tm.tm_hour = h;
    tm.tm_min = mi;
    tm.tm_sec = s;
    tm.tm_isdst = -1;
    out = mktime(&tm);
    return true;
}

static std::string to_lower(std::string s)
{
    for (auto &c : s)
        c = (char)tolower((unsigned char)c);
    return s;
}

static std::string ical_unescape(const std::string &in)
{
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); i++)
    {
        if (in[i] == '\\' && i + 1 < in.size())
        {
            char n = in[++i];
            out += (n == 'n' || n == 'N') ? ' ' : n;
        }
        else
        {
            out += in[i];
        }
    }
    return out;
}

static std::vector<std::string> split(const std::string &s, char sep)
{
    std::vector<std::string> parts;
    size_t start = 0;
    while (true)
    {
        size_t pos = s.find(sep, start);
        parts.push_back(s.substr(start, pos - start));
        if (pos == std::string::npos)
            break;
        start = pos + 1;
    }
    return parts;
}

// ---------------------------------------------------------------------------
// RRULE
// ---------------------------------------------------------------------------

enum class Freq
{
    None,
    Daily,
    Weekly,
    Monthly,
    Yearly
};

struct ByDay
{
    int ordinal; // 0 = elke, 1 = eerste, -1 = laatste, ...
    int wday;    // 0 = zondag
};

struct RRule
{
    Freq freq = Freq::None;
    int interval = 1;
    int count = 0; // 0 = onbeperkt
    bool has_until = false;
    time_t until = 0;
    std::vector<ByDay> byday;
};

static int wday_from_code(const std::string &code)
{
    static const char *const codes[] = {"SU", "MO", "TU", "WE", "TH", "FR", "SA"};
    for (int i = 0; i < 7; i++)
        if (code == codes[i])
            return i;
    return -1;
}

static RRule parse_rrule(const std::string &value)
{
    RRule r;
    for (const auto &part : split(value, ';'))
    {
        size_t eq = part.find('=');
        if (eq == std::string::npos)
            continue;
        std::string key = part.substr(0, eq);
        std::string val = part.substr(eq + 1);

        if (key == "FREQ")
        {
            if (val == "DAILY")
                r.freq = Freq::Daily;
            else if (val == "WEEKLY")
                r.freq = Freq::Weekly;
            else if (val == "MONTHLY")
                r.freq = Freq::Monthly;
            else if (val == "YEARLY")
                r.freq = Freq::Yearly;
        }
        else if (key == "INTERVAL")
        {
            r.interval = std::max(1, atoi(val.c_str()));
        }
        else if (key == "COUNT")
        {
            r.count = atoi(val.c_str());
        }
        else if (key == "UNTIL")
        {
            bool dummy;
            r.has_until = parse_ical_time(val, r.until, dummy);
        }
        else if (key == "BYDAY")
        {
            for (const auto &d : split(val, ','))
            {
                if (d.size() < 2)
                    continue;
                int wd = wday_from_code(d.substr(d.size() - 2));
                if (wd < 0)
                    continue;
                int ord = d.size() > 2 ? atoi(d.substr(0, d.size() - 2).c_str()) : 0;
                r.byday.push_back({ord, wd});
            }
        }
    }
    return r;
}

// ---------------------------------------------------------------------------
// Streaming .ics parser (regel voor regel, met "line unfolding")
// ---------------------------------------------------------------------------

struct RawEvent
{
    CalEvent ev;
    std::string uid;
    bool has_start = false, has_end = false, cancelled = false;
    bool has_rrule = false;
    RRule rrule;
    std::vector<time_t> exdates;
    bool has_recurrence_id = false;
    time_t recurrence_id = 0;
};

// Een losse aanpassing (verplaatst/geannuleerd) van één keer uit een reeks
struct Override
{
    std::string uid;
    time_t recurrence_id;
};

struct IcsParser
{
    std::string match_lc;
    time_t now = 0;

    std::vector<CalEvent> events;    // losse afspraken die matchen
    std::vector<RawEvent> masters;   // herhalende reeksen die matchen
    std::vector<Override> overrides; // alle RECURRENCE-ID events (ongeacht titel)

    std::string line;
    bool pending_eol = false;

    int depth_in_event = 0; // 0 = buiten VEVENT, 1 = in VEVENT, >1 = in sub-component (VALARM)
    RawEvent cur;

    void feed(const char *data, int len)
    {
        for (int i = 0; i < len; i++)
        {
            char c = data[i];
            if (c == '\r')
                continue;
            if (pending_eol)
            {
                pending_eol = false;
                if (c == ' ' || c == '\t')
                    continue; // vervolgregel: hoort bij de vorige regel
                process(line);
                line.clear();
            }
            if (c == '\n')
            {
                pending_eol = true;
                continue;
            }
            if (line.size() < 2048)
                line += c;
        }
    }

    void finish()
    {
        if (!line.empty())
            process(line);
        line.clear();
    }

    void process(const std::string &l)
    {
        size_t colon = l.find(':');
        if (colon == std::string::npos)
            return;
        std::string head = l.substr(0, colon);
        std::string value = l.substr(colon + 1);
        std::string name = head.substr(0, head.find(';'));

        if (name == "BEGIN")
        {
            if (value == "VEVENT" && depth_in_event == 0)
            {
                depth_in_event = 1;
                cur = RawEvent{};
            }
            else if (depth_in_event > 0)
            {
                depth_in_event++;
            }
            return;
        }
        if (name == "END")
        {
            if (depth_in_event == 1 && value == "VEVENT")
            {
                depth_in_event = 0;
                finish_event();
            }
            else if (depth_in_event > 1)
            {
                depth_in_event--;
            }
            return;
        }
        if (depth_in_event != 1)
            return;

        bool dummy;
        if (name == "SUMMARY")
            cur.ev.title = ical_unescape(value);
        else if (name == "UID")
            cur.uid = value;
        else if (name == "DTSTART")
            cur.has_start = parse_ical_time(value, cur.ev.start, cur.ev.all_day);
        else if (name == "DTEND")
            cur.has_end = parse_ical_time(value, cur.ev.end, dummy);
        else if (name == "RRULE")
        {
            cur.has_rrule = true;
            cur.rrule = parse_rrule(value);
        }
        else if (name == "EXDATE")
        {
            for (const auto &v : split(value, ','))
            {
                time_t t;
                if (parse_ical_time(v, t, dummy))
                    cur.exdates.push_back(t);
            }
        }
        else if (name == "RECURRENCE-ID")
            cur.has_recurrence_id = parse_ical_time(value, cur.recurrence_id, dummy);
        else if (name == "STATUS")
            cur.cancelled = (value == "CANCELLED");
    }

    void finish_event()
    {
        if (!cur.has_start)
            return;
        if (!cur.has_end)
            cur.ev.end = cur.ev.all_day ? cur.ev.start + 86400 : cur.ev.start;

        // Een aangepaste/geannuleerde keer uit een reeks: onthouden zodat de
        // oorspronkelijke keer niet ook nog getoond wordt.
        if (cur.has_recurrence_id)
            overrides.push_back({cur.uid, cur.recurrence_id});

        if (cur.cancelled)
            return;
        if (to_lower(cur.ev.title).find(match_lc) == std::string::npos)
            return;

        if (cur.has_rrule && !cur.has_recurrence_id)
        {
            masters.push_back(cur);
            return;
        }
        if (cur.ev.end > now)
            events.push_back(cur.ev);
    }

    bool is_overridden(const std::string &uid, time_t occ) const
    {
        for (const auto &o : overrides)
            if (o.recurrence_id == occ && o.uid == uid)
                return true;
        return false;
    }

    void expand(const RawEvent &m)
    {
        const RRule &r = m.rrule;
        if (r.freq == Freq::None)
            return;

        struct tm st;
        localtime_r(&m.ev.start, &st);
        const int y0 = st.tm_year + 1900, mo0 = st.tm_mon + 1, d0_mday = st.tm_mday;
        const int64_t d0 = days_from_civil(y0, mo0, d0_mday);
        const int64_t week0 = d0 - ((st.tm_wday + 6) % 7); // maandag van de startweek
        const time_t duration = m.ev.end - m.ev.start;

        const time_t horizon = now + (time_t)HORIZON_DAYS * 86400;
        struct tm horizon_tm;
        localtime_r(&horizon, &horizon_tm);
        const int64_t last_day = days_from_civil(horizon_tm.tm_year + 1900, horizon_tm.tm_mon + 1, horizon_tm.tm_mday);

        uint8_t weekly_mask = 0;
        for (const auto &b : r.byday)
            weekly_mask |= 1 << b.wday;
        if (weekly_mask == 0)
            weekly_mask = 1 << st.tm_wday;

        int count = 0;
        for (int64_t d = d0; d <= last_day; d++)
        {
            int y, mo, da;
            civil_from_days(d, y, mo, da);
            const int wd = weekday_from_days(d);

            bool match = false;
            switch (r.freq)
            {
            case Freq::Daily:
                match = (d - d0) % r.interval == 0 && (r.byday.empty() || (weekly_mask & (1 << wd)));
                break;
            case Freq::Weekly:
                match = ((d - week0) / 7) % r.interval == 0 && (weekly_mask & (1 << wd));
                break;
            case Freq::Monthly:
            {
                int months = (y - y0) * 12 + (mo - mo0);
                if (months % r.interval != 0)
                    break;
                if (r.byday.empty())
                {
                    match = da == d0_mday;
                    break;
                }
                for (const auto &b : r.byday)
                {
                    if (b.wday != wd)
                        continue;
                    if (b.ordinal == 0 ||
                        (b.ordinal > 0 && (da - 1) / 7 + 1 == b.ordinal) ||
                        (b.ordinal < 0 && (days_in_month(y, mo) - da) / 7 + 1 == -b.ordinal))
                        match = true;
                }
                break;
            }
            case Freq::Yearly:
                match = (y - y0) % r.interval == 0 && mo == mo0 && da == d0_mday;
                break;
            default:
                break;
            }
            if (!match)
                continue;

            struct tm t = {};
            t.tm_year = y - 1900;
            t.tm_mon = mo - 1;
            t.tm_mday = da;
            t.tm_hour = st.tm_hour;
            t.tm_min = st.tm_min;
            t.tm_sec = st.tm_sec;
            t.tm_isdst = -1;
            const time_t occ = mktime(&t);

            if (r.has_until && occ > r.until)
                break;
            count++;
            if (r.count > 0 && count > r.count)
                break;

            if (occ + duration <= now)
                continue; // al voorbij
            if (std::find(m.exdates.begin(), m.exdates.end(), occ) != m.exdates.end())
                continue; // uitzondering
            if (is_overridden(m.uid, occ))
                continue; // verplaatst/geannuleerd (aangepaste versie staat los in de lijst)

            CalEvent e = m.ev;
            e.start = occ;
            e.end = occ + duration;
            events.push_back(e);
        }
    }

    void expand_all()
    {
        for (const auto &m : masters)
            expand(m);
    }
};

static esp_err_t http_event(esp_http_client_event_t *evt)
{
    if (evt->event_id == HTTP_EVENT_ON_DATA &&
        esp_http_client_get_status_code(evt->client) == 200)
    {
        static_cast<IcsParser *>(evt->user_data)->feed((const char *)evt->data, evt->data_len);
    }
    return ESP_OK;
}

static int local_day_key(time_t t)
{
    struct tm tm;
    localtime_r(&t, &tm);
    return (tm.tm_year + 1900) * 1000 + tm.tm_yday;
}

CalResult calendar_fetch(const char *url, const char *match)
{
    CalResult result;

    IcsParser parser;
    parser.match_lc = to_lower(match);
    // Vanaf middernacht: afspraken van vandaag blijven staan, ook als ze al voorbij zijn
    time_t now = time(nullptr);
    struct tm midnight;
    localtime_r(&now, &midnight);
    midnight.tm_hour = midnight.tm_min = midnight.tm_sec = 0;
    midnight.tm_isdst = -1;
    parser.now = mktime(&midnight);

    esp_http_client_config_t cfg = {};
    cfg.url = url;
    cfg.event_handler = http_event;
    cfg.user_data = &parser;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.timeout_ms = 20000;
    cfg.buffer_size = 4096;
    cfg.buffer_size_tx = 2048;
    cfg.max_redirection_count = 5;

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client)
    {
        result.error = "HTTP client init mislukt";
        return result;
    }

    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    if (err != ESP_OK)
    {
        result.error = std::string("Verbinding mislukt (") + esp_err_to_name(err) + ")";
        return result;
    }
    if (status != 200)
    {
        result.error = "HTTP status " + std::to_string(status);
        return result;
    }
    parser.finish();
    parser.expand_all();

    // Sorteren op starttijd en 1 regel per dag overhouden
    auto &ev = parser.events;
    std::sort(ev.begin(), ev.end(), [](const CalEvent &a, const CalEvent &b)
              { return a.start < b.start; });

    for (const auto &e : ev)
    {
        if (!result.events.empty() && local_day_key(result.events.back().start) == local_day_key(e.start))
        {
            auto &last = result.events.back();
            last.end = std::max(last.end, e.end);
            continue;
        }
        result.events.push_back(e);
    }

    result.recurring_series = (int)parser.masters.size();
    result.ok = true;
    ESP_LOGI(TAG, "%d kantoordagen gevonden (waarvan %d herhalende reeks(en), %d aanpassingen in agenda)",
             (int)result.events.size(), result.recurring_series, (int)parser.overrides.size());
    return result;
}
