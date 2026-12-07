idf_component_register(
        SRCS "main.cpp" "ui/display_hal.cpp" "ui/splash.c" "ui/network_screen.cpp" "ui/printer_screen.cpp"
            "settings/config.cpp" "settings/store.cpp" "settings/runtime.cpp"
            "network/wifi_manager.cpp" "network/portal.cpp" "network/creality_client.cpp"
            "../lib/button/button.cpp"
            "ui/assets/fonts/ui_font_InterSemiBold14.c"
            "ui/assets/fonts/ui_font_InterSemiBold18.c"
            "ui/assets/fonts/ui_font_InterSemiBold24.c"
            "ui/assets/fonts/ui_font_InterSemiBold48.c"
    INCLUDE_DIRS "." "../include"
    REQUIRES arduino-esp32 lvgl arduinojson nvs_flash esp_driver_gpio esp_driver_spi esp_timer esp_system esp_psram spi_flash
    PRIV_INCLUDE_DIRS "../lib/creality_model" "../lib/ws_stream" "../lib/button"
    PRIV_REQUIRES esp_netif lwip esp_http_server esp_wifi mbedtls esp_app_format
)

option(KNOMI_HEAP_OVERLAY "Show internal heap and display refresh rate on the LCD" OFF)
if(KNOMI_HEAP_OVERLAY)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE KNOMI_HEAP_OVERLAY=1)
endif()

set(KNOMI_LOG_LEVEL "DEFAULT" CACHE STRING "KNOMI application log ceiling")
set(knomi_log_levels DEFAULT NONE ERROR WARN INFO DEBUG VERBOSE)
set_property(CACHE KNOMI_LOG_LEVEL PROPERTY STRINGS ${knomi_log_levels})
if(NOT KNOMI_LOG_LEVEL IN_LIST knomi_log_levels)
    message(FATAL_ERROR "KNOMI_LOG_LEVEL must be one of: ${knomi_log_levels}")
endif()
if(NOT KNOMI_LOG_LEVEL STREQUAL "DEFAULT")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE LOG_LOCAL_LEVEL=ESP_LOG_${KNOMI_LOG_LEVEL})
endif()

idf_build_get_property(idf_python PYTHON)
include(ui/assets/generate.cmake)
knomi_generate_gifs(gifs "${idf_python}")
knomi_generate_telemetry_icons(telemetry_icons "${idf_python}")
knomi_generate_heater_art(heater_art "${idf_python}" big)
target_sources(${COMPONENT_LIB} PRIVATE ${gifs} "${telemetry_icons}" "${heater_art}")

set(portal_source "${CMAKE_CURRENT_LIST_DIR}/../web/index.html")
set(portal_builder "${CMAKE_CURRENT_LIST_DIR}/../tools/build_web.py")
set(portal_asset "${CMAKE_CURRENT_BINARY_DIR}/knomi_portal.gz")
add_custom_command(OUTPUT "${portal_asset}"
    COMMAND ${idf_python} "${portal_builder}" "${portal_source}" "${portal_asset}"
    DEPENDS "${portal_source}" "${portal_builder}"
    VERBATIM)
target_add_binary_data(${COMPONENT_LIB} "${portal_asset}" BINARY)