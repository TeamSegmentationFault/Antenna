idf_component_register(SRCS station.c relay_transport.c device_protocol.c
    PRIV_REQUIRES antenna_runtime esp_wifi esp_event esp_netif nvs_flash spi_flash
                  esp_psram esp_timer esp_hw_support lwip mbedtls
                  espressif__esp_websocket_client espressif__cjson)

set(ANTENNA_PROVISION "${PROJECT_DIR}/.local/run/provision.json" CACHE FILEPATH "Local device provisioning JSON")
set(provision_header "${CMAKE_CURRENT_BINARY_DIR}/private_provision.h")
set(provision_dependencies "${PROJECT_DIR}/scripts/firmware-provision.py")
if(EXISTS "${ANTENNA_PROVISION}")
    list(APPEND provision_dependencies "${ANTENNA_PROVISION}")
    file(READ "${ANTENNA_PROVISION}" provision_json)
    string(JSON ca_file GET "${provision_json}" ca_file)
    get_filename_component(provision_dir "${ANTENNA_PROVISION}" DIRECTORY)
    get_filename_component(ca_file "${ca_file}" ABSOLUTE BASE_DIR "${provision_dir}")
    list(APPEND provision_dependencies "${ca_file}")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ANTENNA_PROVISION}")
add_custom_command(OUTPUT "${provision_header}"
    COMMAND "${PYTHON}" "${PROJECT_DIR}/scripts/firmware-provision.py" "${ANTENNA_PROVISION}" "${provision_header}"
    DEPENDS ${provision_dependencies} VERBATIM)
set_property(SOURCE station.c relay_transport.c device_protocol.c APPEND PROPERTY OBJECT_DEPENDS "${provision_header}")
target_include_directories(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
