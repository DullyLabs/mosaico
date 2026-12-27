file(GLOB sources *.c *.cpp ../../common/*.c)
list(APPEND sources ../../common/fonts/bolt24.c ../../common/fonts/icons32.c ../../common/fonts/icons40.c ../../common/fonts/text24.c ../../common/fonts/text30.c ../../common/fonts/text44.c)
idf_component_register(SRCS ${sources} INCLUDE_DIRS "." LDFRAGMENTS linker.lf
                       PRIV_REQUIRES app_update bt esp_driver_gpio esp_driver_i2c esp_driver_ledc esp_driver_spi esp_event esp_lcd esp_netif esp_partition esp_pm esp_timer esp_wifi
                                     nvs_flash oft_openh264 oft_protocol)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-unused-parameter -Wno-format-zero-length)
set_source_files_properties(oft_video.cpp PROPERTIES COMPILE_OPTIONS "-O3")
