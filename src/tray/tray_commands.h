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
    // Capitals at the start of a sentence (settings window only).
    constexpr UINT kMenuIdSentenceStarts = 1065;
    // Words of Hindi in Latin letters left as typed (settings window only).
    constexpr UINT kMenuIdHinglish = 1060;
    // The spelling offered: kMenuIdSpellingBase + Languages::Spelling
    // (settings window only).
    constexpr UINT kMenuIdSpellingBase = 1061;
    // The setup window of a new user, once more (settings window only).
    constexpr UINT kMenuIdSetup = 1070;
    // The app last in the foreground: excluded, or included again.
    constexpr UINT kMenuIdLastApp = 1018;
    // The two ways to help (common/star_hint.h): the page about the coffee,
    // and the project's page on GitHub.
    constexpr UINT kMenuIdCoffee = 1008;
    constexpr UINT kMenuIdStar = 1019;
    // A language the user writes in, ticked or not: kMenuIdWrittenBase +
    // Languages::Language; selecting one: kMenuIdSelectBase + the same.
    // Room for twenty languages each.
    constexpr UINT kMenuIdWrittenBase = 1020;
    constexpr UINT kMenuIdSelectBase = 1040;
}
