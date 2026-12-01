#include "portal.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <atomic>
#include <string>
#include <vector>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "lwip/sockets.h"

#include "net.h"
#include "services.h"
#include "ota.h"
#include "ui.h"

static const char *TAG = "PORTAL";

// Standaardadres van het ESP-IDF access point
static constexpr const char *PORTAL_ADDR = "192.168.4.1";
static const uint8_t PORTAL_IP[4] = {192, 168, 4, 1};

static Settings s_current;
static std::vector<std::string> s_networks;
static std::atomic<bool> s_saved{false};

// ---------------------------------------------------------------------------
// DNS: beantwoordt elke vraag met het eigen adres, zodat telefoons de
// instelpagina vanzelf openen ("captive portal")
// ---------------------------------------------------------------------------

static void dns_task(void *)
{
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(53);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (sock < 0 || bind(sock, (sockaddr *)&addr, sizeof(addr)) != 0)
    {
        ESP_LOGE(TAG, "DNS-server starten mislukt");
        vTaskDelete(nullptr);
    }

    uint8_t buf[512];
    while (true)
    {
        sockaddr_in from = {};
        socklen_t from_len = sizeof(from);
        int len = recvfrom(sock, buf, sizeof(buf) - 16, 0, (sockaddr *)&from, &from_len);
        if (len < 12)
            continue;
        uint16_t qdcount = (buf[4] << 8) | buf[5];
        if ((buf[2] & 0x80) || qdcount == 0)
            continue; // geen vraag

        // Einde van de eerste vraag: naam (labels) + 0-byte + type + class
        int p = 12;
        while (p < len && buf[p] != 0)
            p += buf[p] + 1;
        p += 5;
        if (p > len)
            continue;
        uint16_t qtype = (buf[p - 4] << 8) | buf[p - 3];

        buf[2] = 0x81; // antwoord, recursie gewenst
        buf[3] = 0x80; // recursie beschikbaar, geen fout
        buf[4] = 0;
        buf[5] = 1; // alleen de eerste vraag
        memset(buf + 6, 0, 6);
        int out = p;
        if (qtype == 1 /* A */ || qtype == 255 /* ANY */)
        {
            buf[7] = 1;
            const uint8_t answer[16] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4,
                                        PORTAL_IP[0], PORTAL_IP[1], PORTAL_IP[2], PORTAL_IP[3]};
            memcpy(buf + out, answer, sizeof(answer));
            out += sizeof(answer);
        }
        sendto(sock, buf, out, 0, (sockaddr *)&from, from_len);
    }
}

// ---------------------------------------------------------------------------
// Webpagina
// ---------------------------------------------------------------------------

static std::string html_escape(const std::string &s)
{
    std::string r;
    for (char c : s)
    {
        switch (c)
        {
        case '&': r += "&amp;"; break;
        case '<': r += "&lt;"; break;
        case '>': r += "&gt;"; break;
        case '"': r += "&quot;"; break;
        case '\'': r += "&#39;"; break;
        default: r += c;
        }
    }
    return r;
}

static const char *PAGE_HEAD =
    "<!DOCTYPE html><html lang=\"nl\"><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
    "<title>PresenceScreen instellen</title><style>"
    "body{font-family:system-ui,sans-serif;background:#0f172a;color:#f8fafc;margin:0;padding:24px}"
    "main{max-width:420px;margin:auto}h1{font-size:22px;margin:0 0 6px}"
    "p{color:#94a3b8;font-size:14px;line-height:1.4}"
    "label{display:block;margin:18px 0 6px;font-size:14px;color:#cbd5e1}"
    "input{width:100%;box-sizing:border-box;padding:12px;border-radius:10px;border:1px solid #334155;"
    "background:#1e293b;color:#f8fafc;font-size:16px}"
    "small{display:block;margin-top:4px;color:#64748b;font-size:12px}"
    "button{margin-top:26px;width:100%;padding:14px;border:0;border-radius:10px;background:#38bdf8;"
    "color:#0f172a;font-size:16px;font-weight:600}"
    "h2{font-size:17px;margin:34px 0 0;padding-top:18px;border-top:1px solid #1e293b}"
    ".err{background:#450a0a;color:#fca5a5;padding:10px 12px;border-radius:10px;font-size:14px}"
    "footer{margin-top:28px;color:#475569;font-size:12px}"
    "</style></head><body><main>";

static const char *PAGE_TAIL = "</main></body></html>";

static std::string format_time(int minutes)
{
    char buf[16];
    snprintf(buf, sizeof(buf), "%02d:%02d", minutes / 60, minutes % 60);
    return buf;
}

// "HH:MM" -> minuten na middernacht, of -1 als het geen geldige tijd is
static int parse_time(const std::string &s)
{
    int h, m;
    char extra;
    if (sscanf(s.c_str(), "%d:%d%c", &h, &m, &extra) != 2 || h < 0 || h > 23 || m < 0 || m > 59)
        return -1;
    return h * 60 + m;
}

static std::string form_page(const std::string &error, const std::string &ssid)
{
    std::string h = PAGE_HEAD;
    h += "<h1>PresenceScreen instellen</h1>"
         "<p>Kies het WiFi-netwerk en vul de geheime iCal-URL van je Google Agenda in.</p>";
    if (!error.empty())
        h += "<p class=\"err\">" + html_escape(error) + "</p>";

    h += "<form method=\"post\" action=\"/save\">"
         "<label for=\"ssid\">WiFi-netwerk</label>"
         "<input id=\"ssid\" name=\"ssid\" list=\"nets\" maxlength=\"32\" required autocomplete=\"off\" value=\"" +
         html_escape(ssid) + "\"><datalist id=\"nets\">";
    for (const auto &n : s_networks)
        h += "<option value=\"" + html_escape(n) + "\">";
    h += "</datalist><small>Kies uit de lijst of typ de naam.</small>";

    h += "<label for=\"pass\">WiFi-wachtwoord</label>"
         "<input id=\"pass\" name=\"pass\" type=\"password\" maxlength=\"63\" autocomplete=\"off\">";
    if (!s_current.wifi_ssid.empty())
        h += "<small>Leeg laten bij hetzelfde netwerk = huidige wachtwoord houden.</small>";

    h += "<label for=\"ics\">Agenda-URL (geheim adres in iCal-indeling)</label>"
         "<input id=\"ics\" name=\"ics\" type=\"url\" autocomplete=\"off\" placeholder=\"https://calendar.google.com/...\"";
    if (s_current.calendar_url.empty())
        h += " required>";
    else
        h += "><small>Leeg laten = huidige URL houden.</small>";

    h += "<label for=\"off\">Scherm uit om</label>"
         "<input id=\"off\" name=\"off\" type=\"time\" required value=\"" + format_time(s_current.screen_off_min) + "\">"
         "<label for=\"on\">Scherm weer aan om</label>"
         "<input id=\"on\" name=\"on\" type=\"time\" required value=\"" + format_time(s_current.screen_on_min) + "\">"
         "<small>Twee dezelfde tijden = scherm altijd aan.</small>";

    auto text_field = [&h](const char *id, const char *label, const std::string &value, const char *type,
                           const char *placeholder, const char *hint)
    {
        h += std::string("<label for=\"") + id + "\">" + label + "</label><input id=\"" + id + "\" name=\"" + id +
             "\" type=\"" + type + "\" autocomplete=\"off\" placeholder=\"" + placeholder + "\" value=\"" +
             html_escape(value) + "\">";
        if (hint && *hint)
            h += std::string("<small>") + hint + "</small>";
    };
    // Geheimen worden nooit teruggestuurd naar de pagina; leeg laten = huidige waarde houden
    auto secret_field = [&h](const char *id, const char *label, const std::string &current)
    {
        h += std::string("<label for=\"") + id + "\">" + label + "</label><input id=\"" + id + "\" name=\"" + id +
             "\" type=\"password\" autocomplete=\"off\">";
        if (!current.empty())
            h += "<small>Leeg laten = huidige houden. Een spatie invullen = wissen.</small>";
    };

    h += "<h2>Persoonlijke pagina</h2><p>Alles is optioneel. Locaties als breedtegraad,lengtegraad "
         "(in Google Maps: rechtsklik op de plek en klik op de co&ouml;rdinaten om ze te kopi&euml;ren).</p>";
    text_field("work", "Kantoor (Buienradar en vertrekpunt)", s_current.work_loc, "text", "52.0907,5.1214", "");
    text_field("home", "Thuis (bestemming reistijd)", s_current.home_loc, "text", "52.3676,4.9041", "");
    secret_field("maps_key", "Google Maps API-sleutel (reistijd met files)", s_current.maps_key);
    h += "<small>Google Cloud Console: zet de Routes API aan en maak een API-sleutel. "
         "Beperk de sleutel tot de Routes API.</small>";

    h += "<h2>Nextcloud (Talk en Mail)</h2>";
    text_field("nc_url", "Nextcloud-adres", s_current.nc_url, "url", "https://cloud.example.nl", "");
    text_field("nc_user", "Gebruikersnaam", s_current.nc_user, "text", "", "");
    secret_field("nc_pass", "App-wachtwoord", s_current.nc_pass);
    h += "<small>Maak in Nextcloud een app-wachtwoord aan via Instellingen &rarr; Beveiliging.</small>";

    h += "<h2>Eigen mailserver (optioneel)</h2><p>Leeg laten = ongelezen mail uit Nextcloud Mail.</p>";
    text_field("imap_host", "IMAP-server", s_current.imap_host, "text", "imap.example.nl", "Alleen versleuteld (TLS).");
    text_field("imap_port", "Poort", std::to_string(s_current.imap_port), "number", "993", "");
    text_field("imap_user", "Gebruikersnaam", s_current.imap_user, "text", "", "");
    secret_field("imap_pass", "Wachtwoord", s_current.imap_pass);


    h += "<button type=\"submit\">Opslaan en herstarten</button></form>";
    h += std::string("<footer>Firmware ") + ota_current_version() + "</footer>";
    h += PAGE_TAIL;
    return h;
}

static esp_err_t send_html(httpd_req_t *req, const std::string &html)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, html.c_str(), html.size());
}

static esp_err_t root_get(httpd_req_t *req)
{
    return send_html(req, form_page("", s_current.wifi_ssid));
}

// Alle andere adressen (o.a. de captive-portal-checks van telefoons) -> instelpagina
static esp_err_t redirect_get(httpd_req_t *req)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    return httpd_resp_send(req, nullptr, 0);
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static std::string url_decode(const std::string &s)
{
    std::string r;
    for (size_t i = 0; i < s.size(); i++)
    {
        if (s[i] == '+')
            r += ' ';
        else if (s[i] == '%' && i + 2 < s.size() && hex_value(s[i + 1]) >= 0 && hex_value(s[i + 2]) >= 0)
        {
            r += (char)(hex_value(s[i + 1]) * 16 + hex_value(s[i + 2]));
            i += 2;
        }
        else
            r += s[i];
    }
    return r;
}

static std::string form_field(const std::string &body, const char *key)
{
    std::string k = std::string(key) + "=";
    size_t pos = 0;
    while ((pos = body.find(k, pos)) != std::string::npos)
    {
        if (pos == 0 || body[pos - 1] == '&')
        {
            size_t start = pos + k.size();
            size_t end = body.find('&', start);
            return url_decode(body.substr(start, end == std::string::npos ? std::string::npos : end - start));
        }
        pos += k.size();
    }
    return "";
}

static std::string trim(std::string s)
{
    while (!s.empty() && isspace((unsigned char)s.back()))
        s.pop_back();
    while (!s.empty() && isspace((unsigned char)s.front()))
        s.erase(0, 1);
    return s;
}

// Geheim veld: leeg = huidige houden, alleen spaties = wissen
static std::string secret_value(const std::string &raw, const std::string &current)
{
    if (raw.empty())
        return current;
    return trim(raw);
}

static esp_err_t save_post(httpd_req_t *req)
{
    if (req->content_len > 4096)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Te groot");
        return ESP_FAIL;
    }

    std::string body(req->content_len, '\0');
    size_t got = 0;
    while (got < body.size())
    {
        int r = httpd_req_recv(req, body.data() + got, body.size() - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT)
            continue;
        if (r <= 0)
            return ESP_FAIL;
        got += r;
    }

    std::string ssid = form_field(body, "ssid");
    std::string pass = form_field(body, "pass");
    std::string ics = form_field(body, "ics");
    int screen_off = parse_time(form_field(body, "off"));
    int screen_on = parse_time(form_field(body, "on"));

    // Spaties rond de URL weghalen (kopiëren/plakken)
    while (!ics.empty() && isspace((unsigned char)ics.back()))
        ics.pop_back();
    while (!ics.empty() && isspace((unsigned char)ics.front()))
        ics.erase(0, 1);

    Settings s = s_current;
    if (ssid.empty() || ssid.size() > 32)
        return send_html(req, form_page("Vul de naam van het WiFi-netwerk in (maximaal 32 tekens).", ssid));

    if (pass.empty() && ssid == s_current.wifi_ssid)
        pass = s_current.wifi_password; // zelfde netwerk: wachtwoord houden
    if (!pass.empty() && (pass.size() < 8 || pass.size() > 63))
        return send_html(req, form_page("Een WiFi-wachtwoord heeft 8 tot 63 tekens.", ssid));

    if (ics.empty())
        ics = s_current.calendar_url;
    if (ics.rfind("https://", 0) != 0)
        return send_html(req, form_page("De agenda-URL moet beginnen met https://", ssid));

    if (screen_off < 0 || screen_on < 0)
        return send_html(req, form_page("Vul geldige tijden in voor het scherm (uu:mm).", ssid));

    s.wifi_ssid = ssid;
    s.wifi_password = pass;
    s.calendar_url = ics;
    s.screen_off_min = screen_off;
    s.screen_on_min = screen_on;

    s.work_loc = trim(form_field(body, "work"));
    s.home_loc = trim(form_field(body, "home"));
    if ((!s.work_loc.empty() && !location_valid(s.work_loc)) || (!s.home_loc.empty() && !location_valid(s.home_loc)))
        return send_html(req, form_page("Vul locaties in als breedtegraad,lengtegraad, bijv. 52.0907,5.1214", ssid));
    s.maps_key = secret_value(form_field(body, "maps_key"), s_current.maps_key);

    s.imap_host = trim(form_field(body, "imap_host"));
    int port = atoi(form_field(body, "imap_port").c_str());
    s.imap_port = port > 0 && port < 65536 ? port : 993;
    s.imap_user = trim(form_field(body, "imap_user"));
    s.imap_pass = secret_value(form_field(body, "imap_pass"), s_current.imap_pass);

    s.nc_url = trim(form_field(body, "nc_url"));
    if (!s.nc_url.empty() && s.nc_url.rfind("https://", 0) != 0)
        return send_html(req, form_page("Het Nextcloud-adres moet beginnen met https://", ssid));
    s.nc_user = trim(form_field(body, "nc_user"));
    s.nc_pass = secret_value(form_field(body, "nc_pass"), s_current.nc_pass);
    if (!settings_save(s))
        return send_html(req, form_page("Opslaan mislukt, probeer het opnieuw.", ssid));

    std::string h = PAGE_HEAD;
    h += "<h1>Opgeslagen</h1><p>Het scherm start opnieuw op en verbindt met <b>" + html_escape(ssid) +
         "</b>. Je kunt deze pagina sluiten.</p>";
    h += PAGE_TAIL;
    send_html(req, h);

    s_saved = true;
    return ESP_OK;
}

static void start_http()
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    cfg.lru_purge_enable = true;
    cfg.stack_size = 6144;

    httpd_handle_t server = nullptr;
    ESP_ERROR_CHECK(httpd_start(&server, &cfg));

    static const httpd_uri_t root = {.uri = "/", .method = HTTP_GET, .handler = root_get, .user_ctx = nullptr};
    static const httpd_uri_t save = {.uri = "/save", .method = HTTP_POST, .handler = save_post, .user_ctx = nullptr};
    static const httpd_uri_t other = {.uri = "/*", .method = HTTP_GET, .handler = redirect_get, .user_ctx = nullptr};
    httpd_register_uri_handler(server, &root);
    httpd_register_uri_handler(server, &save);
    httpd_register_uri_handler(server, &other); // als laatste: vangt de rest
}

// ---------------------------------------------------------------------------

void portal_run(const Settings &current, int retry_after_minutes, const char *reason)
{
    s_current = current;

    ui_set_status("Netwerken zoeken...", false);
    ui_refresh_now();
    s_networks = net_scan();

    // Naam uit het MAC-adres (vast per scherm), wachtwoord willekeurig per keer
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    char ap_ssid[32], ap_pass[16];
    snprintf(ap_ssid, sizeof(ap_ssid), "PresenceScreen-%02X%02X", mac[4], mac[5]);
    snprintf(ap_pass, sizeof(ap_pass), "%08lu", (unsigned long)(esp_random() % 100000000UL));

    net_start_ap(ap_ssid, ap_pass);
    xTaskCreate(dns_task, "dns", 3072, nullptr, 4, nullptr);
    start_http();

    ui_show_setup(ap_ssid, ap_pass, PORTAL_ADDR);
    ui_set_status(reason, true);
    ui_refresh_now();

    int64_t last_activity_us = esp_timer_get_time();
    while (true)
    {
        ui_run_for(500);

        if (s_saved)
        {
            ui_set_status("Opgeslagen, herstarten...", false);
            ui_run_for(2000); // antwoord naar de telefoon laten gaan
            esp_restart();
        }

        int64_t now_us = esp_timer_get_time();
        if (net_ap_client_count() > 0)
            last_activity_us = now_us;
        else if (retry_after_minutes > 0 && now_us - last_activity_us > (int64_t)retry_after_minutes * 60 * 1000000)
        {
            ESP_LOGI(TAG, "Niemand verbonden, opnieuw proberen met bekend netwerk");
            esp_restart();
        }
    }
}
