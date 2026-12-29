add_executable(pico-apps
    main.c
    system/render_service.c
    system/app_registry.c
)

set(optional_app_libraries)
if(APP_ENABLE_PLATFORMER)
    list(APPEND optional_app_libraries platformer_demo_app)
endif()
if(APP_ENABLE_MINI_BOMBERS)
    list(APPEND optional_app_libraries mini_bombers_app)
endif()
if(APP_ENABLE_SSH)
    list(APPEND optional_app_libraries ssh_app ssh_service)
endif()

pico_set_program_name(pico-apps "pico-apps")
pico_set_program_version(pico-apps "0.1")

pico_enable_stdio_uart(pico-apps 0)
pico_enable_stdio_usb(pico-apps 1)

target_link_libraries(pico-apps
    PRIVATE
        pico_stdlib
        FreeRTOS-Kernel-Heap4
        app_platform
        app_framework
        app_ui
        calculator_app
        launcher_app
        network_service
        settings_app
        snake_app
        temperature_app
        weather_app
        ${optional_app_libraries}
)

pico_add_extra_outputs(pico-apps)
