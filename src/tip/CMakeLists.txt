# The text service itself. The installer names the file after the version;
# the loader (src/loader) is what Windows loads.
add_library(PredictiveInputText SHARED
    dllmain.cpp
    dllmain.h
    text_service.cpp
    text_service.h
    edit_session.cpp
    edit_session.h
    brake.cpp
    brake.h
    guids.h
    PredictiveInputText.def
    ../common/module_contract.h
    ../common/module_version.h
    ../common/product.h
    ../common/logging.h
    ../common/logging.cpp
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
    ../ui/candidate_window.h
    ../ui/candidate_window.cpp
    ../ui/spoken_word.h
    ../ui/spoken_word.cpp
)

# The installer's version, for the diagnostics file (common/diagnostics.h);
# empty in a dev build. Declared by src/tray/CMakeLists.txt.
if(PI_VERSION)
    target_compile_definitions(PredictiveInputText PRIVATE PI_VERSION="${PI_VERSION}")
endif()

target_include_directories(PredictiveInputText PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../common
    ${CMAKE_CURRENT_SOURCE_DIR}/../ui
)

target_link_libraries(PredictiveInputText PRIVATE
    PredictiveInputBarGeometry
    PredictiveInputTyping
    ole32
    oleaut32
    uuid
    advapi32
    user32
    gdi32
    comctl32
    shcore
    shell32
)

set_target_properties(PredictiveInputText PROPERTIES
    OUTPUT_NAME "PredictiveInputText"
)
