// FMExePath.cpp: the host program's path and the last name that could not be opened (FMExePath.h).

#include <stdlib.h>
#include <string.h>

#include "FMExePath.h"

// 0x1003B658
char g_szExeName[FM_EXE_PATH_SIZE];
// 0x1003B760
char g_szExeDir[FM_EXE_PATH_SIZE];
// 0x1003B868
char g_szLastName[MAX_PATH];

// 0x1000BCC4
void InitExePath()
{
    char szFullPath[MAX_PATH];
    char szDrive[4];
    char szDir[256];
    char szFileName[256];
    char szExt[256];

    // The path of the executable (the original took the whole command line, arguments
    // included, without its leading quote).
    if (!GetModuleFileNameA(NULL, szFullPath, MAX_PATH))
        szFullPath[0] = '\0';
    szFullPath[MAX_PATH - 1] = '\0';

    _splitpath_s(szFullPath, szDrive, sizeof(szDrive), szDir, sizeof(szDir),
                 szFileName, sizeof(szFileName), szExt, sizeof(szExt));

    _makepath_s(g_szExeDir, sizeof(g_szExeDir), szDrive, szDir, "", "");
    _makepath_s(g_szExeName, sizeof(g_szExeName), "", "", szFileName, szExt);
}
