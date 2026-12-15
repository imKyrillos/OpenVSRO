// VerData.dll - clean-room reimplementation of the file-version database the
// service manager's ModulePatch plugin loads. Rewritten from the decompilation of
// the original 0x86 build; the extension and pak-name tables are the original's
// (VerDataTables.h, extracted from its .data).
#include <windows.h>
#include <string.h>
#include <stdlib.h>

#include "VerDataTables.h"

namespace
{

inline DWORD Bswap32(DWORD v)
{
    return ((v & 0xFF) << 24) | ((v & 0xFF00) << 8) | ((v >> 8) & 0xFF00) | (v >> 24);
}

}

extern "C" {

__declspec(dllexport) int __stdcall VDDLL_GetFileExtList(unsigned int index, char* extBuf,
                                                         unsigned int extSize, char* descBuf,
                                                         unsigned int descSize,
                                                         unsigned int* versionOut)
{
    if ((int)extSize < 2)
        return 1;
    extBuf[0] = '\0';
    if ((int)descSize < 2)
        return 1;
    descBuf[0] = '\0';
    if (index > 0x1F)
        return 1;
    if (descSize <= (unsigned int)strlen(g_aVerDataExtTable[index].pszDescription))
        return 1;
    if (extSize <= (unsigned int)strlen(g_aVerDataExtTable[index].pszExt))
        return 1;
    strcpy_s(descBuf, descSize, g_aVerDataExtTable[index].pszDescription);
    strcpy_s(extBuf, extSize, g_aVerDataExtTable[index].pszExt);
    *versionOut = g_aVerDataExtTable[index].nVersion;
    return 0;
}

__declspec(dllexport) int __stdcall VDDLL_GetFileExtVersion(const char* ext, char* descBuf,
                                                            unsigned int descSize,
                                                            unsigned int* versionOut)
{
    if ((int)descSize < 2)
        return 1;
    descBuf[0] = '\0';
    unsigned int i;
    for (i = 0; i < 32; ++i)
    {
        if (_stricmp(ext, g_aVerDataExtTable[i].pszExt) == 0)
            break;
    }
    if (i >= 32)
        return 1;
    if (descSize <= (unsigned int)strlen(g_aVerDataExtTable[i].pszDescription))
        return 1;
    strcpy_s(descBuf, descSize, g_aVerDataExtTable[i].pszDescription);
    *versionOut = g_aVerDataExtTable[i].nVersion;
    return 0;
}

__declspec(dllexport) int __stdcall VDDLL_GetFileVersion(const char* path, char* descBuf,
                                                         unsigned int descSize,
                                                         unsigned int* versionOut)
{
    // The extension is the part after the last '.', or the whole path without one.
    const char* ext = path;
    const char* dot = strrchr(path, '.');
    if (dot != NULL)
        ext = dot + 1;
    int rc = VDDLL_GetFileExtVersion(ext, descBuf, descSize, versionOut);
    if (rc != 0)
        return rc;
    if (*versionOut != 0)
    {
        HANDLE hFile = CreateFileA(path, GENERIC_READ, 0, NULL, OPEN_EXISTING,
                                   FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE)
            return 1;
        unsigned char header[12];
        DWORD read = 0;
        BOOL ok = ReadFile(hFile, header, sizeof(header), &read, NULL);
        if ((ok == FALSE) || (read != sizeof(header)))
        {
            CloseHandle(hFile);
            return 2;
        }
        DWORD magic = *(DWORD*)header;
        if (Bswap32(magic) != 0x4A4D5856)
        {
            CloseHandle(hFile);
            return 3;
        }
        *versionOut = Bswap32(*(DWORD*)(header + 8));
        CloseHandle(hFile);
    }
    return 0;
}

__declspec(dllexport) int __stdcall VDDLL_GetPakName(unsigned int index, char* buf,
                                                      unsigned int size)
{
    if ((int)size < 2)
        return 1;
    buf[0] = '\0';
    if (index < 5)
    {
        if (size <= (unsigned int)strlen(g_aszVerDataPakNames[index]))
            return 1;
        strcpy_s(buf, size, g_aszVerDataPakNames[index]);
    }
    return 0;
}

__declspec(dllexport) int __stdcall VDDLL_GetPathName(DWORD, DWORD, DWORD)
{
    return 1;
}

} // extern "C"

BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID)
{
    return TRUE;
}
