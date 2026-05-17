#include "esp_dashboard_plus.h"
#include "dashboard_server.h"
#include "dashboard_cards.h"
#include "dashboard_ota.h"
#include <string.h>
#include <stdlib.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "cJSON.h"

static const char* TAG = "dashboard";

// Milliseconds since boot
static inline int64_t _millis() {
    return esp_timer_get_time() / 1000LL;
}

// ─── Constructor / Destructor ────────────────────────────────────────────────

ESPDashboardPlus::ESPDashboardPlus(const char* title)
    : _cards(nullptr), _maxCards(0), _cardCount(0),
      _groupCount(0), _server(nullptr),
      _enableOTA(true), _enableConsole(true),
      _lastHeartbeatUs(0),
      _otaHandle(nullptr), _otaPartition(nullptr),
      _otaSize(0), _otaReceived(0),
      _htmlData(nullptr), _htmlSize(0)
{
    strncpy(_title, title, sizeof(_title) - 1);
    _title[sizeof(_title) - 1] = '\0';
    _subtitle[0]   = '\0';
    _version[0]    = '\0';
    _lastUpdate[0] = '\0';
    memset(_groups, 0, sizeof(_groups));
}

ESPDashboardPlus::~ESPDashboardPlus() {
    if (_cards) {
        for (size_t i = 0; i < _maxCards; i++) {
            if (_cards[i].active) cards_free_entry(&_cards[i]);
        }
        delete[] _cards;
        _cards = nullptr;
    }
    server_stop(static_cast<httpd_handle_t>(_server));
}

// ─── begin() ────────────────────────────────────────────────────────────────

esp_err_t ESPDashboardPlus::begin(const uint8_t* htmlData, size_t htmlSize,
                                   size_t maxCards, bool enableOTA,
                                   bool enableConsole, uint16_t port) {
    _htmlData      = htmlData;
    _htmlSize      = htmlSize;
    _enableOTA     = enableOTA;
    _enableConsole = enableConsole;

    // Allocate card pool — single contiguous allocation
    _cards    = new DashboardCardEntry[maxCards];
    _maxCards = maxCards;
    _cardCount = 0;
    cards_pool_init(_cards, _maxCards);

    // Start HTTPS + WSS server
    httpd_handle_t handle = nullptr;
    esp_err_t err = server_start(this, port, &handle);
    if (err != ESP_OK) {
        delete[] _cards;
        _cards = nullptr;
        return err;
    }
    _server = handle;

    ESP_LOGI(TAG, "Dashboard started on port %u (OTA:%s Console:%s)",
             port,
             enableOTA     ? "on" : "off",
             enableConsole ? "on" : "off");
    return ESP_OK;
}

// ─── loop() ─────────────────────────────────────────────────────────────────

void ESPDashboardPlus::loop() {
    int64_t now = _millis();
    if (now - _lastHeartbeatUs >= 2500) {
        _lastHeartbeatUs = now;

        cJSON* doc = cJSON_CreateObject();
        cJSON_AddStringToObject(doc, "type", "heartbeat");
        cJSON_AddNumberToObject(doc, "timestamp", (double)now);
        char* json = cJSON_PrintUnformatted(doc);
        cJSON_Delete(doc);
        if (json) {
            _broadcastJson(json);
            free(json);
        }
    }
}

// ─── setters ────────────────────────────────────────────────────────────────

void ESPDashboardPlus::setTitle(const char* title) {
    strncpy(_title, title, sizeof(_title) - 1);
}

void ESPDashboardPlus::setSubtitle(const char* subtitle) {
    strncpy(_subtitle, subtitle, sizeof(_subtitle) - 1);
}

void ESPDashboardPlus::setVersionInfo(const char* version, const char* lastUpdate) {
    strncpy(_version, version, sizeof(_version) - 1);
    if (lastUpdate) strncpy(_lastUpdate, lastUpdate, sizeof(_lastUpdate) - 1);
}

void ESPDashboardPlus::onCommand(std::function<void(const char*)> handler) {
    _onCommandCb = handler;
}

// ─── Internal helpers ────────────────────────────────────────────────────────

DashboardCardEntry* ESPDashboardPlus::_findSlot() {
    return cards_alloc_slot(_cards, _maxCards);
}

DashboardCardEntry* ESPDashboardPlus::_findById(const char* id) {
    return cards_find_by_id(_cards, _maxCards, id);
}

void ESPDashboardPlus::_broadcastJson(const char* json) {
    server_broadcast(static_cast<httpd_handle_t>(_server), json);
}

void ESPDashboardPlus::_broadcastUpdate(const char* cardId, const char* dataJson) {
    cJSON* doc = cJSON_CreateObject();
    cJSON_AddStringToObject(doc, "type",   "update");
    cJSON_AddStringToObject(doc, "cardId", cardId);
    // dataJson is already a JSON object string; embed it raw
    cJSON* data = cJSON_Parse(dataJson);
    if (data) cJSON_AddItemToObject(doc, "data", data);
    char* out = cJSON_PrintUnformatted(doc);
    cJSON_Delete(doc);
    if (out) { _broadcastJson(out); free(out); }
}

void ESPDashboardPlus::_broadcastLog(LogLevel level, const char* message) {
    if (!_enableConsole) return;

    int64_t ms   = _millis();
    int64_t secs = ms / 1000;
    int64_t mins = secs / 60;
    int64_t hrs  = mins / 60;

    char ts[16];
    snprintf(ts, sizeof(ts), "%02lld:%02lld:%02lld.%03lld",
             hrs % 24, mins % 60, secs % 60, ms % 1000);

    cJSON* doc = cJSON_CreateObject();
    cJSON_AddStringToObject(doc, "type",      "log");
    cJSON_AddStringToObject(doc, "timestamp", ts);
    cJSON_AddStringToObject(doc, "level",     log_level_to_str(level));
    cJSON_AddStringToObject(doc, "message",   message);
    char* out = cJSON_PrintUnformatted(doc);
    cJSON_Delete(doc);
    if (out) { _broadcastJson(out); free(out); }
}

// ─── _sendInitToClient() ─────────────────────────────────────────────────────

void ESPDashboardPlus::_sendInitToClient(httpd_req_t* req) {
    cJSON* doc = cJSON_CreateObject();
    cJSON_AddStringToObject(doc, "type",  "init");
    cJSON_AddStringToObject(doc, "title", _title);
    if (_subtitle[0])   cJSON_AddStringToObject(doc, "subtitle",   _subtitle);
    if (_version[0])    cJSON_AddStringToObject(doc, "version",    _version);
    if (_lastUpdate[0]) cJSON_AddStringToObject(doc, "lastUpdate", _lastUpdate);
    cJSON_AddBoolToObject(doc, "enableOTA",     _enableOTA);
    cJSON_AddBoolToObject(doc, "enableConsole", _enableConsole);

    cJSON* cards = cJSON_AddArrayToObject(doc, "cards");
    for (size_t i = 0; i < _maxCards; i++) {
        if (_cards[i].active) {
            cJSON_AddItemToArray(cards, cards_to_cjson(&_cards[i]));
        }
    }

    if (_groupCount > 0) {
        cJSON* groups = cJSON_AddArrayToObject(doc, "groups");
        for (int i = 0; i < _groupCount; i++) {
            cJSON* g = cJSON_CreateObject();
            cJSON_AddStringToObject(g, "id",    _groups[i].id);
            cJSON_AddStringToObject(g, "title", _groups[i].title);
            cJSON* ids = cJSON_AddArrayToObject(g, "cardIds");
            for (int j = 0; j < _groups[i].cardCount; j++) {
                cJSON_AddItemToArray(ids, cJSON_CreateString(_groups[i].cardIds[j]));
            }
            cJSON_AddItemToArray(groups, g);
        }
    }

    char* out = cJSON_PrintUnformatted(doc);
    cJSON_Delete(doc);
    if (out) {
        server_send_to_client(req, out);
        free(out);
    }
}

// ─── _onClientConnect() ──────────────────────────────────────────────────────

void ESPDashboardPlus::_onClientConnect(httpd_req_t* req) {
    _sendInitToClient(req);
}
