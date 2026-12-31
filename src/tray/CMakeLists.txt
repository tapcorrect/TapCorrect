add_executable(PredictiveInputTray WIN32
    main.cpp
    osd.h
    settings_window.h
    settings_window.cpp
    color_picker.h
    window_colors.h
    color_picker.cpp
    tray_commands.h
    tray_text.h
    osd.cpp
    open_apps.h
    open_apps.cpp
    stale_apps.h
    stale_apps.cpp
    tray_icon.h
    tray_icon.cpp
    entry_watch.h
    updater.h
    updater.cpp
    last_check.h
    last_check.cpp
    star_hint_store.h
    star_hint_store.cpp
    support_icons.h
    support_icons.cpp
    ../common/star_hint.h
    update_task.h
    update_task.cpp
    installer_file.h
    installer_file.cpp
    resource.rc
    ../common/product.h
    ../common/language_state.h
    ../common/language_state.cpp
    ../common/shortcuts.h
    ../common/shortcuts.cpp
    ../common/app_exclusions.h
    ../common/app_exclusions.cpp
    ../common/learned_words_file.h
    ../common/learned_words_file.cpp
    ../common/diagnostics.h
    ../common/diagnostics.cpp
    ../common/background_writer.h
    ../common/background_writer.cpp
    ../common/process_security.h
    ../common/process_security.cpp
    ../common/highlight_colors.h
    ../common/update_key.h
    ../common/update_manifest.h
    ../common/update_manifest.cpp
    ../common/update_crypto.h
    ../common/update_crypto_windows.cpp
)

# The installer's version, from scripts\package.ps1. Empty in a dev build,
# which then never updates itself.
set(PI_VERSION "" CACHE STRING "Version of this build")
target_compile_definitions(PredictiveInputTray PRIVATE PI_VERSION="${PI_VERSION}")

target_include_directories(PredictiveInputTray PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../common
)

target_link_libraries(PredictiveInputTray PRIVATE
    PredictiveInputPrediction
    PredictiveInputBarGeometry
    ole32
    user32
    shell32
    advapi32
    gdi32
    shcore
    imm32
    version
    dwmapi
    psapi
    gdiplus
    winhttp
    bcrypt
    netapi32
    comctl32
    taskschd
    oleaut32
)
