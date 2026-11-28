// Writes the tray app's .exe icon (resources/icons/PredictiveInput.ico)
// from the same drawing code the tray uses at runtime
// (src/tray/tray_icon.cpp), plus a magnified preview sheet for checking
// the pixels. Rerun only when the design changes:
//   icon_gen.exe resources\icons\PredictiveInput.ico preview.png
#include "../tray/tray_icon.h"

#include <cstdio>
#include <fstream>
#include <vector>

using namespace Gdiplus;

namespace
{
    bool PngEncoder(CLSID *clsid)
    {
        UINT count = 0, bytes = 0;
        GetImageEncodersSize(&count, &bytes);
        std::vector<BYTE> buffer(bytes);
        auto *encoders = reinterpret_cast<ImageCodecInfo *>(buffer.data());
        GetImageEncoders(count, bytes, encoders);
        for (UINT i = 0; i < count; ++i)
        {
            if (wcscmp(encoders[i].MimeType, L"image/png") == 0)
            {
                *clsid = encoders[i].Clsid;
                return true;
            }
        }
        return false;
    }

    std::vector<BYTE> ToPng(Bitmap &bitmap, const CLSID &png)
    {
        std::vector<BYTE> result;
        IStream *stream = nullptr;
        if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)))
            return result;
        if (bitmap.Save(stream, &png, nullptr) == Ok)
        {
            STATSTG stat{};
            stream->Stat(&stat, STATFLAG_NONAME);
            result.resize(static_cast<size_t>(stat.cbSize.QuadPart));
            LARGE_INTEGER zero{};
            stream->Seek(zero, STREAM_SEEK_SET, nullptr);
            ULONG read = 0;
            stream->Read(result.data(), static_cast<ULONG>(result.size()), &read);
        }
        stream->Release();
        return result;
    }

    void Put16(std::vector<BYTE> &out, WORD value)
    {
        out.push_back(static_cast<BYTE>(value & 0xFF));
        out.push_back(static_cast<BYTE>(value >> 8));
    }

    void Put32(std::vector<BYTE> &out, DWORD value)
    {
        for (int i = 0; i < 4; ++i)
            out.push_back(static_cast<BYTE>((value >> (8 * i)) & 0xFF));
    }

    // An .ico with one PNG-compressed image per size (supported since
    // Windows Vista, at every size).
    bool WriteIco(const wchar_t *path, const CLSID &png)
    {
        const int sizes[] = { 16, 20, 24, 32, 40, 48, 64, 256 };
        const size_t count = sizeof(sizes) / sizeof(sizes[0]);
        std::vector<std::vector<BYTE>> images;
        for (int size : sizes)
        {
            Bitmap *bitmap = TrayIcon::Render(size, TrayIcon::Style::Tile, true);
            images.push_back(ToPng(*bitmap, png));
            delete bitmap;
        }

        std::vector<BYTE> out;
        Put16(out, 0);
        Put16(out, 1); // icon
        Put16(out, static_cast<WORD>(count));
        DWORD offset = static_cast<DWORD>(6 + 16 * count);
        for (size_t i = 0; i < count; ++i)
        {
            out.push_back(static_cast<BYTE>(sizes[i] >= 256 ? 0 : sizes[i]));
            out.push_back(static_cast<BYTE>(sizes[i] >= 256 ? 0 : sizes[i]));
            out.push_back(0); // no palette
            out.push_back(0);
            Put16(out, 1);    // planes
            Put16(out, 32);   // bits per pixel
            Put32(out, static_cast<DWORD>(images[i].size()));
            Put32(out, offset);
            offset += static_cast<DWORD>(images[i].size());
        }
        for (const auto &image : images)
            out.insert(out.end(), image.begin(), image.end());

        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char *>(out.data()), static_cast<std::streamsize>(out.size()));
        return file.good();
    }

    // Every style, on and off, at the tray sizes, magnified 8x with hard
    // pixel edges - plus the real sizes at the end of each row.
    bool WritePreview(const wchar_t *path, const CLSID &png)
    {
        const int sizes[] = { 16, 20, 24, 32 };
        const int zoom = 8, margin = 16;
        struct Row { TrayIcon::Style style; bool enabled; Color background; };
        const Row rows[] = {
            { TrayIcon::Style::DarkTaskbar, true, Color(255, 31, 31, 31) },
            { TrayIcon::Style::DarkTaskbar, false, Color(255, 31, 31, 31) },
            { TrayIcon::Style::LightTaskbar, true, Color(255, 238, 238, 238) },
            { TrayIcon::Style::LightTaskbar, false, Color(255, 238, 238, 238) },
            { TrayIcon::Style::Tile, true, Color(255, 200, 200, 200) },
        };
        int width = margin;
        for (int size : sizes)
            width += size * zoom + margin;
        width += 120;
        const int rowHeight = 32 * zoom + margin;
        const int height = margin + rowHeight * static_cast<int>(sizeof(rows) / sizeof(rows[0]));

        Bitmap sheet(width, height, PixelFormat32bppARGB);
        Graphics g(&sheet);
        g.Clear(Color(255, 128, 128, 128));
        g.SetInterpolationMode(InterpolationModeNearestNeighbor);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);

        int y = margin;
        for (const Row &row : rows)
        {
            SolidBrush background(row.background);
            g.FillRectangle(&background, 0, y - margin / 2, width, rowHeight);
            int x = margin;
            for (int size : sizes)
            {
                Bitmap *icon = TrayIcon::Render(size, row.style, row.enabled);
                g.DrawImage(icon, Rect(x, y, size * zoom, size * zoom), 0, 0, size, size, UnitPixel);
                delete icon;
                x += size * zoom + margin;
            }
            for (int size : sizes)
            {
                Bitmap *icon = TrayIcon::Render(size, row.style, row.enabled);
                g.DrawImage(icon, Rect(x, y, size, size), 0, 0, size, size, UnitPixel);
                delete icon;
                x += size + 4;
            }
            y += rowHeight;
        }

        // The tray's real path: TrayIcon::Create's HICON drawn by GDI, on
        // the dark taskbar color - catches a lost alpha channel (a black
        // or white box) that the rows above can't show.
        {
            HDC hdc = g.GetHDC();
            HBRUSH dark = CreateSolidBrush(RGB(31, 31, 31));
            RECT strip{ width - 116, margin, width - 4, margin + 40 };
            FillRect(hdc, &strip, dark);
            DeleteObject(dark);
            int x = width - 112;
            for (int size : sizes)
            {
                HICON icon = TrayIcon::Create(size, TrayIcon::Style::DarkTaskbar, true);
                DrawIconEx(hdc, x, margin + 4, icon, size, size, 0, nullptr, DI_NORMAL);
                DestroyIcon(icon);
                x += size + 2;
            }
            g.ReleaseHDC(hdc);
        }
        return sheet.Save(path, &png, nullptr) == Ok;
    }
}

int wmain(int argc, wchar_t **argv)
{
    if (argc != 3)
    {
        wprintf(L"usage: icon_gen.exe <output.ico> <preview.png>\n");
        return 2;
    }

    GdiplusStartupInput input;
    ULONG_PTR token = 0;
    GdiplusStartup(&token, &input, nullptr);

    CLSID png{};
    int result = 1;
    if (PngEncoder(&png) && WriteIco(argv[1], png) && WritePreview(argv[2], png))
    {
        wprintf(L"wrote %s and %s\n", argv[1], argv[2]);
        result = 0;
    }
    else
    {
        wprintf(L"failed\n");
    }

    GdiplusShutdown(token);
    return result;
}
