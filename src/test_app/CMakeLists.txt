add_executable(tsf_diag main.cpp)
target_link_libraries(tsf_diag PRIVATE ole32 oleaut32 uuid)

add_executable(dbgmon dbgmon.cpp)

add_executable(symresolve symresolve.cpp)
target_link_libraries(symresolve PRIVATE dbghelp)

add_executable(predictor_bench predictor_bench.cpp)
target_link_libraries(predictor_bench PRIVATE PredictiveInputPrediction)

# Writes resources/icons/PredictiveInput.ico from the tray's own icon
# drawing (src/tray/tray_icon.cpp) - rerun when the design changes.
add_executable(icon_gen icon_gen.cpp ../tray/tray_icon.h ../tray/tray_icon.cpp)
target_link_libraries(icon_gen PRIVATE gdiplus ole32)
