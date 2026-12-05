idf_component_register(SRCS "runtime.c" "board_io.c"
                       INCLUDE_DIRS "include" "../../sdk/include"
                       PRIV_REQUIRES esp_driver_gpio esp_driver_rmt esp_timer esp_system heap)
