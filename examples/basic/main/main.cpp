/**
 * ESP Dashboard Plus — Basic IDF Example
 *
 * Hardware: Any ESP32 variant
 * Build:    idf.py build flash monitor
 * Open:     https://<device-ip>/ in browser (accept self-signed cert warning)
 */
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_dashboard_plus.h"
#include "dashboard_html.h"

static const char* TAG = "example";

#define WIFI_SSID     "YOUR_SSID"
#define WIFI_PASSWORD "YOUR_PASSWORD"

// ─── WiFi ────────────────────────────────────────────────────────────────────

static EventGroupHandle_t s_wifi_event_group;
#define WIFI_CONNECTED_BIT BIT0

static void wifi_event_handler(void*, esp_event_base_t base,
                                int32_t id, void* data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t* event = (ip_event_got_ip_t*)data;
        ESP_LOGI(TAG, "IP: " IPSTR, IP2STR(&event->ip_info.ip));
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

static void wifi_init_sta() {
    s_wifi_event_group = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                        wifi_event_handler, nullptr, nullptr);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                        wifi_event_handler, nullptr, nullptr);

    wifi_config_t wifi_config = {};
    strncpy((char*)wifi_config.sta.ssid,     WIFI_SSID,     sizeof(wifi_config.sta.ssid));
    strncpy((char*)wifi_config.sta.password, WIFI_PASSWORD, sizeof(wifi_config.sta.password));
    wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_connect());

    xEventGroupWaitBits(s_wifi_event_group, WIFI_CONNECTED_BIT,
                        pdFALSE, pdTRUE, portMAX_DELAY);
}

// ─── app_main ────────────────────────────────────────────────────────────────

static ESPDashboardPlus dashboard("My ESP32");

extern "C" void app_main() {
    ESP_ERROR_CHECK(nvs_flash_init());
    wifi_init_sta();

    ESP_ERROR_CHECK(dashboard.begin(
        DASHBOARD_HTML_DATA, DASHBOARD_HTML_SIZE,
        /*maxCards=*/ 16, /*enableOTA=*/ true, /*enableConsole=*/ true));

    dashboard.setTitle("My ESP32");
    dashboard.setSubtitle("IDF Example");
    dashboard.setVersionInfo("2.0.0", "Never");

    dashboard.onCommand([](const char* cmd) {
        if (strcmp(cmd, "help") == 0)
            dashboard.logInfo("Commands: help, status, reboot");
        else if (strcmp(cmd, "reboot") == 0) {
            dashboard.logWarning("Rebooting...");
            vTaskDelay(pdMS_TO_TICKS(2000));
            esp_restart();
        } else {
            char buf[80];
            snprintf(buf, sizeof(buf), "Unknown command: %s", cmd);
            dashboard.logWarning(buf);
        }
    });

    auto* temp = dashboard.addStatCard("temp", "Temperature", "23.5", "°C");
    temp->variant = CardVariant::PRIMARY;

    auto* hum = dashboard.addStatCard("humidity", "Humidity", "45", "%");
    hum->variant = CardVariant::INFO;

    auto* cpu = dashboard.addGaugeCard("cpu", "CPU Usage", 0, 100, "%");
    cpu->data.gauge.warnThresh   = 60.0f;
    cpu->data.gauge.dangerThresh = 85.0f;

    auto* chart = dashboard.addChartCard("multi", "Temp & Humidity", ChartType::LINE, 20);
    (void)chart;
    int tempIdx = dashboard.addChartSeries("multi", "Temperature", "primary");
    int humIdx  = dashboard.addChartSeries("multi", "Humidity",    "info");

    auto* led = dashboard.addToggleCard("led", "LED", "Onboard LED", false);
    led->onToggle = [](bool val) {
        ESP_LOGI(TAG, "LED: %s", val ? "ON" : "OFF");
    };

    auto* brightness = dashboard.addSliderCard("brightness", "Brightness", 0, 100, 5, "%");
    brightness->onSlider = [](int val) {
        ESP_LOGI(TAG, "Brightness: %d%%", val);
    };

    auto* restart = dashboard.addActionButton(
        "restart", "Device", "Restart",
        "Restart Device?", "The device will reboot.",
        []() {
            ESP_LOGI(TAG, "Restart requested");
            vTaskDelay(pdMS_TO_TICKS(1000));
            esp_restart();
        });
    restart->variant = CardVariant::WARNING;

    dashboard.addGroup("sensors",  "Sensors");
    dashboard.addGroup("charts",   "Charts");
    dashboard.addGroup("controls", "Controls");
    dashboard.addCardToGroup("sensors",  "temp");
    dashboard.addCardToGroup("sensors",  "humidity");
    dashboard.addCardToGroup("sensors",  "cpu");
    dashboard.addCardToGroup("charts",   "multi");
    dashboard.addCardToGroup("controls", "led");
    dashboard.addCardToGroup("controls", "brightness");
    dashboard.addCardToGroup("controls", "restart");

    dashboard.logInfo("Dashboard ready");

    float temperature = 23.5f;
    float humidity    = 45.0f;
    int   cpuUsage    = 30;

    while (true) {
        dashboard.loop();

        static int64_t lastUpdate = 0;
        int64_t now = esp_timer_get_time() / 1000LL;
        if (now - lastUpdate > 2000) {
            lastUpdate = now;

            temperature += ((rand() % 21) - 10) / 10.0f;
            if (temperature < 15.0f) temperature = 15.0f;
            if (temperature > 35.0f) temperature = 35.0f;

            humidity += (rand() % 11) - 5;
            if (humidity < 30.0f) humidity = 30.0f;
            if (humidity > 70.0f) humidity = 70.0f;

            cpuUsage += (rand() % 21) - 10;
            if (cpuUsage < 10) cpuUsage = 10;
            if (cpuUsage > 90) cpuUsage = 90;

            char buf[16];
            snprintf(buf, sizeof(buf), "%.1f", temperature);
            dashboard.updateStatCard("temp", buf);

            snprintf(buf, sizeof(buf), "%.0f", humidity);
            dashboard.updateStatCard("humidity", buf);

            dashboard.updateGaugeCard("cpu",  (float)cpuUsage);
            dashboard.updateChartCard("multi", tempIdx, temperature);
            dashboard.updateChartCard("multi", humIdx,  humidity);
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
