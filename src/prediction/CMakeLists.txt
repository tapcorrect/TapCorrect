add_library(PredictiveInputPrediction STATIC
    candidate.h
    utf8.h
    utf8.cpp
    dictionary.h
    dictionary.cpp
    contraction_map.h
    contraction_map.cpp
    predictor.h
    predictor.cpp
    keyboard_layout.h
    keyboard_layout.cpp
    learned_words.h
    learned_words.cpp
    text_shortcuts.h
    text_shortcuts.cpp
    word_counts.h
    word_counts.cpp
    language_detector.h
    language_detector.cpp
    autocorrect.h
    autocorrect.cpp
    suggestion_engine.h
    suggestion_engine.cpp
)

target_include_directories(PredictiveInputPrediction PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
