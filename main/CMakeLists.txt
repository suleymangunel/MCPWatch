idf_component_register(
    SRCS main.c psram_task.c storage_path.c battery_log.c crash_report.c radio_guard.c mcpw_sign.c display.c settings.c clock.c ui.c ui_files.c power.cpp wifi_mgr.c ble.c
         storage.c file_server.c walkie.c ui_walkie.c ui_level.c level_math.c
         timekeeper.c alert.c audio_hw.c ui_time.c lv_mem_psram.c
         mic.c mcp_server.c ui_mcp.c ui_ask.c mcp_logo.c claude_logo.c openai_logo.c glass_bg565.c face_bg565.c face_bg_lit565.c glass_theme.c queue_client.c directives_face.c ui_charge.c plug_icon.c health_icon.c level_icon.c walkie_icon.c time_icon.c settings_icon.c files_icon.c tower_anim.c screenshot.c ui_sounds.c buddy.c cli_status.c battery_warn.c
    INCLUDE_DIRS .
    EMBED_FILES "fonts/TeXGyreAdventor-Bold.otf"
                       EMBED_TXTFILES www/index.html www/walkie.html)

# LVGL 9.5 + LV_ATTRIBUTE_FAST_MEM=IRAM_ATTR trips GCC's section-attribute check
# (kept from the Waveshare demo project)
idf_build_get_property(build_components BUILD_COMPONENTS)
if("lvgl__lvgl" IN_LIST build_components)
    idf_component_get_property(LVGL_LIB lvgl__lvgl COMPONENT_LIB)
    if(TARGET ${LVGL_LIB})
        target_compile_options(${LVGL_LIB} PRIVATE -Wno-error=attributes -Wno-error=cpp)
    endif()
endif()

# LV_CUSTOM_MALLOC_LINK: lvgl calls lv_malloc_core() implemented in main
idf_component_get_property(LVGL_LIB2 lvgl__lvgl COMPONENT_LIB)
target_link_libraries(${LVGL_LIB2} PUBLIC ${COMPONENT_LIB})
