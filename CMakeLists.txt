# Guard: scripts may not exist yet (added in a later task)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/scripts/gen_cert.py")
    execute_process(
        COMMAND ${PYTHON} "${CMAKE_CURRENT_SOURCE_DIR}/scripts/gen_cert.py"
                "${CMAKE_CURRENT_SOURCE_DIR}/certs"
        RESULT_VARIABLE _cert_result
        ERROR_VARIABLE  _cert_error
    )
    if(NOT _cert_result EQUAL 0)
        message(FATAL_ERROR "Certificate generation failed:\n${_cert_error}")
    endif()
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/scripts/html_to_header_idf.py")
    execute_process(
        COMMAND ${PYTHON} "${CMAKE_CURRENT_SOURCE_DIR}/scripts/html_to_header_idf.py"
                "${CMAKE_CURRENT_SOURCE_DIR}/extras/dashboard.html"
                "${CMAKE_CURRENT_SOURCE_DIR}/src/dashboard_html.c"
        RESULT_VARIABLE _html_result
        ERROR_VARIABLE  _html_error
    )
    if(NOT _html_result EQUAL 0)
        message(FATAL_ERROR "HTML conversion failed:\n${_html_error}")
    endif()
endif()

set(COMPONENT_SRCS
    "src/esp_dashboard_plus.cpp"
    "src/dashboard_server.cpp"
    "src/dashboard_cards.cpp"
    "src/dashboard_ota.cpp"
)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/dashboard_html.c")
    list(APPEND COMPONENT_SRCS "src/dashboard_html.c")
endif()

idf_component_register(
    SRCS ${COMPONENT_SRCS}
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src"
    REQUIRES esp_https_server cjson esp_wifi nvs_flash esp_event app_update esp_timer
)

# Embed TLS certificates as binary symbols (only when certs exist)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/certs/server.crt" AND
   EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/certs/server.key")
    target_add_binary_data(${COMPONENT_LIB} "certs/server.crt" TEXT)
    target_add_binary_data(${COMPONENT_LIB} "certs/server.key" TEXT)
endif()
