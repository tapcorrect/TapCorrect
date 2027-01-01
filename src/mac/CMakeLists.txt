# The Mac: an input method (InputMethodKit) on the shared typing logic
# (src/typing), and the app with its settings window and set-up (app/). The
# app carries the input method inside and puts it in its place.
enable_language(OBJCXX)
# CMake tells only the C++ compiler the oldest macOS.
# (One processor at a time: packaging/mac/build_app.sh joins the two.)
if(CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_Swift_COMPILER_TARGET ${CMAKE_OSX_ARCHITECTURES}-apple-macosx${CMAKE_OSX_DEPLOYMENT_TARGET})
else()
    set(CMAKE_Swift_COMPILER_TARGET ${CMAKE_SYSTEM_PROCESSOR}-apple-macosx${CMAKE_OSX_DEPLOYMENT_TARGET})
endif()
enable_language(Swift)
set(CMAKE_OBJCXX_STANDARD 23)
set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)

# What both read and write. The files with the settings and the excluded
# apps are as on Linux.
add_library(TapCorrectMacFiles STATIC
    mac_session.h mac_session.mm
    excluded_defaults.cpp
    ../linux/linux_settings.h ../linux/linux_settings.cpp
    ../linux/excluded_apps.h ../linux/excluded_apps.cpp
    ../linux/star_hint_file.h ../linux/star_hint_file.cpp
    ../common/update_manifest.h ../common/update_manifest.cpp
    ../common/update_crypto.h update_crypto.mm
    installed_app.h installed_app.mm
    mac_updater.h mac_updater.mm)
target_include_directories(TapCorrectMacFiles PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ../linux)
target_compile_options(TapCorrectMacFiles PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
target_link_libraries(TapCorrectMacFiles PUBLIC PredictiveInputTyping PredictiveInputBarGeometry
    "-framework Cocoa" "-framework Carbon" "-framework Security")
# For the tests: a folder that holds update-mac.txt and its .zip, and the
# throwaway key they are signed with (update_test_key.h).
set(TC_TEST_UPDATES "" CACHE STRING "")
if(TC_TEST_UPDATES)
    target_compile_definitions(TapCorrectMacFiles PRIVATE TC_TEST_UPDATES="${TC_TEST_UPDATES}")
    target_include_directories(TapCorrectMacFiles PRIVATE ${TC_TEST_UPDATES})
endif()
# "1", without a dot, is a build that never updates itself.
set(PI_VERSION "" CACHE STRING "Version of this build")
if(PI_VERSION)
    set(MACOSX_BUNDLE_BUNDLE_VERSION ${PI_VERSION})
else()
    set(MACOSX_BUNDLE_BUNDLE_VERSION 1)
endif()

add_executable(TapCorrectMac MACOSX_BUNDLE
    main.mm
    input_controller.h input_controller.mm
    bar_window.h bar_window.mm
    mac_host.h mac_host.mm
    mac_keyboard.h mac_keyboard.mm
    mac_removal.h mac_removal.mm)
target_compile_options(TapCorrectMac PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
target_link_libraries(TapCorrectMac PRIVATE TapCorrectMacFiles "-framework InputMethodKit")
set_target_properties(TapCorrectMac PROPERTIES
    OUTPUT_NAME TapCorrect
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/Info.plist)

# The word lists inside the bundle, then the signature over all of it: a
# local one ("-"), enough for the machine that built it.
add_custom_command(TARGET TapCorrectMac POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/resources/dictionaries
        $<TARGET_BUNDLE_CONTENT_DIR:TapCorrectMac>/Resources/dictionaries
    COMMAND ${CMAKE_COMMAND} -E copy
        ${CMAKE_SOURCE_DIR}/resources/icons/TapCorrect.icns
        ${CMAKE_SOURCE_DIR}/resources/icons/TapCorrectMenu.pdf
        $<TARGET_BUNDLE_CONTENT_DIR:TapCorrectMac>/Resources
    COMMAND codesign --force --sign - $<TARGET_BUNDLE_DIR:TapCorrectMac>
    VERBATIM)

# The app. Its Swift code sees the settings through settings_store.h.
add_library(TapCorrectMacStore STATIC
    app/settings_store.h app/settings_store.mm
    app/input_source.h app/input_source.mm
    app/updates.h app/updates.mm)
target_include_directories(TapCorrectMacStore PUBLIC app)
target_compile_options(TapCorrectMacStore PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
target_link_libraries(TapCorrectMacStore PUBLIC TapCorrectMacFiles)

add_executable(TapCorrectMacApp MACOSX_BUNDLE
    app/TapCorrectApp.swift
    app/SettingsModel.swift
    app/SettingsView.swift
    app/Pages.swift
    app/AppearancePage.swift
    app/SetupView.swift)
target_compile_options(TapCorrectMacApp PRIVATE
    "SHELL:-import-objc-header ${CMAKE_CURRENT_SOURCE_DIR}/app/bridging.h" -parse-as-library)
target_link_libraries(TapCorrectMacApp PRIVATE TapCorrectMacStore "-framework SwiftUI" c++)
set_target_properties(TapCorrectMacApp PROPERTIES
    OUTPUT_NAME TapCorrect
    # Beside the input method, which has the same name.
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/app
    RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/bin/app
    RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/bin/app
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/app/Info.plist)
add_dependencies(TapCorrectMacApp TapCorrectMac)
add_custom_command(TARGET TapCorrectMacApp POST_BUILD
    # The Swift compiler's list of sources, which can't be signed.
    COMMAND ${CMAKE_COMMAND} -E rm -f $<TARGET_FILE:TapCorrectMacApp>.d
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_BUNDLE_CONTENT_DIR:TapCorrectMacApp>/Resources
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/resources/icons/TapCorrect.icns
        $<TARGET_BUNDLE_CONTENT_DIR:TapCorrectMacApp>/Resources/TapCorrect.icns
    COMMAND ditto $<TARGET_BUNDLE_DIR:TapCorrectMac>
        "$<TARGET_BUNDLE_CONTENT_DIR:TapCorrectMacApp>/Library/Input Methods/TapCorrect.app"
    COMMAND codesign --force --sign - $<TARGET_BUNDLE_DIR:TapCorrectMacApp>
    VERBATIM)
