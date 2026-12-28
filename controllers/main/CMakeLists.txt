if("$ENV{PAD_RADIO}" STREQUAL "classic")
    set(sources classic.c)
    set(deps classic_spp esp_hal_ana_conv)
else()
    set(gap "$ENV{IDF_PATH}/examples/bluetooth/esp_hid_host/main")
    set(sources xbox.c "${gap}/esp_hid_gap.c")
    set(deps esp_hid bt)
endif()
idf_component_register(SRCS receiver.c ../../main/usb.c ../../main/settings.c ${sources}
    PRIV_INCLUDE_DIRS . ../../main ../../link ${gap}
    PRIV_REQUIRES nvs_flash esp_timer esp_driver_gpio ${deps})
