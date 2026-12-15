file(GLOB U8G2_CLIB_SRCS "${CMAKE_CURRENT_LIST_DIR}/clib/*.c")

idf_component_register(
    SRCS "u8g2_esp_idf_hal.c" ${U8G2_CLIB_SRCS}
    INCLUDE_DIRS "clib" "."
    REQUIRES esp_driver_i2c
)

target_compile_definitions(${COMPONENT_LIB} PUBLIC U8X8_WITH_USER_PTR)
