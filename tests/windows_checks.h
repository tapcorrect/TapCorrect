#pragma once

// The checks of the Windows helpers (windows_checks.cpp), run after the
// engine's own; Windows builds only.
void RunWindowsChecks();

// prediction_tests --char-classes: the engine's character table
// (src/prediction/char_classes.h) against the C runtime, every UTF-16 code
// unit. 0 when they agree.
int CompareCharClasses();
