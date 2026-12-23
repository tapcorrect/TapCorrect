// Minimal OutputDebugString listener (the classic DBWIN_BUFFER protocol),
// so debug diagnostics from src/common/logging.cpp can be observed without
// installing a third-party tool like DebugView.
#include <windows.h>
#include <cstdio>

int wmain()
{
    setvbuf(stdout, nullptr, _IONBF, 0);

    HANDLE bufferReady = CreateEventW(nullptr, FALSE, TRUE, L"DBWIN_BUFFER_READY");
    HANDLE dataReady = CreateEventW(nullptr, FALSE, FALSE, L"DBWIN_DATA_READY");
    HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 4096, L"DBWIN_BUFFER");
    if (!bufferReady || !dataReady || !mapping)
    {
        wprintf(L"Failed to set up DBWIN listener (are you already running DebugView?)\n");
        return 1;
    }

    void *view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 4096);
    if (!view)
    {
        wprintf(L"MapViewOfFile failed.\n");
        return 1;
    }

    wprintf(L"Listening for OutputDebugString... (Ctrl+C to stop)\n");
    for (;;)
    {
        SetEvent(bufferReady);
        WaitForSingleObject(dataReady, INFINITE);

        DWORD pid = *reinterpret_cast<DWORD *>(view);
        const char *text = reinterpret_cast<const char *>(view) + sizeof(DWORD);
        printf("%7llu.%03llu [pid %lu] %s", GetTickCount64() / 1000 % 10000000, GetTickCount64() % 1000, pid, text);
    }
}
