#include "Replacer.h"
#include "ReplacerDlg.h"
#include "AutoFileManager.h"
#include "FStream.h"

#include "GFXFileManager/FileManager.h"
#include "GFXFileManager/GFXFileManager.h"
#include "BSNet/security/BlowFish.h"

#include <commctrl.h>
#include <stdlib.h>
#include <string.h>
#include <utility>
#include <vector>

// ---------------------------------------------------------------------------
// Globals of the original (the .data at 0x44BB04 / 0x44BB08 / 0x44BB14).
// ---------------------------------------------------------------------------
static HWND g_hProgressWnd = NULL; // +0x00: the progress bar (control 1000)
static HWND g_hMainWnd = NULL;     // +0x04: the dialog window
// (temp file, final file) pairs collected from Replace.pk.
static std::vector<std::pair<std::string, std::string> > g_vecReplace;

class CAboutDlg : public CDialog
{
public:
    CAboutDlg();

    enum { IDD = IDD_ABOUTBOX };

protected:
    virtual void DoDataExchange(CDataExchange* pDX);

    DECLARE_MESSAGE_MAP()
};

CAboutDlg::CAboutDlg() : CDialog(CAboutDlg::IDD)
{
}

void CAboutDlg::DoDataExchange(CDataExchange* pDX)
{
    CDialog::DoDataExchange(pDX);
}

BEGIN_MESSAGE_MAP(CAboutDlg, CDialog)
END_MESSAGE_MAP()

CReplacerDlg::CReplacerDlg(CWnd* pParent /*=NULL*/)
    : CDialog(CReplacerDlg::IDD, pParent)
{
    m_hIcon = AfxGetApp()->LoadIcon(IDR_MAINFRAME);
}

void CReplacerDlg::DoDataExchange(CDataExchange* pDX)
{
    CDialog::DoDataExchange(pDX);
}

BEGIN_MESSAGE_MAP(CReplacerDlg, CDialog)
    ON_WM_SYSCOMMAND()
    ON_WM_TIMER()
END_MESSAGE_MAP()

BOOL CReplacerDlg::OnInitDialog()
{
    CDialog::OnInitDialog();

    // "Silkroad Online Updater" (the template caption is empty).
    SetWindowText(_T("Silkroad Online Updater"));
    g_hMainWnd = m_hWnd;

    // Add "About..." to the system menu.
    CMenu* pSysMenu = GetSystemMenu(FALSE);
    if (pSysMenu != NULL)
    {
        CString strAboutMenu;
        strAboutMenu.LoadString(IDS_ABOUTBOX);
        if (!strAboutMenu.IsEmpty())
        {
            pSysMenu->AppendMenu(MF_SEPARATOR);
            pSysMenu->AppendMenu(MF_STRING, IDM_ABOUTBOX, strAboutMenu);
        }
    }

    // Set the icon for this dialog.
    SetIcon(m_hIcon, TRUE);
    SetIcon(m_hIcon, FALSE);

    SetTimer(0, 100, NULL);
    return TRUE;
}

void CReplacerDlg::OnSysCommand(UINT nID, LPARAM lParam)
{
    if ((nID & 0xFFF0) == IDM_ABOUTBOX)
    {
        CAboutDlg dlgAbout;
        dlgAbout.DoModal();
    }
    else
    {
        CDialog::OnSysCommand(nID, lParam);
    }
}

void CReplacerDlg::OnTimer(UINT_PTR nIDEvent)
{
    KillTimer(0);
    Replace(AfxGetApp()->m_lpCmdLine);
    CDialog::OnTimer(nIDEvent);
}

void CReplacerDlg::Fail(int nErrorCode)
{
    ::ShowWindow(g_hMainWnd, SW_HIDE);
    char szText[128];
    _snprintf_s(szText, sizeof(szText), _TRUNCATE, "Update failed with error_code[%d]", nErrorCode);
    ::MessageBoxA(NULL, szText, "Silkroad Online", MB_ICONERROR);
    ::SendMessageA(m_hWnd, WM_CLOSE, 0, 0);
}

void CReplacerDlg::Fail(const char* pszParam)
{
    if (pszParam == NULL || strlen(pszParam) < 2)
        Fail(3);
}

int CReplacerDlg::FileExists(const char* pszPath)
{
    WIN32_FIND_DATAA findData;
    HANDLE hFind = FindFirstFileA(pszPath, &findData);
    if (hFind == INVALID_HANDLE_VALUE)
        return 0;
    FindClose(hFind);
    return 1;
}

void CReplacerDlg::Replace(char* pszCmdLine)
{
    if (strlen(pszCmdLine) < 2)
    {
        ::MessageBoxA(g_hMainWnd, "Please execute launcher program.", "Silkroad Online", 0);
        return;
    }

    // "<launcher> <handle> <version> <client path>": the spaces are cut out.
    char* pszSeparator = strchr(pszCmdLine, ' ');
    if (pszSeparator == NULL)
    {
        Fail(4);
        return;
    }
    char* pszRest = pszSeparator + 1;
    Fail(pszRest);
    *pszSeparator = '\0';

    char* pszSecond = strchr(pszRest, ' ');
    if (pszSecond == NULL)
    {
        Fail(5);
        return;
    }
    char* pszRest2 = pszSecond + 1;
    Fail(pszRest2);
    *pszSecond = '\0';
    long lLauncherHandle = atol(pszRest);

    char* pszThird = strchr(pszRest2, ' ');
    if (pszThird == NULL)
    {
        Fail(6);
        return;
    }
    *pszThird = '\0';
    long lNewVersion = atol(pszRest2);

    std::string strDir(pszThird + 1);
    if (strDir.empty() || lLauncherHandle == 0)
    {
        ::MessageBoxA(NULL, "Abnormal execute detected.", "WARNNING", MB_ICONERROR);
        return;
    }

    // One instance at a time: wait until the named mutex is free, then let go.
    HANDLE hMutex;
    do
    {
        hMutex = CreateMutexA(NULL, FALSE, "Silkroad Online Launcher");
    } while (GetLastError() == ERROR_ALREADY_EXISTS);
    CloseHandle(hMutex);

    ::UpdateWindow(m_hWnd);
    g_hProgressWnd = ::GetDlgItem(g_hMainWnd, IDC_PROGRESS1);

    char szReplacePk[MAX_PATH];
    _snprintf_s(szReplacePk, sizeof(szReplacePk), _TRUNCATE, "%s\\%s\\Replace.pk", strDir.c_str(), "\\TempPath");

    CFStream stream;
    BOOL bPkOpened = FALSE;
    if (stream.Open(szReplacePk, 0))
    {
        bPkOpened = TRUE;

        // Replace.pk: a BEGIN record, then FILE records (path string, name
        // string), then END (the launcher's download manager writes it).
        BYTE byRecord = 0;
        std::string strPath;
        std::string strName;
        stream.Read(&byRecord, 1);
        stream.Read(&byRecord, 1);
        while (byRecord != 3)
        {
            stream.ReadString(strPath);
            stream.ReadString(strName);
            stream.Read(&byRecord, 1);

            if (_stricmp(strName.c_str(), "Replacer.exe") != 0)
            {
                std::string strFinal = strDir;
                if (!strPath.empty())
                {
                    strFinal += "\\";
                    strFinal += strPath;
                }
                strFinal += "\\";
                strFinal += strName;

                std::string strTemp = strDir;
                strTemp += "\\TempPath";
                strTemp += "\\";
                strTemp += strName;

                g_vecReplace.push_back(std::make_pair(strTemp, strFinal));
            }
        }
    }
    stream.Close();

    if (!g_vecReplace.empty())
    {
        ::SendMessageA(g_hProgressWnd, PBM_SETRANGE, 0, (LPARAM)g_vecReplace.size());

        WPARAM wParam = 0;
        for (std::vector<std::pair<std::string, std::string> >::iterator it = g_vecReplace.begin();
             it != g_vecReplace.end(); ++it)
        {
            const std::string& strTemp = it->first;
            const std::string& strFinal = it->second;

            ++wParam;
            ::SendMessageA(g_hProgressWnd, PBM_SETPOS, wParam, 0);

            if (FileExists(strTemp.c_str()) == 0)
            {
                char szText[1024];
                _snprintf_s(szText, sizeof(szText), _TRUNCATE, "Update temp-file [%s] is damaged. Please try again.",
                        strTemp.c_str());
                ::MessageBoxA(NULL, szText, "Silkroad Online", MB_ICONERROR);
                Fail(7);
                g_vecReplace.clear();
                return;
            }

            if (FileExists(strFinal.c_str()) == 1)
            {
                if (!DeleteFileA(strFinal.c_str()))
                {
                    int nRetry = 0;
                    BOOL bDeleted = FALSE;
                    do
                    {
                        if (SetFileAttributesA(strFinal.c_str(), FILE_ATTRIBUTE_ARCHIVE))
                            bDeleted = DeleteFileA(strFinal.c_str());
                        if (bDeleted)
                            break;
                        Sleep(500);
                    } while (++nRetry < 20);

                    if (!bDeleted)
                    {
                        DWORD dwError = GetLastError();
                        char szText[1024];
                        _snprintf_s(szText, sizeof(szText), _TRUNCATE,
                                "Failed to replace %s file. Please Restart Your System and "
                                "Try agin.. [error_code(%d)]",
                                strFinal.c_str(), dwError);
                        MessageBoxA(szText, "Silkroad Online", MB_ICONERROR);
                        Fail(7);
                        g_vecReplace.clear();
                        return;
                    }
                }
            }

            if (!MoveFileA(strTemp.c_str(), strFinal.c_str()))
            {
                int nRetry = 0;
                BOOL bMoved = FALSE;
                do
                {
                    bMoved = MoveFileA(strTemp.c_str(), strFinal.c_str());
                    if (bMoved)
                        break;
                    Sleep(500);
                } while (++nRetry < 20);

                if (!bMoved)
                {
                    DWORD dwError = GetLastError();
                    char szText[1024];
                    _snprintf_s(szText, sizeof(szText), _TRUNCATE,
                            "Failed to Move %s file. Please Restart Your System and "
                            "Try agin.. [error_code(%d)]",
                            strFinal.c_str(), dwError);
                    ::MessageBoxA(NULL, szText, "Silkroad Online", MB_ICONERROR);
                    g_vecReplace.clear();
                    return;
                }
            }
        }
    }

    if (bPkOpened)
        DeleteFileA(szReplacePk);

    char szClientExe[MAX_PATH];
    _makepath_s(szClientExe, sizeof(szClientExe), NULL, strDir.c_str(), "client", "exe");
    DeleteFileA(szClientExe);

    if (!SaveUpdatedVersion(strDir.c_str(), (WORD)lNewVersion))
    {
        ::MessageBoxA(NULL, "Failed to write updated version.", "Silkroad Online", MB_ICONERROR);
        g_vecReplace.clear();
        return;
    }

    char szLauncher[MAX_PATH];
    _snprintf_s(szLauncher, sizeof(szLauncher), _TRUNCATE, "%s\\%s", strDir.c_str(), pszCmdLine);
    if (GetFileAttributesA(szLauncher) == INVALID_FILE_ATTRIBUTES)
    {
        char szText[1024];
        _snprintf_s(szText, sizeof(szText), _TRUNCATE, "Launcher[%s] file is not exits.", szLauncher);
        ::MessageBoxA(NULL, szText, "Silkroad Online", MB_ICONERROR);
        g_vecReplace.clear();
        return;
    }

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessA(NULL, szLauncher, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
    {
        char szText[1024];
        _snprintf_s(szText, sizeof(szText), _TRUNCATE, "Failed to execute Launcher[%s].", pszCmdLine);
        ::MessageBoxA(NULL, szText, "Silkroad Online", MB_ICONERROR);
    }
    PostQuitMessage(0);
    g_vecReplace.clear();
}

// The file manager error callback of the original (a stub that always answers
// "handled", so the error boxes of GFXFileManager.dll stay silent).
static int __cdecl FMErrorCallback(int /*nType*/, const char* /*pszText*/,
                                   const char* /*pszCaption*/)
{
    return 1;
}

// SV.T of Media.pk2: the length of the version text and the Blowfish-encrypted
// text, zero padded to the reserved 0x400 bytes.
struct SVersionFile
{
    DWORD dwLength;
    char abData[1020];
};

BOOL SaveUpdatedVersion(const char* pszDir, WORD wVersion)
{
    char szMediaPath[MAX_PATH];
    strcpy_s(szMediaPath, sizeof(szMediaPath), pszDir);
    strcat_s(szMediaPath, sizeof(szMediaPath), "\\Media.pk2");

    char szDllPath[MAX_PATH];
    strcpy_s(szDllPath, sizeof(szDllPath), pszDir);
    strcat_s(szDllPath, sizeof(szDllPath), "\\GFXFileManager.dll");

    CAutoFileManager autoFM;
    if (!autoFM.LoadDll(szDllPath))
    {
        ::MessageBoxA(NULL, "Failed to load GFXFileManager.dll.", "Silkroad Online",
                      MB_ICONERROR);
        autoFM.FreeDll();
        return FALSE;
    }

    IFileManager* pFM = autoFM.CreateObject(szMediaPath, 1, 1,
                                            (DWORD)FMErrorCallback, "169841");
    if (pFM == NULL)
    {
        ::MessageBoxA(NULL, "Media.pk2 file is damaged. Can't save version.",
                      "Silkroad Online", MB_ICONERROR);
        return FALSE;
    }

    HANDLE hFile = pFM->CreateWriteFile("SV.T", 0x400);

    char szVersion[1024];
    memset(szVersion, 0, sizeof(szVersion));
    char szEncrypted[1024];
    memset(szEncrypted, 0, sizeof(szEncrypted));
    SVersionFile versionFile;
    memset(&versionFile, 0, sizeof(versionFile));

    wsprintfA(szVersion, "%d", wVersion);

    // The key buffer holds "SILKROADVERSION"; the cipher uses its first 8 bytes.
    char szKey[16];
    strcpy_s(szKey, sizeof(szKey), "SILKROADVERSION");
    CBlowFish blowFish;
    blowFish.Initialize((const BYTE*)szKey);
    DWORD dwLength = blowFish.Encrypt(szVersion, szEncrypted, (DWORD)strlen(szVersion));

    versionFile.dwLength = dwLength;
    memcpy(versionFile.abData, szEncrypted, dwLength);

    BOOL bResult = FALSE;
    if (hFile != INVALID_HANDLE_VALUE)
    {
        DWORD dwWritten = 0;
        if (pFM->Write(hFile, &versionFile, sizeof(versionFile), &dwWritten))
        {
            pFM->Close(hFile);
            bResult = TRUE;
        }
    }

    autoFM.ReleaseObject(pFM);
    return bResult;
}
