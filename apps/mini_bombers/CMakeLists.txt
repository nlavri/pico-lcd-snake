add_library(mini_bombers_app STATIC
    mini_bombers_app.c
    mini_bombers_game.c
    arena.c
)
target_compile_definitions(mini_bombers_app PRIVATE APP_COOP_QUICK_PIN=$<BOOL:${APP_COOP_QUICK_PIN}>)

# Keep debug symbols and assertions, but optimize the per-tile drawing loops.
set_source_files_properties(mini_bombers_app.c PROPERTIES COMPILE_OPTIONS "$<$<CONFIG:Debug>:-O3>")

target_include_directories(mini_bombers_app
    PUBLIC
        ${CMAKE_CURRENT_LIST_DIR}
)

target_link_libraries(mini_bombers_app
    PUBLIC
        app_framework
        app_ui
)
