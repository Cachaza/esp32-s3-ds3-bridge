# ds4.h, pad.h and motion.h are read from the receiver. Nothing is written there.
idf_component_register(SRCS "main.c" PRIV_REQUIRES esp_timer esp_driver_gpio)
target_include_directories(${COMPONENT_LIB} PRIVATE ../../../main ../../../link)

# Optional on-chip controller simulator. No RF, ADC or DAC driver is linked.
if(DS3_PAD_BENCH)
    set(root "${CMAKE_CURRENT_LIST_DIR}/../../..")
    set(br "${root}/components/classic_spp")
    if(NOT EXISTS "${br}/src/spp_packet.c")
        message(FATAL_ERROR "Run python tools/prepare.py from the receiver root first")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE DS3_PAD_BENCH=1)
    target_include_directories(${COMPONENT_LIB} PRIVATE "${root}/tests" "${br}/bt_br/include"
        "${br}/src" "${root}/experiments/scheduler")
    set(bench main_loopback.c "${root}/experiments/scheduler/scheduler.c"
        "${root}/link/hid_host.c" "${br}/src/spp_packet.c"
        "${br}/bt_br/src/bt_rx.c" "${br}/bt_br/src/bt_gfsk.c" "${br}/bt_br/src/bt_bb.c")
    target_sources(${COMPONENT_LIB} PRIVATE ${bench} "${br}/bt_br/src/bt_rx_pie.S")
    set_source_files_properties(${bench} PROPERTIES COMPILE_OPTIONS "-O2")
endif()
