#include "services.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <utility>
#include <vector>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_tls.h"

static const char *TAG = "SERVICES";

// ---------------------------------------------------------------------------
// Hulpfuncties
// ---------------------------------------------------------------------------

static std::string base64(const std::string &in)
{
    static const char *T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    size_t i = 0;
    for (; i + 2 < in.size(); i += 3)
    {
        uint32_t v = ((uint8_t)in[i] << 16) | ((uint8_t)in[i + 1] << 8) | (uint8_t)in[i + 2];
        out += T[v >> 18];
        out += T[(v >> 12) & 63];
        out += T[(v >> 6) & 63];
        out += T[v & 63];
    }
    if (i < in.size())
    {
        uint32_t v = (uint8_t)in[i] << 16;
        if (i + 1 < in.size())
            v |= (uint8_t)in[i + 1] << 8;
        out += T[v >> 18];
        out += T[(v >> 12) & 63];
        out += i + 1 < in.size() ? T[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

// Zoekt `"key":<getal>` en geeft het getal terug (of -1)
static long json_number(const std::string &body, const char *key, size_t from = 0, size_t *found_at = nullptr)
{
    std::string k = std::string("\"") + key + "\":";
    size_t p = body.find(k, from);
    if (p == std::string::npos)
        return -1;
    if (found_at)
        *found_at = p;
    p += k.size();
    while (p < body.size() && body[p] == ' ')
        p++;
    return strtol(body.c_str() + p, nullptr, 10);
}

bool location_valid(const std::string &s)
{
    double lat, lon;
    char extra;
    return sscanf(s.c_str(), "%lf,%lf%c", &lat, &lon, &extra) == 2 && lat >= -90 && lat <= 90 && lon >= -180 &&
           lon <= 180;
}

struct HttpResponse
{
    bool ok = false; // verbinding gelukt (status kan nog steeds een fout zijn)
    int status = 0;
    std::string body;
    std::string error;
};

// GET, of POST als `post_body` niet leeg is
static HttpResponse http_request(const std::string &url,
                                 const std::vector<std::pair<const char *, std::string>> &headers,
                                 const std::string &post_body, size_t max_body)
{
    HttpResponse r;

    esp_http_client_config_t cfg = {};
    cfg.url = url.c_str();
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.timeout_ms = 15000;
    cfg.buffer_size = 2048;
    cfg.buffer_size_tx = 2048;

    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c)
    {
        r.error = "HTTP init mislukt";
        return r;
    }
    for (const auto &h : headers)
        esp_http_client_set_header(c, h.first, h.second.c_str());
    if (!post_body.empty())
        esp_http_client_set_method(c, HTTP_METHOD_POST);

    // Openen en headers lezen; doorverwijzingen (bij GET) volgen
    esp_err_t err = ESP_FAIL;
    for (int attempt = 0; attempt < 4; attempt++)
    {
        err = esp_http_client_open(c, post_body.size());
        if (err == ESP_OK && !post_body.empty() &&
            esp_http_client_write(c, post_body.data(), post_body.size()) != (int)post_body.size())
            err = ESP_FAIL;
        if (err == ESP_OK && esp_http_client_fetch_headers(c) < 0)
            err = ESP_FAIL;
        if (err != ESP_OK)
            break;

        int status = esp_http_client_get_status_code(c);
        bool redirect = status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
        if (!redirect || !post_body.empty() || attempt == 3)
            break;
        esp_http_client_flush_response(c, nullptr);
        if (esp_http_client_set_redirection(c) != ESP_OK)
            break;
        esp_http_client_close(c);
    }
    if (err == ESP_OK)
    {
        r.ok = true;
        r.status = esp_http_client_get_status_code(c);
        char buf[1024];
        int n;
        while ((n = esp_http_client_read(c, buf, sizeof(buf))) > 0)
        {
            if (r.body.size() + n > max_body)
            {
                r.ok = false;
                r.error = "Antwoord te groot";
                break;
            }
            r.body.append(buf, n);
        }
        if (n < 0)
        {
            r.ok = false;
            r.error = "Lezen mislukt";
        }
    }
    else
    {
        r.error = "Geen verbinding";
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return r;
}

// ---------------------------------------------------------------------------
// Buienradar
// ---------------------------------------------------------------------------

RainInfo rain_fetch(const std::string &location)
{
    RainInfo info;
    if (!location_valid(location))
    {
        info.error = "Kantoorlocatie niet ingesteld";
        return info;
    }
    // Buienradar wil hoogstens 2 decimalen (anders een doorverwijzing naar afgeronde waarden)
    double lat = 0, lon = 0;
    sscanf(location.c_str(), "%lf,%lf", &lat, &lon);
    char url[128];
    snprintf(url, sizeof(url), "https://gpsgadget.buienradar.nl/data/raintext?lat=%.2f&lon=%.2f", lat, lon);

    HttpResponse r = http_request(url, {}, "", 4096);
    if (!r.ok || r.status != 200)
    {
        info.error = r.ok ? "Buienradar: HTTP " + std::to_string(r.status) : "Buienradar: " + r.error;
        return info;
    }

    // Regels "NNN|HH:MM", NNN = 0..255; mm/u = 10^((NNN-109)/32)
    size_t pos = 0;
    while (pos < r.body.size() && info.count < 24)
    {
        size_t end = r.body.find('\n', pos);
        std::string line = r.body.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
        pos = end == std::string::npos ? r.body.size() : end + 1;

        int v, hh, mm;
        if (sscanf(line.c_str(), "%d|%d:%d", &v, &hh, &mm) != 3)
            continue;
        info.mm[info.count] = v <= 0 ? 0.0f : powf(10.0f, (v - 109) / 32.0f);
        snprintf(info.time[info.count], sizeof(info.time[0]), "%02d:%02d", hh % 24, mm % 60);
        info.count++;
    }
    info.ok = info.count > 0;
    if (!info.ok)
        info.error = "Buienradar: geen gegevens";
    return info;
}

static constexpr float RAIN_MIN_MM = 0.1f; // daaronder telt het als droog

std::string rain_summary(const RainInfo &r)
{
    if (!r.ok)
        return r.error;

    float max_mm = 0;
    for (int i = 0; i < r.count; i++)
        max_mm = fmaxf(max_mm, r.mm[i]);
    if (max_mm < RAIN_MIN_MM)
        return "Komende 2 uur droog";

    const char *kind = max_mm < 1.0f ? "Lichte regen" : max_mm < 5.0f ? "Regen" : "Zware regen";
    std::string kind_lc = kind;
    kind_lc[0] = (char)tolower(kind_lc[0]);

    if (r.mm[0] >= RAIN_MIN_MM)
    {
        for (int i = 1; i < r.count; i++)
            if (r.mm[i] < RAIN_MIN_MM)
                return std::string(kind) + ", droog vanaf " + r.time[i];
        return std::string(kind) + " de komende 2 uur";
    }
    for (int i = 1; i < r.count; i++)
        if (r.mm[i] >= RAIN_MIN_MM)
            return std::string("Droog tot ") + r.time[i] + ", daarna " + kind_lc;
    return "Komende 2 uur droog";
}

// ---------------------------------------------------------------------------
// IMAP
// ---------------------------------------------------------------------------

class ImapConn
{
public:
    ~ImapConn()
    {
        if (tls)
            esp_tls_conn_destroy(tls);
    }

    bool connect(const std::string &host, int port)
    {
        esp_tls_cfg_t cfg = {};
        cfg.crt_bundle_attach = esp_crt_bundle_attach;
        cfg.timeout_ms = 10000;
        tls = esp_tls_init();
        return tls && esp_tls_conn_new_sync(host.c_str(), host.size(), port, &cfg, tls) == 1;
    }

    bool send(const std::string &line)
    {
        std::string s = line + "\r\n";
        size_t done = 0;
        while (done < s.size())
        {
            int n = esp_tls_conn_write(tls, s.data() + done, s.size() - done);
            if (n == ESP_TLS_ERR_SSL_WANT_READ || n == ESP_TLS_ERR_SSL_WANT_WRITE)
                continue;
            if (n <= 0)
                return false;
            done += n;
        }
        return true;
    }

    // Leest één regel (zonder CRLF). false bij fout of time-out.
    bool read_line(std::string &line)
    {
        int64_t deadline = esp_timer_get_time() + 10 * 1000000LL;
        while (true)
        {
            size_t nl = buf.find("\r\n");
            if (nl != std::string::npos)
            {
                line = buf.substr(0, nl);
                buf.erase(0, nl + 2);
                return true;
            }
            if (esp_timer_get_time() > deadline || buf.size() > 16384)
                return false;
            char tmp[512];
            int n = esp_tls_conn_read(tls, tmp, sizeof(tmp));
            if (n == ESP_TLS_ERR_SSL_WANT_READ || n == ESP_TLS_ERR_SSL_WANT_WRITE)
                continue;
            if (n <= 0)
                return false;
            buf.append(tmp, n);
        }
    }

    // Leest tot de regel met `tag`; geeft alle regels terug. true als het antwoord "OK" is.
    bool read_until_tag(const std::string &tag, std::vector<std::string> &lines)
    {
        std::string line;
        while (read_line(line))
        {
            if (line.rfind(tag + " ", 0) == 0)
                return line.compare(tag.size() + 1, 2, "OK") == 0;
            lines.push_back(line);
        }
        return false;
    }

private:
    esp_tls_t *tls = nullptr;
    std::string buf;
};

static std::string imap_quote(const std::string &s)
{
    std::string r = "\"";
    for (char c : s)
    {
        if (c == '"' || c == '\\')
            r += '\\';
        r += c;
    }
    return r + "\"";
}

CountInfo mail_unread(const std::string &host, int port, const std::string &user, const std::string &pass)
{
    CountInfo info;
    if (host.empty() || user.empty())
    {
        info.error = "Niet ingesteld";
        return info;
    }

    ImapConn conn;
    std::string line;
    if (!conn.connect(host, port) || !conn.read_line(line))
    {
        info.error = "Geen verbinding";
        return info;
    }

    std::vector<std::string> lines;
    if (!conn.send("a1 LOGIN " + imap_quote(user) + " " + imap_quote(pass)) || !conn.read_until_tag("a1", lines))
    {
        info.error = "Inloggen mislukt";
        return info;
    }

    lines.clear();
    if (!conn.send("a2 STATUS INBOX (UNSEEN)") || !conn.read_until_tag("a2", lines))
    {
        info.error = "Postvak lezen mislukt";
        return info;
    }
    for (const auto &l : lines)
    {
        size_t p = l.find("UNSEEN ");
        if (l.rfind("* STATUS", 0) == 0 && p != std::string::npos)
        {
            info.count = atoi(l.c_str() + p + 7);
            info.ok = true;
        }
    }
    if (!info.ok)
        info.error = "Onverwacht antwoord";

    conn.send("a3 LOGOUT");
    return info;
}

// ---------------------------------------------------------------------------
// Nextcloud (Talk en Mail)
// ---------------------------------------------------------------------------

// GET op Nextcloud met app-wachtwoord. Zet bij een fout `error` en geeft false terug.
// OCS-APIRequest is ook nodig voor de Mail-API: zonder die header weigert Nextcloud
// het verzoek (CSRF-controle).
static bool nc_get(const std::string &base_url, const std::string &user, const std::string &app_pass,
                   const std::string &path, size_t max_body, std::string &body, std::string &error)
{
    if (base_url.empty() || user.empty())
    {
        error = "Niet ingesteld";
        return false;
    }
    std::string url = base_url;
    while (!url.empty() && url.back() == '/')
        url.pop_back();

    HttpResponse r = http_request(url + path,
                                  {{"OCS-APIRequest", "true"},
                                   {"Accept", "application/json"},
                                   {"Authorization", "Basic " + base64(user + ":" + app_pass)}},
                                  "", max_body);
    if (!r.ok)
        error = r.error;
    else if (r.status == 401)
        error = "Inloggen mislukt";
    else if (r.status == 404)
        error = "App niet gevonden";
    else if (r.status != 200)
        error = "HTTP " + std::to_string(r.status);
    else
    {
        body = std::move(r.body);
        return true;
    }
    ESP_LOGW(TAG, "Nextcloud %s: %s", path.c_str(), error.c_str());
    return false;
}

CountInfo talk_unread(const std::string &base_url, const std::string &user, const std::string &app_pass)
{
    CountInfo info;
    std::string body;
    if (!nc_get(base_url, user, app_pass, "/ocs/v2.php/apps/spreed/api/v4/room?noStatusUpdate=1", 1024 * 1024, body,
                info.error))
        return info;

    // Elk gesprek heeft "unreadMessages":N
    size_t from = 0, at = 0;
    long n;
    while ((n = json_number(body, "unreadMessages", from, &at)) >= 0)
    {
        info.count += n;
        if (n > 0)
            info.groups++;
        from = at + 1;
    }
    info.ok = true;
    return info;
}

CountInfo nc_mail_unread(const std::string &base_url, const std::string &user, const std::string &app_pass)
{
    CountInfo info;
    std::string body;
    if (!nc_get(base_url, user, app_pass, "/index.php/apps/mail/api/accounts", 256 * 1024, body, info.error))
        return info;

    // Alle accounts ("accountId":N, kan vaker voorkomen bij aliassen)
    std::vector<long> accounts;
    size_t from = 0, at = 0;
    long id;
    while ((id = json_number(body, "accountId", from, &at)) >= 0)
    {
        bool known = false;
        for (long a : accounts)
            known |= a == id;
        if (!known)
            accounts.push_back(id);
        from = at + 1;
    }
    if (accounts.empty())
    {
        info.error = "Geen mailaccount";
        return info;
    }

    // Per account de map INBOX; "unread" komt in hetzelfde object na "name"
    for (long a : accounts)
    {
        if (!nc_get(base_url, user, app_pass, "/index.php/apps/mail/api/mailboxes?accountId=" + std::to_string(a),
                    512 * 1024, body, info.error))
            return info;
        size_t name_at = body.find("\"name\":\"INBOX\"");
        if (name_at == std::string::npos)
            continue;
        long unread = json_number(body, "unread", name_at);
        if (unread > 0)
            info.count += unread;
        info.ok = true;
    }
    if (!info.ok)
        info.error = "Geen inbox gevonden";
    return info;
}

// ---------------------------------------------------------------------------
// Google Routes API
// ---------------------------------------------------------------------------

// Zoekt `"key": "123s"` (duur als tekst in seconden) en geeft het getal terug (of -1)
static long json_seconds(const std::string &body, const char *key)
{
    std::string k = std::string("\"") + key + "\":";
    size_t p = body.find(k);
    if (p == std::string::npos)
        return -1;
    p += k.size();
    while (p < body.size() && (body[p] == ' ' || body[p] == '"'))
        p++;
    return strtol(body.c_str() + p, nullptr, 10);
}

static std::string latlng_json(const std::string &loc)
{
    size_t comma = loc.find(',');
    return "{\"location\":{\"latLng\":{\"latitude\":" + loc.substr(0, comma) +
           ",\"longitude\":" + loc.substr(comma + 1) + "}}}";
}

RouteInfo route_fetch(const std::string &from, const std::string &to, const std::string &api_key)
{
    RouteInfo info;
    if (!location_valid(from) || !location_valid(to) || api_key.empty())
    {
        info.error = "Niet ingesteld";
        return info;
    }

    // duration = met actuele files, staticDuration = zonder files
    std::string body = "{\"origin\":" + latlng_json(from) + ",\"destination\":" + latlng_json(to) +
                       ",\"travelMode\":\"DRIVE\",\"routingPreference\":\"TRAFFIC_AWARE\"}";
    HttpResponse r = http_request("https://routes.googleapis.com/directions/v2:computeRoutes",
                                  {{"Content-Type", "application/json"},
                                   {"X-Goog-Api-Key", api_key},
                                   {"X-Goog-FieldMask", "routes.duration,routes.staticDuration"}},
                                  body, 8192);
    if (!r.ok)
    {
        info.error = r.error;
        return info;
    }
    if (r.status == 403 || r.status == 401)
    {
        info.error = "API-sleutel geweigerd";
        ESP_LOGW(TAG, "Routes API: %s", r.body.c_str());
        return info;
    }
    if (r.status != 200)
    {
        info.error = "HTTP " + std::to_string(r.status);
        ESP_LOGW(TAG, "Routes API: %s", r.body.c_str());
        return info;
    }

    long travel = json_seconds(r.body, "duration");
    long without = json_seconds(r.body, "staticDuration");
    if (travel < 0)
    {
        info.error = "Geen route gevonden";
        return info;
    }
    info.minutes = (int)((travel + 30) / 60);
    long delay = without >= 0 ? travel - without : 0;
    info.delay_minutes = delay > 0 ? (int)((delay + 30) / 60) : 0;
    info.ok = true;
    ESP_LOGI(TAG, "Reistijd %d min (+%d)", info.minutes, info.delay_minutes);
    return info;
}
