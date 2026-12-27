#pragma once

#include <windows.h>
#include <string>

// A brief on-screen confirmation for the global shortcuts ("German",
// "Autocorrect off", ...), shown bottom-center on the monitor the user is
// working on, like Windows' own volume/brightness flyouts. Never takes
// focus, ignores the mouse (click-through), and hides itself after about a
// second (a sentence stays longer); showing it again while visible just replaces the text and
// restarts the timer.
class Osd
{
public:
    Osd() = default;
    ~Osd();
    Osd(const Osd &) = delete;
    Osd &operator=(const Osd &) = delete;

    void Show(const std::wstring &text, UINT milliseconds = 1300);

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    void EnsureWindow();
    void Paint(HDC hdc);

    HWND _hwnd = nullptr;
    HFONT _font = nullptr;
    UINT _fontDpi = 0;
    UINT _dpi = 96;
    std::wstring _text;
};
