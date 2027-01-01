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
        BarLook::Design design;
        bool compact;
        BarLook::Opacity opacity;
        int preset;
        bool strong;
        bool mirrored = false;
        bool margin = false;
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
        // (CAPTUREBLT: a see-through bar is a layered window)
        BitBlt(memory, 0, 0, width, height, screen, rect.left, rect.top, CAPTUREBLT | SRCCOPY);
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
        // Classic: no third word, all three, nothing marked, a strong color.
        { L"\"hallo\"", L"Hallo", L"", true, BarLook::kLightDesign, false, { 100, 100 }, 0, false },
        { L"\"hall\"", L"Hall", L"Hallo", true, BarLook::kLightDesign, false, { 100, 100 }, 0, false },
        { L"\"hal\"", L"halt", L"Hallo", false, BarLook::kLightDesign, false, { 100, 100 }, 0, false },
        { L"\"teh\"", L"The", L"Tehran", true, BarLook::kLightDesign, false, { 100, 100 }, 1, true },
        { L"\"teh\"", L"The", L"Tehran", true, BarLook::kLightDesign, true, { 100, 100 }, 1, true },
        // The highlight with a margin.
        { L"\"teh\"", L"The", L"Tehran", true, BarLook::kLightDesign, false, { 100, 100 }, 1, true, false, true },
        { L"\"teh\"", L"The", L"Tehran", true, BarLook::kLightDesign, true, { 100, 100 }, 1, true, false, true },
        // Dark, normal and compact.
        { L"\"teh\"", L"the", L"they", true, BarLook::kDarkDesign, false, { 100, 100 }, 0, false },
        { L"\"teh\"", L"the", L"they", true, BarLook::kDarkDesign, true, { 100, 100 }, 1, true },
        // Solid and barely see-through: the same letters.
        { L"\"mach\"", L"machen", L"macht", false, BarLook::kLightDesign, false, { 100, 100 }, 0, false },
        { L"\"mach\"", L"machen", L"macht", false, BarLook::kLightDesign, false, { 98, 100 }, 0, false },
        // See-through: half, and only the words.
        { L"\"teh\"", L"the", L"they", true, BarLook::kDarkDesign, false, { 50, 100 }, 1, true },
        { L"\"teh\"", L"the", L"", true, BarLook::kLightDesign, false, { 50, 100 }, 1, true },
        { L"\"teh\"", L"the", L"they", true, BarLook::kDarkDesign, false, { 0, 100 }, 1, true },
        // The words see-through: on the solid bar, and both.
        { L"\"teh\"", L"the", L"they", true, BarLook::kDarkDesign, false, { 100, 50 }, 1, true },
        { L"\"teh\"", L"the", L"they", true, BarLook::kLightDesign, false, { 50, 50 }, 1, true },
        { L"\"teh\"", L"the", L"they", true, BarLook::kDarkDesign, false, { 0, 20 }, 1, true },
        // Hebrew and Arabic, from right to left.
        { L"\"\x05E9\x05DC\x05DF\x05DD\"", L"\x05E9\x05DC\x05D5\x05DD", L"\x05E9\x05DC\x05D5\x05DE\x05DA", true, BarLook::kLightDesign, false, { 100, 100 }, 1, true, true },
        { L"\"\x0634\x0643\x0624\x0627\"", L"\x0634\x0643\x0631\x0627", L"", true, BarLook::kDarkDesign, false, { 100, 100 }, 1, true, true },
        // The other designs.
        { L"\"teh\"", L"the", L"they", true, BarLook::kMidnight, false, { 100, 100 }, 0, false },
        { L"\"teh\"", L"the", L"they", true, BarLook::kForest, false, { 100, 100 }, 0, false },
        { L"\"teh\"", L"the", L"they", true, BarLook::kBerry, false, { 100, 100 }, 0, false },
        { L"\"teh\"", L"the", L"they", true, BarLook::kSand, false, { 100, 100 }, 0, false },
        { L"\"teh\"", L"the", L"they", true, BarLook::kLavender, false, { 100, 100 }, 0, false },
        { L"\"teh\"", L"the", L"they", true, BarLook::kContrast, false, { 100, 100 }, 0, false },
    };

    // Room for the widest bar right of the caret.
    RECT caret{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &caret, 0);
    OffsetRect(&caret, -240, -10);
    caret.left = caret.right - 1;
    caret.top = caret.bottom - 18;

    std::vector<std::unique_ptr<Gdiplus::Bitmap>> shots;
    {
        CandidateWindow bar;
        for (const State &state : states)
        {
            BarLook::Choice choice;
            choice.design = state.design;
            choice.highlight = state.preset;
            choice.strong = state.strong;
            bar.SetAppearance(HighlightColors::Resolve(choice), state.compact, state.opacity, state.margin);
            bar.SetCandidates(state.left, state.middle, state.right, state.active, state.mirrored);
            bar.ShowAt(caret);
            Pump();
            HWND hwnd = FindBar();
            if (hwnd != nullptr)
                shots.push_back(Capture(hwnd));
        }
        bar.Hide();
        Pump();
    }

    // One below the other, on a gray both light and dark bars stand out from.
    constexpr int kSpace = 14;
    SIZE sheetSize{ 0, kSpace };
    for (const auto &shot : shots)
    {
        sheetSize.cx = (std::max)(sheetSize.cx, static_cast<LONG>(shot->GetWidth()) + 2 * kSpace);
        sheetSize.cy += static_cast<LONG>(shot->GetHeight()) + kSpace;
    }
    bool saved = false;
    if (!shots.empty())
    {
        Gdiplus::Bitmap sheet(sheetSize.cx, sheetSize.cy, PixelFormat24bppRGB);
        Gdiplus::Graphics graphics(&sheet);
        graphics.Clear(Gdiplus::Color(128, 128, 136));
        int top = kSpace;
        for (const auto &shot : shots)
        {
            graphics.DrawImage(shot.get(), kSpace, top, shot->GetWidth(), shot->GetHeight());
            top += static_cast<int>(shot->GetHeight()) + kSpace;
        }
        CLSID png{};
        saved = PngEncoder(&png) && sheet.Save(argv[1], &png, nullptr) == Gdiplus::Ok;
    }
    shots.clear();
    Gdiplus::GdiplusShutdown(token);
    wprintf(saved ? L"saved %s\n" : L"couldn't save %s\n", argv[1]);
    return saved ? 0 : 1;
}
