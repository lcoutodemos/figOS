# figOS: the device OS. core/ services, ui/ toolkit, sys/ system UI and the app API (sys/figos.h).
include(${CMAKE_CURRENT_LIST_DIR}/assets/fonts/fonts.cmake)

# The board's own code (design/os/multi-size.md section 3.1): one file implementing core/board.h per board.
idf_build_get_property(figos_board FIGOS_BOARD)
if(figos_board STREQUAL "crowpanel-1.28")
  set(FIGOS_BOARD_SRCS "core/board_crowpanel.c")
elseif(figos_board STREQUAL "m5stack-stopwatch")
  set(FIGOS_BOARD_SRCS "core/board_stopwatch.c" "core/board_co5300.c" "core/qspi_io.c")
else()
  set(FIGOS_BOARD_SRCS "core/board.c" "core/board_co5300.c" "core/qspi_io.c")
endif()
idf_component_register(SRCS ${FIGOS_BOARD_SRCS} "core/gfx.c" "core/shapes.c" "core/shapes_ref.c" "core/text.c" "core/text_fonts.c"
                            "core/theme.c" "core/audio.c" "core/settings.c" "core/net.c" "core/imu.c" "core/http.c" "core/place.c" "core/console.c" "core/perf.c" "core/pm.c" "core/hwinfo.c"
                            "ui/spring.c" "ui/curved_text.c" "ui/scaling_list.c" "ui/icons.c" "ui/list.c" "ui/widgets.c" "ui/pill.c" "ui/circ.c" "ui/carousel.c" "ui/dot_dial.c" "ui/wheels.c" "ui/mode_dial.c" "ui/thermo.c" "ui/ring.c" "ui/slices.c" "ui/pad.c" "ui/dialog.c" "ui/sheet.c" "ui/talkbar.c" "ui/text_edit.c" "ui/textview.c" "ui/link_status.c" "ui/loading.c"
                            "sys/nav.c" "sys/rotary.c" "sys/leds.c" "sys/os.c" "sys/home.c" "sys/qs.c" "sys/settings_app.c" "sys/clock.c" "sys/datetime_ui.c" "sys/notify.c" "sys/power.c" "sys/launcher.c" "sys/tour.c" "sys/face.c" "ui/menu.c" "ui/top_bar.c" "ui/app_icon.c" "sys/settings_icon.c"
                            "core/secret.c" "sys/link_ui.c" "link/link.c" "link/link_net.c" "link/lk_proto.c" "link/noise.c" "link/lk_crypto.c" "link/lk_mdns.c" "link/lk_store.c" "link/lk_queue.c" "link/lk_flash.c" "sys/perm.c" "sys/recovery.c" "sys/recovery_ui.c" "sys/store_api.c" "sys/fig_err.c" "core/part.c" "core/recstore.c" "core/store.c" "core/logring.c" "core/cdinfo.c"
                            "third_party/monocypher/monocypher.c"
                            "core/net_saved.c" "core/improv.c" "core/portal.c" "core/portal_http.c" "sys/wifi_ui.c" "third_party/qrcodegen/qrcodegen.c"
                            "sys/wasm_apps.c"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "core" "ui" "sys" "link" "third_party/monocypher" "."
                       REQUIRES esp_lcd esp_driver_gpio esp_driver_i2s esp_driver_i2c esp_driver_usb_serial_jtag nvs_flash esp_timer esp_wifi
                                esp_netif esp_event espressif__esp_lcd_co5300 espressif__esp_codec_dev waveshare__esp32_s3_touch_amoled_1_75c espressif__esp_lcd_gc9a01 espressif__led_strip esp_driver_spi esp_driver_pcnt esp_driver_rmt esp_driver_ledc mbedtls esp_mm esp_hw_support esp_pm esp_http_client espressif__cjson esp_partition spi_flash espcoredump esp_app_format wamr
                       EMBED_FILES ${FIGOS_FONT_FILES} "assets/test/dictation.pcm")
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -Wno-unused-function -Wno-unused-variable)
# The two 16 MB boards share a partition table. Keep the model readable even in the ROM loader.
if(figos_board STREQUAL "crowpanel-1.28" OR figos_board STREQUAL "m5stack-stopwatch")
  set_property(SOURCE core/hwinfo.c APPEND PROPERTY COMPILE_DEFINITIONS "FIG_BOARD_ID=\"${figos_board}\"")
  target_link_libraries(${COMPONENT_LIB} INTERFACE "-u figos_board_tag")
endif()
