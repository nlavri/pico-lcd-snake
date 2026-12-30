add_library(mini_bombers_app STATIC
    mini_bombers_app.c
    mine_menu.c
    mini_bombers_game.c
    arena.c
)
target_compile_definitions(mini_bombers_app PRIVATE APP_COOP_QUICK_PIN=$<BOOL:${APP_COOP_QUICK_PIN}>)

# Keep debug symbols and assertions, but optimize the per-tile drawing loops.
set_source_files_properties(mini_bombers_app.c mini_bombers_game.c PROPERTIES COMPILE_OPTIONS "$<$<CONFIG:Debug>:-O3>")

# The RP2040 Waveshare build has room for the hot ISO loop in SRAM.
# Keep the USB, radio and renderer from evicting each other's flash code.
if(PICO_BOARD STREQUAL "pico_w" AND APP_HARDWARE STREQUAL "waveshare_pico_lcd_1_14")
    target_compile_definitions(mini_bombers_app PRIVATE MINI_BOMBERS_POCKET=1)
endif()

target_include_directories(mini_bombers_app
    PUBLIC
        ${CMAKE_CURRENT_LIST_DIR}
)

target_link_libraries(mini_bombers_app
    PUBLIC
        app_framework
        app_ui
)
