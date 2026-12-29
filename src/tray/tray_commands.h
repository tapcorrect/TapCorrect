#pragma once

#include <windows.h>

// The tray window's commands (WM_COMMAND), shared by its menu and the
// settings window, which sends the same ones so both act alike.
namespace TrayCommands
{
    constexpr UINT kMenuIdAutoStart = 1003;
    constexpr UINT kMenuIdExit = 1004;
    constexpr UINT kMenuIdEnabled = 1005;
    constexpr UINT kMenuIdShowPopup = 1006;
    constexpr UINT kMenuIdForgetAll = 1007;
    constexpr UINT kMenuIdCheckForUpdates = 1009;
    // The local diagnostics file (common/diagnostics.h).
    constexpr UINT kMenuIdDiagnostics = 1010;
    constexpr UINT kMenuIdDiagnosticsOpen = 1011;
    constexpr UINT kMenuIdDiagnosticsFolder = 1012;
    constexpr UINT kMenuIdDiagnosticsClear = 1013;
    constexpr UINT kMenuIdUpdateNow = 1014;
    constexpr UINT kMenuIdGuide = 1015;
    constexpr UINT kMenuIdAutoDetect = 1016;
    constexpr UINT kMenuIdSettings = 1017;
    // Words of Hindi in Latin letters left as typed (settings window only).
    constexpr UINT kMenuIdHinglish = 1060;
    // The app last in the foreground: excluded, or included again.
    constexpr UINT kMenuIdLastApp = 1018;
    // The hint to star the project (common/star_hint.h): its page on
    // GitHub, or not interested. Either way it doesn't come again.
    constexpr UINT kMenuIdStar = 1019;
    constexpr UINT kMenuIdNoStar = 1008;
    // A language the user writes in, ticked or not: kMenuIdWrittenBase +
    // Languages::Language; selecting one: kMenuIdSelectBase + the same.
    // Room for twenty languages each.
    constexpr UINT kMenuIdWrittenBase = 1020;
    constexpr UINT kMenuIdSelectBase = 1040;
    // Highlight color: kMenuIdHighlightBase + preset index, and soft/strong.
    constexpr UINT kMenuIdHighlightStrong = 1099;
    constexpr UINT kMenuIdHighlightBase = 1100;
    // Suggestion bar appearance: theme (Auto/Dark/Light), compact density,
    // and opacity preset (kMenuIdBarOpacityBase + preset index).
    constexpr UINT kMenuIdBarThemeBase = 1120;
    constexpr UINT kMenuIdBarCompact = 1125;
    constexpr UINT kMenuIdBarOpacityBase = 1130;
}
