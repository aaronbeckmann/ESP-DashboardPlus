#include "unity.h"
#include "esp_dashboard_plus.h"
#include "dashboard_cards.h"
#include "cJSON.h"
#include <string.h>

// ─── Pool allocation ─────────────────────────────────────────────────────────

TEST_CASE("cards_alloc_slot returns nullptr when pool is full", "[cards]") {
    const size_t N = 3;
    DashboardCardEntry pool[N];
    cards_pool_init(pool, N);

    for (size_t i = 0; i < N; i++) {
        DashboardCardEntry* e = cards_alloc_slot(pool, N);
        TEST_ASSERT_NOT_NULL(e);
    }
    DashboardCardEntry* e = cards_alloc_slot(pool, N);
    TEST_ASSERT_NULL(e);
}

TEST_CASE("cards_alloc_slot initialises sizeX/sizeY to 1", "[cards]") {
    DashboardCardEntry pool[2];
    cards_pool_init(pool, 2);
    DashboardCardEntry* e = cards_alloc_slot(pool, 2);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_EQUAL_INT(1, e->sizeX);
    TEST_ASSERT_EQUAL_INT(1, e->sizeY);
}

// ─── Card lookup ─────────────────────────────────────────────────────────────

TEST_CASE("cards_find_by_id returns correct entry", "[cards]") {
    DashboardCardEntry pool[4];
    cards_pool_init(pool, 4);

    DashboardCardEntry* a = cards_alloc_slot(pool, 4);
    strncpy(a->id, "alpha", sizeof(a->id) - 1);

    DashboardCardEntry* b = cards_alloc_slot(pool, 4);
    strncpy(b->id, "beta", sizeof(b->id) - 1);

    TEST_ASSERT_EQUAL_PTR(a, cards_find_by_id(pool, 4, "alpha"));
    TEST_ASSERT_EQUAL_PTR(b, cards_find_by_id(pool, 4, "beta"));
    TEST_ASSERT_NULL(cards_find_by_id(pool, 4, "gamma"));
}

TEST_CASE("cards_find_by_id returns nullptr for inactive slot", "[cards]") {
    DashboardCardEntry pool[2];
    cards_pool_init(pool, 2);
    DashboardCardEntry* e = cards_alloc_slot(pool, 2);
    strncpy(e->id, "mycard", sizeof(e->id) - 1);
    cards_free_entry(e);
    TEST_ASSERT_NULL(cards_find_by_id(pool, 2, "mycard"));
}

// ─── String converters ───────────────────────────────────────────────────────

TEST_CASE("variant_to_str returns correct strings", "[cards]") {
    TEST_ASSERT_EQUAL_STRING("primary",   variant_to_str(CardVariant::PRIMARY));
    TEST_ASSERT_EQUAL_STRING("success",   variant_to_str(CardVariant::SUCCESS));
    TEST_ASSERT_EQUAL_STRING("warning",   variant_to_str(CardVariant::WARNING));
    TEST_ASSERT_EQUAL_STRING("danger",    variant_to_str(CardVariant::DANGER));
    TEST_ASSERT_EQUAL_STRING("info",      variant_to_str(CardVariant::INFO));
    TEST_ASSERT_EQUAL_STRING("secondary", variant_to_str(CardVariant::SECONDARY));
}

TEST_CASE("card_type_to_str round-trips known types", "[cards]") {
    TEST_ASSERT_EQUAL_STRING("stat",     card_type_to_str(CardType::STAT));
    TEST_ASSERT_EQUAL_STRING("chart",    card_type_to_str(CardType::CHART));
    TEST_ASSERT_EQUAL_STRING("toggle",   card_type_to_str(CardType::TOGGLE));
    TEST_ASSERT_EQUAL_STRING("gauge",    card_type_to_str(CardType::GAUGE));
}

// ─── cJSON serialization ─────────────────────────────────────────────────────

TEST_CASE("cards_to_cjson produces correct type and id for stat card", "[cards]") {
    DashboardCardEntry pool[2];
    cards_pool_init(pool, 2);
    DashboardCardEntry* e = cards_alloc_slot(pool, 2);
    TEST_ASSERT_NOT_NULL(e);

    e->type = CardType::STAT;
    strncpy(e->id,    "temp",        sizeof(e->id)    - 1);
    strncpy(e->title, "Temperature", sizeof(e->title) - 1);
    strncpy(e->data.stat.value, "23.5", sizeof(e->data.stat.value) - 1);
    strncpy(e->data.stat.unit,  "C",    sizeof(e->data.stat.unit)  - 1);

    cJSON* card = cards_to_cjson(e);
    TEST_ASSERT_NOT_NULL(card);

    cJSON* id   = cJSON_GetObjectItem(card, "id");
    cJSON* type = cJSON_GetObjectItem(card, "type");
    TEST_ASSERT_NOT_NULL(id);
    TEST_ASSERT_NOT_NULL(type);
    TEST_ASSERT_EQUAL_STRING("temp", id->valuestring);
    TEST_ASSERT_EQUAL_STRING("stat", type->valuestring);

    cJSON* cfg   = cJSON_GetObjectItem(card, "config");
    TEST_ASSERT_NOT_NULL(cfg);
    cJSON* value = cJSON_GetObjectItem(cfg, "value");
    TEST_ASSERT_NOT_NULL(value);
    TEST_ASSERT_EQUAL_STRING("23.5", value->valuestring);

    cJSON_Delete(card);
}

TEST_CASE("cards_to_cjson stat card has no trend key when trend is empty", "[cards]") {
    DashboardCardEntry pool[1];
    cards_pool_init(pool, 1);
    DashboardCardEntry* e = cards_alloc_slot(pool, 1);
    e->type = CardType::STAT;
    strncpy(e->id,    "x", sizeof(e->id)    - 1);
    strncpy(e->title, "X", sizeof(e->title) - 1);
    e->data.stat.trend[0] = '\0';

    cJSON* card = cards_to_cjson(e);
    cJSON* cfg  = cJSON_GetObjectItem(card, "config");
    TEST_ASSERT_NULL(cJSON_GetObjectItem(cfg, "trend"));
    cJSON_Delete(card);
}

TEST_CASE("cards_to_cjson toggle card serialises boolean value", "[cards]") {
    DashboardCardEntry pool[1];
    cards_pool_init(pool, 1);
    DashboardCardEntry* e = cards_alloc_slot(pool, 1);
    e->type = CardType::TOGGLE;
    strncpy(e->id,    "led", sizeof(e->id)    - 1);
    strncpy(e->title, "LED", sizeof(e->title) - 1);
    e->data.toggle.value = true;

    cJSON* card = cards_to_cjson(e);
    cJSON* cfg  = cJSON_GetObjectItem(card, "config");
    cJSON* val  = cJSON_GetObjectItem(cfg, "value");
    TEST_ASSERT_NOT_NULL(val);
    TEST_ASSERT_TRUE(cJSON_IsTrue(val));
    cJSON_Delete(card);
}

// ─── dashboard_constrain ─────────────────────────────────────────────────────

TEST_CASE("dashboard_constrain clamps values to range", "[cards]") {
    TEST_ASSERT_EQUAL_INT(0,   dashboard_constrain(-5,  0, 100));
    TEST_ASSERT_EQUAL_INT(100, dashboard_constrain(200, 0, 100));
    TEST_ASSERT_EQUAL_INT(50,  dashboard_constrain(50,  0, 100));
}

// ─── Test runner entry point ─────────────────────────────────────────────────

extern "C" void app_main() {
    UNITY_BEGIN();
    unity_run_all_tests();
    UNITY_END();
}
