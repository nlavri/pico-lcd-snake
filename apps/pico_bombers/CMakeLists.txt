add_library(pico_bombers_app STATIC
    pico_bombers_app.c
    mine_menu.c
    pico_bombers_game.c
    arena.c
)

# Keep debug symbols and assertions, but optimize the per-tile drawing loops.
set_source_files_properties(pico_bombers_app.c pico_bombers_game.c PROPERTIES COMPILE_OPTIONS "$<$<CONFIG:Debug>:-O3>")

# The RP2040 Waveshare build has room for the hot ISO loop in SRAM.
# Keep the USB, radio and renderer from evicting each other's flash code.
if(PICO_BOARD STREQUAL "pico_w" AND APP_HARDWARE STREQUAL "waveshare_pico_lcd_1_14")
    target_compile_definitions(pico_bombers_app PRIVATE PICO_BOMBERS_POCKET=1)
endif()

target_include_directories(pico_bombers_app
    PUBLIC
        ${CMAKE_CURRENT_LIST_DIR}
)

target_link_libraries(pico_bombers_app
    PUBLIC
        app_framework
        app_ui
)
