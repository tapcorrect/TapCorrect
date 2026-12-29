// Draws the suggestion bar in a few states and saves them as one PNG, to
// look at the bar without typing: bar_shot.exe <out.png>
// The bar shows for a moment in the bottom right corner of the main
// monitor (it never takes the focus), is captured, and hidden again.
#include "../common/highlight_colors.h"
#include "../ui/candidate_window.h"

#include <windows.h>
#include <algorithm>
#include <objidl.h>
#include <gdiplus.h>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace
{
    struct State
    {
        const wchar_t *left;
        const wchar_t *middle;
        const wchar_t *right;
        bool active;
        bool dark;
        bool compact;
        BYTE opacity;
        int preset;
        bool strong;
    };

    void Pump()
    {
        for (int i = 0; i < 10; ++i)
        {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            Sleep(30);
        }
    }

    // This thread's bar only: apps with the text service have their own
    // windows of the same class.
    HWND FindBar()
    {
        HWND found = nullptr;
        EnumThreadWindows(GetCurrentThreadId(), [](HWND hwnd, LPARAM param) -> BOOL {
            wchar_t name[64] = {};
            GetClassNameW(hwnd, name, 64);
            if (wcscmp(name, L"PredictiveInputCandidateWindow") != 0 || !IsWindowVisible(hwnd))
                return TRUE;
            *reinterpret_cast<HWND *>(param) = hwnd;
            return FALSE;
        }, reinterpret_cast<LPARAM>(&found));
        return found;
    }

    std::unique_ptr<Gdiplus::Bitmap> Capture(HWND hwnd)
    {
        RECT rect{};
        GetWindowRect(hwnd, &rect);
        int width = rect.right - rect.left;
        int height = rect.bottom - rect.top;
        HDC screen = GetDC(nullptr);
        HDC memory = CreateCompatibleDC(screen);
        HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
        HGDIOBJ old = SelectObject(memory, bitmap);
        BitBlt(memory, 0, 0, width, height, screen, rect.left, rect.top, SRCCOPY | CAPTUREBLT);
        SelectObject(memory, old);
        auto result = std::unique_ptr<Gdiplus::Bitmap>(Gdiplus::Bitmap::FromHBITMAP(bitmap, nullptr));
        DeleteObject(bitmap);
        DeleteDC(memory);
        ReleaseDC(nullptr, screen);
        return result;
    }

    bool PngEncoder(CLSID *clsid)
    {
        UINT count = 0, size = 0;
        Gdiplus::GetImageEncodersSize(&count, &size);
        std::vector<BYTE> buffer(size);
        auto *codecs = reinterpret_cast<Gdiplus::ImageCodecInfo *>(buffer.data());
        Gdiplus::GetImageEncoders(count, size, codecs);
        for (UINT i = 0; i < count; ++i)
        {
            if (wcscmp(codecs[i].MimeType, L"image/png") == 0)
            {
                *clsid = codecs[i].Clsid;
                return true;
            }
        }
        return false;
    }
}

int wmain(int argc, wchar_t **argv)
{
    if (argc < 2)
    {
        fwprintf(stderr, L"usage: bar_shot <out.png>\n");
        return 2;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token = 0;
    Gdiplus::GdiplusStartup(&token, &input, nullptr);

    const State states[] = {
        // Light theme (comfortable): active 2-slot, active 3-slot, inactive, strong blue.
        { L"\"hallo\"", L"Hallo", L"", true, false, false, 255, 0, false },
        { L"\"hall\"", L"Hall", L"Hallo", true, false, false, 255, 0, false },
        { L"\"hal\"", L"halt", L"Hallo", false, false, false, 255, 0, false },
        { L"\"teh\"", L"The", L"Tehran", true, false, false, 255, 1, true },
        // Dark theme (comfortable & compact): neutral, strong blue, strong yellow (dark text), 80% opacity.
        { L"\"teh\"", L"the", L"they", true, true, false, 255, 0, false },
        { L"\"teh\"", L"the", L"they", true, true, true, 255, 1, true },
        { L"\"recieve\"", L"receive", L"", true, true, true, 255, 3, true },
        { L"\"definately\"", L"definitely", L"defiantly", true, true, true, 204, 1, false },
    };

    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    RECT caret{ work.right - 220, work.bottom - 24, work.right - 219, work.bottom - 6 };

    std::vector<std::unique_ptr<Gdiplus::Bitmap>> shots;
    {
        CandidateWindow bar;
        for (const State &state : states)
        {
            HighlightColors::Colors colors = HighlightColors::ResolveForTheme(state.preset, state.strong, state.dark);
            bar.SetAppearance(state.dark, state.compact, state.opacity);
            bar.SetCandidates(state.left, state.middle, state.right, state.active);
            bar.SetActiveColors(colors.fill, colors.text);
            bar.ShowAt(caret);
            Pump();
            HWND hwnd = FindBar();
            if (hwnd != nullptr)
                shots.push_back(Capture(hwnd));
        }
        bar.Hide();
        Pump();
    }

    int width = 0, height = 16;
    const int gap = 10;
    for (auto &shot : shots)
    {
        width = (std::max)(width, static_cast<int>(shot->GetWidth()));
        height += static_cast<int>(shot->GetHeight()) + gap;
    }
    bool saved = false;
    if (!shots.empty())
    {
        const int pad = 16;
        Gdiplus::Bitmap sheet(width + pad * 2, height + pad, PixelFormat32bppARGB);
        Gdiplus::Graphics graphics(&sheet);
        graphics.Clear(Gdiplus::Color(255, 120, 124, 134));
        int y = pad;
        for (auto &shot : shots)
        {
            graphics.DrawImage(shot.get(), pad, y, shot->GetWidth(), shot->GetHeight());
            y += static_cast<int>(shot->GetHeight()) + gap;
        }
        CLSID png{};
        saved = PngEncoder(&png) && sheet.Save(argv[1], &png, nullptr) == Gdiplus::Ok;
    }
    shots.clear();
    Gdiplus::GdiplusShutdown(token);
    wprintf(saved ? L"saved %s\n" : L"couldn't save %s\n", argv[1]);
    return saved ? 0 : 1;
}
