# ds4.h, pad.h and motion.h are read from the receiver. Nothing is written there.
idf_component_register(SRCS "main.c" PRIV_REQUIRES esp_timer esp_driver_gpio)
target_include_directories(${COMPONENT_LIB} PRIVATE ../../../main ../../../link)
