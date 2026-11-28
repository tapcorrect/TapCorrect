#pragma once

// Free for private use, a licence for work (COMMERCIAL.md). Nothing is
// checked online and nothing is ever locked: on a PC that belongs to a
// company network the tray mentions the licence once and keeps a line in
// its menu until the user ticks "Licensed for business use".
namespace Business
{
    // Joined to a Windows domain or to Microsoft Entra ID (formerly Azure
    // AD) - asked of Windows on this PC. A private PC that only has a work
    // account added ("workplace join") doesn't count.
    bool IsCompanyPc();

    bool IsLicensed();
    void SetLicensed(bool licensed);

    // The one notice, shown once per PC and user.
    bool NoticeShown();
    void SetNoticeShown();
}
