add_executable(tsf_diag main.cpp)
target_link_libraries(tsf_diag PRIVATE ole32 oleaut32 uuid)

add_executable(dbgmon dbgmon.cpp)

add_executable(symresolve symresolve.cpp)
target_link_libraries(symresolve PRIVATE dbghelp)

# The suggestion bar in a few states as one PNG, to look at it without typing.
add_executable(bar_shot bar_shot.cpp ../ui/candidate_window.h ../ui/candidate_window.cpp ../ui/spoken_word.h ../ui/spoken_word.cpp)
target_link_libraries(bar_shot PRIVATE PredictiveInputBarGeometry gdiplus shcore)

add_executable(predictor_bench predictor_bench.cpp)
target_link_libraries(predictor_bench PRIVATE PredictiveInputPrediction)

# Writes resources/icons/PredictiveInput.ico from the tray's own icon
# drawing (src/tray/tray_icon.cpp) - rerun when the design changes.
add_executable(icon_gen icon_gen.cpp ../tray/tray_icon.h ../tray/tray_icon.cpp)
target_link_libraries(icon_gen PRIVATE gdiplus ole32)
