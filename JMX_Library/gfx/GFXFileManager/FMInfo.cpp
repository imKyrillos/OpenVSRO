// FMInfo.cpp: the cross-process registry of open containers (FMInfo.h). The two globals live in
// the shared section .shared (linker /SECTION:.shared,RWS): every process that loads the DLL sees
// the same table. They are initialised on purpose: uninitialised data would go to .bss, not into
// the named section.

#include <string.h>

#include "FMInfo.h"

#pragma data_seg(".shared")
// 0x1003D000
DWORD   g_nFMInfoCount = 0;
// 0x1003D008
SFMInfo g_FMInfo[FM_INFO_MAX] = { 0 };
#pragma data_seg()

// The record of a container that finds no free entry (it is not listed by GFXFMInfo).
static SFMInfo s_FMInfoUnlisted;

// TRUE when the process that registered an entry still runs (or cannot be asked).
static BOOL IsOwnerRunning(DWORD dwProcessId)
{
    if (dwProcessId == GetCurrentProcessId())
        return TRUE;
    HANDLE hProcess = OpenProcess(SYNCHRONIZE, FALSE, dwProcessId);
    if (hProcess == NULL)
        return GetLastError() == ERROR_ACCESS_DENIED;
    BOOL bRunning = WaitForSingleObject(hProcess, 0) == WAIT_TIMEOUT;
    CloseHandle(hProcess);
    return bRunning;
}

// 0x10001B61
SFMInfo* RegisterFMInfo(const char* pszContainerName)
{
    // Counted also when the table is full.
    ++g_nFMInfoCount;

    // An entry of a process that no longer runs is taken over; with the table full the
    // container gets the unlisted record.
    int nIndex = 0;
    SFMInfo* pInfo = &s_FMInfoUnlisted;
    for (; nIndex < FM_INFO_MAX; ++nIndex)
    {
        if (!g_FMInfo[nIndex].bUsed || !IsOwnerRunning(g_FMInfo[nIndex].dwProcessId))
        {
            pInfo = &g_FMInfo[nIndex];
            break;
        }
    }

    pInfo->nIndex = nIndex;
    pInfo->bUsed = 1;
    pInfo->nOpenFiles = 0;
    pInfo->adwReserved[0] = 0;
    pInfo->adwReserved[1] = 0;
    pInfo->qwBytesTransferred = 0;
    strcpy_s(pInfo->szName, sizeof(pInfo->szName), pszContainerName);
    GetLocalTime(&pInfo->stOpened);
    pInfo->dwProcessId = GetCurrentProcessId();
    return pInfo;
}

// 0x10001BEE
void UnregisterFMInfo(SFMInfo* pInfo)
{
    --g_nFMInfoCount;
    if (pInfo != NULL)
        pInfo->bUsed = 0;
}
