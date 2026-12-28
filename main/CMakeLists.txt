idf_component_register(SRCS "main.c" "probe.c" "usb.c" "settings.c" "binding.c" PRIV_REQUIRES esp_partition esp_rom nvs_flash classic_spp esp_timer esp_driver_gpio esp_hal_ana_conv)
target_include_directories(${COMPONENT_LIB} PRIVATE ../.local ../link ../components/classic_spp/src ../components/classic_spp/bt_br/include ../components/classic_spp/esp_sdr/include)
