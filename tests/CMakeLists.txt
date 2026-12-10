# Unit tests for src/prediction - see prediction_tests.cpp. Reads the word
# lists from bin\dictionaries and the cases straight from this directory,
# so editing suggestion_cases.txt needs no rebuild.
add_executable(prediction_tests prediction_tests.cpp ../src/common/update_manifest.cpp
    ../src/common/diagnostics.cpp ../src/common/background_writer.cpp ../src/common/language_state.cpp ../src/common/shortcuts.cpp ../src/common/app_exclusions.cpp
    ../src/common/logging.cpp ../src/tip/brake.cpp ../src/tray/installer_file.cpp
    ../src/common/process_security.cpp)
target_link_libraries(prediction_tests PRIVATE PredictiveInputPrediction bcrypt shell32)
target_compile_definitions(prediction_tests PRIVATE PI_TESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/")
add_dependencies(prediction_tests CopyResources)
