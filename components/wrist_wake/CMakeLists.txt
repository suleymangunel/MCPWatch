idf_component_register(
    SRCS src/wrist_wake.c src/wrist_gesture.c src/wrist_imu.c
    INCLUDE_DIRS include
    PRIV_INCLUDE_DIRS src
    REQUIRES esp_driver_gpio esp_driver_i2c
    PRIV_REQUIRES esp_hw_support esp_timer esp_driver_usb_serial_jtag)
