idf_component_register(
    SRCS "main.cpp"
    INCLUDE_DIRS "."
    REQUIRES esp_dashboard_plus esp_wifi nvs_flash
)
