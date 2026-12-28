set(root "${CMAKE_CURRENT_LIST_DIR}/../../..")
set(driver "${root}/components/classic_spp")
idf_component_register(SRCS air.c links.c "${root}/experiments/scheduler/scheduler.c"
    PRIV_REQUIRES classic_spp esp_driver_gpio esp_timer esp_hal_ana_conv
    PRIV_INCLUDE_DIRS "${root}/link" "${root}/main" "${driver}/src"
        "${driver}/bt_br/include" "${root}/experiments/scheduler")
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
