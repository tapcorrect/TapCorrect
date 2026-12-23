add_library(PredictiveInputTyping STATIC
    typing_session.h
    typing_session.cpp
    key_handler.h
    key_handler.cpp
    pending_text.h
    pending_text.cpp
)

target_include_directories(PredictiveInputTyping PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(PredictiveInputTyping PUBLIC PredictiveInputPrediction)
