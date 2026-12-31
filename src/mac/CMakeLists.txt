# The Mac front end: an input method (InputMethodKit) on the shared typing
# logic (src/typing). An experiment so far: no settings window, no installer.
enable_language(OBJCXX)
set(CMAKE_OBJCXX_STANDARD 23)
set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)

add_executable(TapCorrectMac MACOSX_BUNDLE
    main.mm
    input_controller.h input_controller.mm
    bar_window.h bar_window.mm
    mac_host.h mac_host.mm
    mac_keyboard.h mac_keyboard.mm
    excluded_defaults.cpp
    # The files with the settings and the excluded apps are as on Linux.
    ../linux/linux_settings.h ../linux/linux_settings.cpp
    ../linux/excluded_apps.h ../linux/excluded_apps.cpp)
target_include_directories(TapCorrectMac PRIVATE ../linux)
target_compile_options(TapCorrectMac PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
target_link_libraries(TapCorrectMac PRIVATE PredictiveInputTyping PredictiveInputBarGeometry
    "-framework Cocoa" "-framework Carbon" "-framework InputMethodKit")
set_target_properties(TapCorrectMac PROPERTIES
    OUTPUT_NAME TapCorrect
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/Info.plist)

# The word lists inside the bundle, then the signature over all of it: a
# local one ("-"), enough for the machine that built it.
add_custom_command(TARGET TapCorrectMac POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/resources/dictionaries
        $<TARGET_BUNDLE_CONTENT_DIR:TapCorrectMac>/Resources/dictionaries
    COMMAND codesign --force --sign - $<TARGET_BUNDLE_DIR:TapCorrectMac>
    VERBATIM)
