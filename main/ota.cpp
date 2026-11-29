#include "ota.h"

#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <string>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_https_ota.h"
#include "esp_ota_ops.h"
#include "esp_system.h"

static const char *TAG = "OTA";

static constexpr const char *FIRMWARE_ASSET = "firmware.bin";
static constexpr const char *VERSION_ASSET = "version.txt";
static constexpr const char *USER_AGENT = "esp32-kantoordagen-ota";

const char *ota_current_version()
{
    return esp_app_get_description()->version;
}

bool ota_pending_verify()
{
    esp_ota_img_states_t state;
    const esp_partition_t *running = esp_ota_get_running_partition();
    return esp_ota_get_state_partition(running, &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY;
}

void ota_mark_valid()
{
    if (ota_pending_verify())
    {
        ESP_LOGI(TAG, "Nieuwe firmware %s bevestigd", ota_current_version());
        esp_ota_mark_app_valid_cancel_rollback();
    }
}

void ota_rollback()
{
    ESP_LOGE(TAG, "Nieuwe firmware werkt niet, terug naar vorige versie");
    esp_ota_mark_app_invalid_rollback_and_reboot();
}

// "v1.2.3" / "1.2.3" / "0.0.0-local" -> {1,2,3}
static bool parse_version(const char *s, int v[3])
{
    if (*s == 'v' || *s == 'V')
        s++;
    return sscanf(s, "%d.%d.%d", &v[0], &v[1], &v[2]) == 3;
}

static bool is_newer(const char *latest, const char *current)
{
    int a[3], b[3];
    if (!parse_version(latest, a))
        return false;
    if (!parse_version(current, b))
        return true;
    for (int i = 0; i < 3; i++)
    {
        if (a[i] != b[i])
            return a[i] > b[i];
    }
    return false;
}

static bool same_version(const char *a, const char *b)
{
    int x[3], y[3];
    return parse_version(a, x) && parse_version(b, y) && x[0] == y[0] && x[1] == y[1] && x[2] == y[2];
}

static bool is_rolled_back(const char *version)
{
    const esp_partition_t *invalid = esp_ota_get_last_invalid_partition();
    esp_app_desc_t desc;
    return invalid && esp_ota_get_partition_description(invalid, &desc) == ESP_OK &&
           same_version(desc.version, version);
}

static void base_http_config(esp_http_client_config_t &cfg, const char *url)
{
    cfg = {};
    cfg.url = url;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.timeout_ms = 20000;
    cfg.user_agent = USER_AGENT;
    // GitHub stuurt door naar een lange, ondertekende download-URL
    cfg.buffer_size = 8192;
    cfg.buffer_size_tx = 4096;
    cfg.max_redirection_count = 5;
    cfg.keep_alive_enable = true;
}

static esp_err_t text_event(esp_http_client_event_t *evt)
{
    if (evt->event_id == HTTP_EVENT_ON_DATA && esp_http_client_get_status_code(evt->client) == 200)
    {
        auto *out = static_cast<std::string *>(evt->user_data);
        if (out->size() < 64)
            out->append((const char *)evt->data, evt->data_len);
    }
    return ESP_OK;
}

// Haalt de inhoud van version.txt uit de nieuwste GitHub release
static bool fetch_latest_version(const std::string &repo, std::string &version)
{
    std::string url = "https://github.com/" + repo + "/releases/latest/download/" + VERSION_ASSET;
    std::string body;

    esp_http_client_config_t cfg;
    base_http_config(cfg, url.c_str());
    cfg.event_handler = text_event;
    cfg.user_data = &body;

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    if (err != ESP_OK || status != 200)
    {
        ESP_LOGW(TAG, "Versie ophalen mislukt (%s, HTTP %d)", esp_err_to_name(err), status);
        return false;
    }

    // Witruimte/regeleinde weghalen
    size_t start = 0, end = body.size();
    while (start < end && isspace((unsigned char)body[start]))
        start++;
    while (end > start && isspace((unsigned char)body[end - 1]))
        end--;
    version = body.substr(start, end - start);
    return !version.empty();
}

void ota_check_and_update(const char *github_repo, ota_status_cb_t status)
{
    if (ota_pending_verify())
        return; // eerst deze versie bevestigen

    std::string latest;
    if (!fetch_latest_version(github_repo, latest))
        return;

    const char *current = ota_current_version();
    if (!is_newer(latest.c_str(), current))
    {
        ESP_LOGI(TAG, "Firmware is actueel (%s, nieuwste release %s)", current, latest.c_str());
        return;
    }

    // Deze versie is eerder geïnstalleerd en teruggedraaid: niet opnieuw proberen
    // (anders volgt een eindeloze lus van updaten en terugdraaien)
    if (is_rolled_back(latest.c_str()))
    {
        ESP_LOGW(TAG, "Release %s is eerder teruggedraaid, wordt overgeslagen", latest.c_str());
        return;
    }

    ESP_LOGI(TAG, "Nieuwe firmware beschikbaar: %s (huidig %s)", latest.c_str(), current);

    std::string url = std::string("https://github.com/") + github_repo + "/releases/download/" + latest + "/" + FIRMWARE_ASSET;
    esp_http_client_config_t http_cfg;
    base_http_config(http_cfg, url.c_str());

    esp_https_ota_config_t ota_cfg = {};
    ota_cfg.http_config = &http_cfg;

    char msg[64];
    snprintf(msg, sizeof(msg), "Update %s downloaden...", latest.c_str());
    status(msg, false);

    esp_https_ota_handle_t handle = nullptr;
    esp_err_t err = esp_https_ota_begin(&ota_cfg, &handle);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "OTA starten mislukt: %s", esp_err_to_name(err));
        snprintf(msg, sizeof(msg), "Update mislukt (%s)", esp_err_to_name(err));
        status(msg, true);
        return;
    }

    int total = esp_https_ota_get_image_size(handle);
    int last_pct = -1;
    while ((err = esp_https_ota_perform(handle)) == ESP_ERR_HTTPS_OTA_IN_PROGRESS)
    {
        int read = esp_https_ota_get_image_len_read(handle);
        int pct = total > 0 ? (int)((int64_t)read * 100 / total) : -1;
        if (pct != last_pct && (pct % 5 == 0 || pct < 0))
        {
            last_pct = pct;
            if (pct >= 0)
                snprintf(msg, sizeof(msg), "Update %s installeren... %d%%", latest.c_str(), pct);
            else
                snprintf(msg, sizeof(msg), "Update %s installeren... %d KB", latest.c_str(), read / 1024);
            status(msg, false);
        }
    }

    if (err == ESP_OK && esp_https_ota_is_complete_data_received(handle))
    {
        err = esp_https_ota_finish(handle);
        if (err == ESP_OK)
        {
            ESP_LOGI(TAG, "Update geïnstalleerd, herstarten...");
            status("Update geinstalleerd, herstarten...", false);
            vTaskDelay(pdMS_TO_TICKS(1500));
            esp_restart();
        }
    }
    else
    {
        esp_https_ota_abort(handle);
    }

    ESP_LOGE(TAG, "Update mislukt: %s", esp_err_to_name(err));
    snprintf(msg, sizeof(msg), "Update mislukt (%s)", esp_err_to_name(err));
    status(msg, true);
}
