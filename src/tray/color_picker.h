#pragma once

#include "../ui/bar_look.h"

#include <windows.h>

#include <functional>
#include <optional>

// A small window to pick a color in, in the style of the settings window:
// a field for saturation and brightness, a strip for the hue, the color as
// a number, and a few quick picks. Every change is told at once, so the
// caller can show it. It closes by itself when another window is clicked;
// Esc takes the change back.
namespace ColorPicker
{
    struct Request
    {
        HWND owner = nullptr;
        RECT anchor{}; // in screen coordinates: opens below it, or above
        UINT dpi = 96;
        HFONT font = nullptr;
        HFONT smallFont = nullptr;
        const wchar_t *title = L"";
        Bar::Color color;
        // Offers the ready-made highlight colors too.
        bool forHighlight = false;
        // A button that picks no color of its own, its text and the color
        // it stands for. Without a text there is none.
        const wchar_t *automaticText = nullptr;
        Bar::Color automatic;
        std::function<void(std::optional<Bar::Color>)> changed;
        std::function<void(bool cancelled)> closed;
        bool offScreen = false; // for a picture: never in front, never closes by itself
    };
    void Open(HINSTANCE instance, const Request &request);
    void Close();
    HWND Window();
    // For the message loop: Tab, Enter and Esc inside the window.
    bool HandleDialogMessage(MSG *msg);
}
