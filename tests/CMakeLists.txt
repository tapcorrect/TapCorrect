# Unit tests for src/prediction - see prediction_tests.cpp. Reads the word
# lists from bin\dictionaries and the cases straight from this directory,
# so editing suggestion_cases.txt needs no rebuild.
add_executable(prediction_tests prediction_tests.cpp test_support.cpp typing_checks.cpp bar_checks.cpp)
target_link_libraries(prediction_tests PRIVATE PredictiveInputTyping PredictiveInputBarGeometry)
# The checks of the Windows helpers (updates, installer file, shared
# memory, keys, the brake) only where they exist.
if(WIN32)
    target_sources(prediction_tests PRIVATE windows_checks.cpp update_checks.cpp ../src/common/update_manifest.cpp ../src/common/update_crypto_windows.cpp
        ../src/common/diagnostics.cpp ../src/common/background_writer.cpp ../src/common/language_state.cpp ../src/common/shortcuts.cpp ../src/common/app_exclusions.cpp
        ../src/common/logging.cpp ../src/tip/brake.cpp ../src/tray/installer_file.cpp ../src/tray/last_check.cpp ../src/tray/star_hint_store.cpp
        ../src/common/process_security.cpp ../src/ui/candidate_window.cpp ../src/ui/spoken_word.cpp)
    target_link_libraries(prediction_tests PRIVATE bcrypt shell32 shcore)
endif()
if(APPLE)
    enable_language(OBJCXX)
    target_sources(prediction_tests PRIVATE update_checks.cpp ../src/common/update_manifest.cpp ../src/mac/update_crypto.mm)
    target_link_libraries(prediction_tests PRIVATE "-framework Foundation" "-framework Security")
endif()
target_compile_definitions(prediction_tests PRIVATE PI_TESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/")
add_dependencies(prediction_tests CopyResources)

if(APPLE)
    enable_language(OBJCXX)
    set(CMAKE_OBJCXX_STANDARD 23)
    add_executable(mac_settings_tests mac_settings_tests.mm)
    target_compile_options(mac_settings_tests PRIVATE -fobjc-arc)
    target_link_libraries(mac_settings_tests PRIVATE TapCorrectMacStore)
endif()
