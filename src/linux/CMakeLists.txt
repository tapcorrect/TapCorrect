# The Linux front end: an IBus input method engine on the shared typing
# logic (src/typing). Built when the IBus development files are there
# (libibus-1.0-dev, pkg-config).
find_package(PkgConfig)
if(PKG_CONFIG_FOUND)
    pkg_check_modules(IBUS IMPORTED_TARGET ibus-1.0)
    pkg_check_modules(XKBCOMMON IMPORTED_TARGET xkbcommon)
    pkg_check_modules(X11BAR IMPORTED_TARGET x11 xext xrandr cairo pangocairo)
    pkg_check_modules(SETTINGSAPP IMPORTED_TARGET gtk4>=4.12 libadwaita-1>=1.5 gio-unix-2.0)
endif()
if(NOT IBUS_FOUND)
    message(STATUS "IBus development files not found: the IBus engine is not built")
    return()
endif()

add_library(PredictiveInputLinux STATIC
    linux_settings.h linux_settings.cpp
    keyboard_rows.h keyboard_rows.cpp
    gnome_settings.h gnome_settings.cpp
    system_accent.h system_accent.cpp
    desktop_setup.h desktop_setup.cpp
    excluded_apps.h excluded_apps.cpp excluded_defaults.cpp
    focused_app.h focused_app.cpp
    spoken_word.h spoken_word.cpp
    star_hint_file.h star_hint_file.cpp
    x11_bar.h x11_bar.cpp)
target_include_directories(PredictiveInputLinux PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(PredictiveInputLinux PUBLIC PredictiveInputPrediction PredictiveInputBarGeometry PkgConfig::IBUS)
# The bar drawn by the engine on X11 desktops other than GNOME (libx11-dev,
# libxext-dev, libxrandr-dev, libcairo2-dev, libpango1.0-dev); without them
# the IBus panel draws the candidates there.
if(X11BAR_FOUND)
    target_compile_definitions(PredictiveInputLinux PRIVATE TC_HAVE_X11BAR)
    target_link_libraries(PredictiveInputLinux PUBLIC PkgConfig::X11BAR)
endif()
# The keyboard's rows from the layout's name (libxkbcommon-dev); without
# it they come from the language and the keys typed.
if(XKBCOMMON_FOUND)
    target_compile_definitions(PredictiveInputLinux PRIVATE TC_HAVE_XKBCOMMON)
    target_link_libraries(PredictiveInputLinux PUBLIC PkgConfig::XKBCOMMON)
endif()

add_executable(ibus-engine-tapcorrect ibus_engine.cpp)
target_link_libraries(ibus-engine-tapcorrect PRIVATE PredictiveInputTyping PredictiveInputLinux PkgConfig::IBUS)
add_dependencies(ibus-engine-tapcorrect CopyResources)

# The settings window (libgtk-4-dev, libadwaita-1-dev); without them the
# input source menu is the only place for settings.
if(SETTINGSAPP_FOUND)
    add_executable(tapcorrect-settings settings_app.cpp)
    target_link_libraries(tapcorrect-settings PRIVATE PredictiveInputLinux PkgConfig::SETTINGSAPP)
    add_dependencies(tapcorrect-settings CopyResources)
else()
    message(STATUS "GTK 4 or libadwaita development files not found: the settings window is not built")
endif()
