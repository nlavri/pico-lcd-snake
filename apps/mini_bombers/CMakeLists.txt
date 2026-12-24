add_library(mini_bombers_app STATIC
    mini_bombers_app.c
    mini_bombers_game.c
    arena.c
)

target_include_directories(mini_bombers_app
    PUBLIC
        ${CMAKE_CURRENT_LIST_DIR}
)

target_link_libraries(mini_bombers_app
    PUBLIC
        app_framework
        app_ui
)
