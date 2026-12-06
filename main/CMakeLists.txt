idf_component_register(SRCS "led_test.c" "app_main.c"
                    INCLUDE_DIRS "."
                    PRIV_REQUIRES esp_driver_gpio)
