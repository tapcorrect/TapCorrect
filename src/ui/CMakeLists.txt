# The bar's look and geometry, shared by every system that draws the bar
# itself. The Windows bar window (candidate_window.cpp) is built by the
# targets that use it (src/tip, src/test_app).
add_library(PredictiveInputBarGeometry STATIC bar_geometry.h bar_geometry.cpp highlight_palette.h bar_look.h)
target_include_directories(PredictiveInputBarGeometry PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
