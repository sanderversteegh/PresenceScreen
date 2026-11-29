#include "net.h"

#include <string.h>
#include <algorithm>
#include <atomic>

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"

static const char *TAG = "NET";

static EventGroupHandle_t s_wifi_events;
static constexpr EventBits_t CONNECTED_BIT = BIT0;

static std::atomic<bool> s_reconnect{true};
static bool s_started = false;

static void wifi_event_handler(void *, esp_event_base_t base, int32_t id, void *)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START)
    {
        if (s_reconnect)
            esp_wifi_connect();
    }
    else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED)
    {
        xEventGroupClearBits(s_wifi_events, CONNECTED_BIT);
        if (s_reconnect)
        {
            ESP_LOGW(TAG, "WiFi verbroken, opnieuw verbinden...");
            esp_wifi_connect();
        }
    }
    else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP)
    {
        ESP_LOGI(TAG, "WiFi verbonden");
        xEventGroupSetBits(s_wifi_events, CONNECTED_BIT);
    }
}

void net_init()
{
    s_wifi_events = xEventGroupCreate();

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();

    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init_cfg));

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, nullptr));
}

bool net_connect(const char *ssid, const char *password, int timeout_ms)
{
    wifi_config_t wifi_cfg = {};
    strlcpy((char *)wifi_cfg.sta.ssid, ssid, sizeof(wifi_cfg.sta.ssid));
    strlcpy((char *)wifi_cfg.sta.password, password, sizeof(wifi_cfg.sta.password));

    s_reconnect = true;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
    s_started = true;

    EventBits_t bits = xEventGroupWaitBits(s_wifi_events, CONNECTED_BIT, pdFALSE, pdTRUE,
                                           pdMS_TO_TICKS(timeout_ms));
    return bits & CONNECTED_BIT;
}

bool net_is_connected()
{
    return s_wifi_events && (xEventGroupGetBits(s_wifi_events) & CONNECTED_BIT);
}

bool net_sync_time(int timeout_ms)
{
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    esp_netif_sntp_init(&cfg);
    return esp_netif_sntp_sync_wait(pdMS_TO_TICKS(timeout_ms)) == ESP_OK;
}

std::vector<std::string> net_scan()
{
    std::vector<std::string> result;

    s_reconnect = false;
    if (s_started)
    {
        esp_wifi_disconnect();
    }
    else
    {
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        ESP_ERROR_CHECK(esp_wifi_start());
        s_started = true;
    }
    vTaskDelay(pdMS_TO_TICKS(300));

    if (esp_wifi_scan_start(nullptr, true) != ESP_OK)
    {
        ESP_LOGW(TAG, "Scannen mislukt");
        return result;
    }

    uint16_t count = 20;
    std::vector<wifi_ap_record_t> records(count);
    if (esp_wifi_scan_get_ap_records(&count, records.data()) != ESP_OK)
        return result;
    records.resize(count);
    std::sort(records.begin(), records.end(),
              [](const wifi_ap_record_t &a, const wifi_ap_record_t &b) { return a.rssi > b.rssi; });

    for (const auto &r : records)
    {
        std::string name((const char *)r.ssid);
        if (!name.empty() && std::find(result.begin(), result.end(), name) == result.end())
            result.push_back(name);
    }
    ESP_LOGI(TAG, "%d netwerken gevonden", (int)result.size());
    return result;
}

void net_start_ap(const char *ssid, const char *password)
{
    wifi_config_t ap = {};
    strlcpy((char *)ap.ap.ssid, ssid, sizeof(ap.ap.ssid));
    ap.ap.ssid_len = strlen(ssid);
    strlcpy((char *)ap.ap.password, password, sizeof(ap.ap.password));
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
    ap.ap.channel = 1;
    ap.ap.max_connection = 4;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    if (!s_started)
    {
        ESP_ERROR_CHECK(esp_wifi_start());
        s_started = true;
    }
    ESP_LOGI(TAG, "Access point '%s' gestart", ssid);
}

int net_ap_client_count()
{
    wifi_sta_list_t list = {};
    if (esp_wifi_ap_get_sta_list(&list) != ESP_OK)
        return 0;
    return list.num;
}
