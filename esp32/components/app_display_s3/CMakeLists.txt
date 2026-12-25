set(S3_SRCS)
set(S3_PRIV_INCLUDE_DIRS)
set(S3_REQUIRES)
if(OHPANEL_S3)
    list(APPEND S3_REQUIRES esp_lvgl_port lvgl__lvgl)
    set(S3_BIN ${CMAKE_CURRENT_LIST_DIR}/src/s3_assets.bin)
    if(NOT EXISTS "${S3_BIN}")
        execute_process(
            COMMAND ${CMAKE_COMMAND} -E env python3 ${CMAKE_CURRENT_LIST_DIR}/../../tools/gen_s3.py --all
            RESULT_VARIABLE gen_result
        )
        if(NOT gen_result EQUAL 0)
            message(FATAL_ERROR "Could not generate ${S3_BIN} (exit ${gen_result})")
        endif()
    endif()

    set(S3_SRCS "src/DisplayS3.cpp" "src/S3Renderer.cpp" "src/S3LVGLRenderer.cpp" "src/S3Assets.cpp"
                "src/DisplayS3Hardware.cpp" "src/S3EngineSink.cpp")
    set(S3_PRIV_INCLUDE_DIRS "${CMAKE_SOURCE_DIR}/boards/s3/board" "$ENV{IDF_PATH}/components/esp_mm/include"
                             "$ENV{IDF_PATH}/components/esp_lcd/include" "$ENV{IDF_PATH}/components/esp_lcd/interface"
                             "$ENV{IDF_PATH}/components/esp_lcd/rgb/include" "$ENV{IDF_PATH}/components/esp_hal_lcd/include"
                             "$ENV{IDF_PATH}/components/esp_driver_i2c/include" "$ENV{IDF_PATH}/components/esp_driver_spi/include"
                             "$ENV{IDF_PATH}/components/hal/include" "$ENV{IDF_PATH}/components/esp_hal_i2c/include"
                             "$ENV{IDF_PATH}/components/esp_hal_gpspi/include" "$ENV{IDF_PATH}/components/esp_hal_parlio/include"
                             "$ENV{IDF_PATH}/components/esp_driver_parlio/include" "$ENV{IDF_PATH}/components/esp_driver_ledc/include"
                             "$ENV{IDF_PATH}/components/esp_hal_ledc/include")
endif()

idf_component_register(
    SRCS ${S3_SRCS}
    INCLUDE_DIRS "include"
    REQUIRES app_display app_openhab nextion_protocol qrcodegen esp_rom heap sound cjson esp_lcd esp_mm
             esp_driver_spi esp_driver_i2c esp_driver_gpio esp_driver_ledc esp_hal_lcd esp_hal_i2c
             ${S3_REQUIRES}
             esp_hal_gpspi esp_hal_parlio hal esp_driver_parlio esp_hal_ledc
    PRIV_INCLUDE_DIRS ${S3_PRIV_INCLUDE_DIRS}
)

if(OHPANEL_S3)
    # IDF's EMBED_FILES expands binary data into a large .byte assembly source.
    # Convert the package straight into an object file instead.
    set(S3_ASSET_OBJECT "${CMAKE_BINARY_DIR}/s3_assets.bin.o")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${S3_BIN}")
    if(NOT EXISTS "${S3_ASSET_OBJECT}" OR "${S3_BIN}" IS_NEWER_THAN "${S3_ASSET_OBJECT}")
        execute_process(
            COMMAND "${CMAKE_OBJCOPY}" --input-target=binary --output-target=elf32-xtensa-le
                    --binary-architecture=xtensa --rename-section .data=.rodata.embedded
                    s3_assets.bin "${S3_ASSET_OBJECT}"
            WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/src"
            RESULT_VARIABLE objcopy_result
        )
        if(NOT objcopy_result EQUAL 0)
            message(FATAL_ERROR "Could not create the S3 asset object (objcopy exit ${objcopy_result})")
        endif()
    endif()
    set_source_files_properties("${S3_ASSET_OBJECT}" PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
    # PlatformIO adds this object to its link inputs through tools/embed_s3_assets.py.
    target_sources(${COMPONENT_LIB} PRIVATE "${S3_ASSET_OBJECT}")
    target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
endif()
