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

// --- Base64 decode (reused from original library) ----------------------------

static size_t _b64_decoded_len(const char* input, size_t inLen) {
    if (inLen < 2) return 0;
    size_t padding = 0;
    if (inLen >= 1 && input[inLen - 1] == '=') padding++;
    if (inLen >= 2 && input[inLen - 2] == '=') padding++;
    return (inLen * 3 / 4) - padding;
}

static void _b64_decode(const char* input, size_t inLen, uint8_t* output) {
    static const char* b64chars =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t j = 0;
    uint32_t buf = 0;
    int bits = 0;
    for (size_t i = 0; i < inLen; i++) {
        char c = input[i];
        if (c == '=') break;
        const char* p = strchr(b64chars, c);
        if (!p) continue;
        buf = (buf << 6) | (uint32_t)(p - b64chars);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            output[j++] = (uint8_t)((buf >> bits) & 0xFF);
        }
    }
}

// --- _handleWebSocketMessage() -----------------------------------------------

void ESPDashboardPlus::_handleWebSocketMessage(const char* data, size_t len) {
    if (!data || len == 0) return;

    cJSON* doc = cJSON_ParseWithLength(data, len);
    if (!doc) {
        ESP_LOGW(TAG, "WS JSON parse failed");
        return;
    }

    cJSON* typeItem = cJSON_GetObjectItem(doc, "type");
    if (!typeItem || !cJSON_IsString(typeItem)) {
        cJSON_Delete(doc);
        return;
    }
    const char* type = typeItem->valuestring;

    if (strcmp(type, "init") == 0) {
        cJSON_Delete(doc);
        return;
    }

    if (strcmp(type, "action") == 0) {
        cJSON* cardIdItem = cJSON_GetObjectItem(doc, "cardId");
        cJSON* actionItem = cJSON_GetObjectItem(doc, "action");
        cJSON* dataObj    = cJSON_GetObjectItem(doc, "data");
        if (!cardIdItem || !actionItem) { cJSON_Delete(doc); return; }

        const char* cardId = cardIdItem->valuestring;
        const char* action = actionItem->valuestring;
        DashboardCardEntry* e = _findById(cardId);

        if (e) {
            if (strcmp(action, "click") == 0 || strcmp(action, "confirm") == 0) {
                if (e->onButton) e->onButton();
            } else if (strcmp(action, "change") == 0 || strcmp(action, "submit") == 0) {
                cJSON* val = dataObj ? cJSON_GetObjectItem(dataObj, "value") : nullptr;
                if (val && cJSON_IsString(val) && e->onInput)
                    e->onInput(val->valuestring);
                if (val && cJSON_IsBool(val) && e->onToggle)
                    e->onToggle(cJSON_IsTrue(val));
                if (val && cJSON_IsNumber(val) && e->onSlider)
                    e->onSlider((int)val->valuedouble);
            } else if (strcmp(action, "color") == 0) {
                cJSON* col = dataObj ? cJSON_GetObjectItem(dataObj, "color") : nullptr;
                if (col && e->onColor) e->onColor(col->valuestring);
            } else if (strcmp(action, "timezone") == 0 && dataObj) {
                cJSON* tz  = cJSON_GetObjectItem(dataObj, "timezone");
                cJSON* off = cJSON_GetObjectItem(dataObj, "offset");
                cJSON* ofs = cJSON_GetObjectItem(dataObj, "offsetString");
                if (tz && e->onTimezone) {
                    e->onTimezone(
                        tz->valuestring,
                        off ? (int)off->valuedouble : 0,
                        ofs ? ofs->valuestring : "");
                    snprintf(e->data.timezone.value, sizeof(e->data.timezone.value),
                             "%s", tz->valuestring);
                }
            } else if (strcmp(action, "location") == 0 && dataObj) {
                cJSON* lat = cJSON_GetObjectItem(dataObj, "latitude");
                cJSON* lon = cJSON_GetObjectItem(dataObj, "longitude");
                if (lat && lon) {
                    e->data.location.latitude  = (float)lat->valuedouble;
                    e->data.location.longitude = (float)lon->valuedouble;
                    if (e->onLocation)
                        e->onLocation(e->data.location.latitude,
                                      e->data.location.longitude);
                }
            } else if (strcmp(action, "date") == 0) {
                cJSON* val = dataObj ? cJSON_GetObjectItem(dataObj, "value") : nullptr;
                if (val && cJSON_IsString(val)) {
                    snprintf(e->data.date_field.value, sizeof(e->data.date_field.value),
                             "%s", val->valuestring);
                    if (e->onDate) e->onDate(val->valuestring);
                }
            } else if (strcmp(action, "time") == 0) {
                cJSON* val = dataObj ? cJSON_GetObjectItem(dataObj, "value") : nullptr;
                if (val && cJSON_IsString(val)) {
                    snprintf(e->data.time_field.value, sizeof(e->data.time_field.value),
                             "%s", val->valuestring);
                    if (e->onTime) e->onTime(val->valuestring);
                }
            } else if (strcmp(action, "dropdown") == 0) {
                cJSON* val = dataObj ? cJSON_GetObjectItem(dataObj, "value") : nullptr;
                if (val && cJSON_IsString(val)) {
                    snprintf(e->data.dropdown.value, sizeof(e->data.dropdown.value),
                             "%s", val->valuestring);
                    if (e->onDropdown) e->onDropdown(val->valuestring);
                }
            }

            if (_enableOTA) {
                if (strcmp(action, "ota_start") == 0 && dataObj) {
                    cJSON* sz = cJSON_GetObjectItem(dataObj, "size");
                    if (sz) {
                        _otaSize     = (size_t)sz->valuedouble;
                        _otaReceived = 0;
                        ota_begin(_otaSize);
                    }
                } else if (strcmp(action, "ota_chunk") == 0 && dataObj) {
                    cJSON* b64 = cJSON_GetObjectItem(dataObj, "data");
                    if (b64 && ota_in_progress()) {
                        size_t dlen = _b64_decoded_len(b64->valuestring,
                                                       strlen(b64->valuestring));
                        if (dlen > 0) {
                            auto* decoded = new uint8_t[dlen];
                            _b64_decode(b64->valuestring, strlen(b64->valuestring), decoded);
                            ota_write(decoded, dlen);
                            _otaReceived += dlen;
                            delete[] decoded;
                        }
                    }
                } else if (strcmp(action, "ota_end") == 0) {
                    ota_end(_otaSize, _otaReceived);
                }
            }
        }
        cJSON_Delete(doc);
        return;
    }

    if (strcmp(type, "command") == 0) {
        cJSON* cmd = cJSON_GetObjectItem(doc, "command");
        if (cmd && cJSON_IsString(cmd) && _onCommandCb) {
            _onCommandCb(cmd->valuestring);
        }
        cJSON_Delete(doc);
        return;
    }

    if (_enableOTA) {
        if (strcmp(type, "ota_start") == 0) {
            cJSON* sz = cJSON_GetObjectItem(doc, "size");
            if (sz) {
                _otaSize = (size_t)sz->valuedouble;
                _otaReceived = 0;
                ota_begin(_otaSize);
            }
        } else if (strcmp(type, "ota_chunk") == 0 && ota_in_progress()) {
            cJSON* b64 = cJSON_GetObjectItem(doc, "data");
            if (b64) {
                size_t dlen = _b64_decoded_len(b64->valuestring,
                                               strlen(b64->valuestring));
                if (dlen > 0) {
                    auto* decoded = new uint8_t[dlen];
                    _b64_decode(b64->valuestring, strlen(b64->valuestring), decoded);
                    ota_write(decoded, dlen);
                    _otaReceived += dlen;
                    delete[] decoded;
                }
            }
        } else if (strcmp(type, "ota_end") == 0) {
            ota_end(_otaSize, _otaReceived);
        }
    }

    cJSON_Delete(doc);
}
