#include "Launcher/StdAfx.h"

#include "Launcher/BSClientDlg.h"

#include <shellapi.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "BSNet/security/BlowFish.h"
#include "Common/Framework/MassiveMsg.h"
#include "Launcher/BSClientApp.h"
#include "Launcher/ClientProcess.h"
#include "Launcher/ConfigWindow.h"
#include "Launcher/DXVersion.h"
#include "Launcher/DialogUtil.h"
#include "Launcher/DivisionManager.h"
#include "Launcher/DlgSelectHomePage.h"
#include "GFXFileManager/GFXFileManager.h"
#include "Launcher/ImageResource.h"
#include "Launcher/ImgStaticWnd.h"
#include "Launcher/LauncherConfig.h"
#include "Launcher/MemDC.h"
#include "Launcher/MStream.h"
#include "Launcher/TextStringManager.h"
#include "Launcher/ToolBarManager.h"

// Key of SV.T (the version file of Media.pk2): a 16-byte string whose first 8 bytes are the
// Blowfish key. Reference constant at 0x493B9C; generated constants may override it.
#ifndef LAUNCHER_VERSION_KEY
#define LAUNCHER_VERSION_KEY "SILKROADVERSION"
#endif

BYTE g_byContentID;
BYTE g_byDivision;
BYTE g_byBackgroundType;

namespace
{
    // Elements of launcher\refresources.txt.
    enum
    {
        REF_WINDOW          = 1,
        REF_CONFIG_WINDOW   = 6,
        REF_BTN_HOMEPAGE    = 1000,
        REF_BTN_OPTION      = 1001,
        REF_BTN_GUIDE       = 1002,
        REF_BTN_MOVIE       = 1003,
        REF_BTN_EXIT        = 1004,
        REF_BTN_START       = 1005,
        REF_VERSION_TEXT    = 2006,
        REF_PATCH_IMAGE     = 3003,
    };

    // URLs of launcher\reflinkurl.txt.
    enum
    {
        LINK_HOMEPAGE       = 1,
        LINK_MOVIE          = 2,
        LINK_GUIDE          = 3,
        LINK_DIRECTX        = 4,
        LINK_PATCH_DISABLED = 5,
    };

    enum
    {
        REVIEW_WND_ID       = 190,      // also the timer that closes it
        TIMER_REVIEW_CLOSE  = 190,
        TIMER_REVIEW_SHOW   = 191,
        REVIEW_TIME         = 3000,
        REVIEW_INTERVAL     = 3600000,
    };

    // Message box text of a textuisystem.txt key.
    LString GetUiText(const char* pszKey)
    {
        return g_TextStringManager.ConvertText(g_TextStringManager.GetText(pszKey).c_str());
    }

    // TRUE when the conversions of pszFormat are, in order, the argument types of pszArgs ('d'
    // an integer, 's' a string); "%%" is a literal percent sign.
    BOOL HasConversions(const char* pszFormat, const char* pszArgs)
    {
        for (const char* p = pszFormat; *p; ++p)
        {
            if (*p != '%')
                continue;
            ++p;
            if (*p == '%')
                continue;
            while (*p && strchr("-+ #0123456789.lh", *p))
                ++p;
            if (!*p || !*pszArgs)
                return FALSE;
            if (*pszArgs == 's' ? *p != 's' : !strchr("diouxXc", *p))
                return FALSE;
            ++pszArgs;
        }
        return *pszArgs == 0;
    }

    // The message box text of pszKey formatted with the arguments into pszBuf (cbBuf bytes,
    // truncated); pszArgs gives their types as for HasConversions. A text whose conversions are
    // not these is copied as it is.
    void FormatUiText(char* pszBuf, size_t cbBuf, const char* pszKey, const char* pszArgs, ...)
    {
        LString strFormat = GetUiText(pszKey);
        if (!HasConversions(strFormat.c_str(), pszArgs))
        {
            strncpy_s(pszBuf, cbBuf, strFormat.c_str(), _TRUNCATE);
            return;
        }
        va_list args;
        va_start(args, pszArgs);
        _vsnprintf_s(pszBuf, cbBuf, _TRUNCATE, strFormat.c_str(), args);
        va_end(args);
    }

    // The link buttons (inline in each handler): Internet Explorer with URL nLink.
    void OpenLinkInExplorer(int nLink)
    {
        char szFile[MAX_PATH];
        wsprintfA(szFile, "IEXPLORE.EXE");
        LString strUrl = GetRefLinkUrl(nLink);
        if (strUrl.size() == 0)
            return;
        if ((int)(INT_PTR)ShellExecuteA(NULL, "open", szFile, strUrl.c_str(), NULL,
                                        SW_SHOWNORMAL) < 32)
        {
            ::MessageBoxA(NULL, "Explorer Execute ERROR", "Silkroad Online", 0);
        }
    }

    // 0x433f80: a string of DIVISIONINFO.TXT: its length, then length + 1 bytes (the text
    // with its terminating zero). The string is left alone for a length <= 0.
    void ReadDivisionString(CMStream& stream, LString& str)
    {
        int nLength = 0;
        stream.Read(&nLength, 4);
        if (nLength > 0)
        {
            char* pszText = (char*)operator new(nLength + 1);
            stream.Read(pszText, nLength + 1);
            str.assign(pszText, strlen(pszText));
            operator delete(pszText);
        }
    }
}

BEGIN_MESSAGE_MAP(CBSClientDlg, CDialog)
    ON_WM_QUERYDRAGICON()
    ON_BN_CLICKED(IDC_BTN_EXIT, &CBSClientDlg::OnBnClickedExit)
    ON_BN_CLICKED(IDC_BTN_HOMEPAGE, &CBSClientDlg::OnBnClickedHomepage)
    ON_WM_ERASEBKGND()
    ON_BN_CLICKED(IDC_BTN_START, &CBSClientDlg::OnBnClickedStart)
    ON_WM_DESTROY()
    ON_WM_NCHITTEST()
    ON_WM_CLOSE()
    ON_WM_MOUSEWHEEL()
    ON_BN_CLICKED(IDC_BTN_OPTION, &CBSClientDlg::OnBnClickedOption)
    ON_BN_CLICKED(IDC_BTN_GUIDE, &CBSClientDlg::OnBnClickedGuide)
    ON_BN_CLICKED(IDC_BTN_MOVIE, &CBSClientDlg::OnBnClickedMovie)
    ON_BN_CLICKED(IDC_BTN_DIVISION, &CBSClientDlg::OnBnClickedDivision)
    ON_MESSAGE(LAUNCHER_WM_SHOW_PANEL, &CBSClientDlg::OnShowPanel)
    ON_MESSAGE(LAUNCHER_WM_CLOSE_PANEL, &CBSClientDlg::OnClosePanel)
    ON_MESSAGE(LAUNCHER_WM_SHOW_ARTICLE, &CBSClientDlg::OnShowArticle)
    ON_MESSAGE(CLIENT_WM_UNHANDLED, &CBSClientDlg::OnUnhandledMsg)
    ON_MESSAGE(CLIENT_WM_PATCH_RESULT, &CBSClientDlg::OnPatchResult)
    ON_MESSAGE(CLIENT_WM_NOTICES, &CBSClientDlg::OnNotices)
    ON_MESSAGE(CLIENT_WM_DOWNLOAD_START, &CBSClientDlg::OnDownloadStart)
    ON_MESSAGE(CLIENT_WM_FILE_RECEIVED, &CBSClientDlg::OnFileReceived)
    ON_MESSAGE(CLIENT_WM_DOWNLOAD_PROGRESS, &CBSClientDlg::OnDownloadProgress)
    ON_MESSAGE(CLIENT_WM_DOWNLOAD_DONE, &CBSClientDlg::OnDownloadDone)
    ON_MESSAGE(CLIENT_WM_DOWNLOAD_ERROR, &CBSClientDlg::OnDownloadError)
    ON_MESSAGE(CLIENT_WM_DOWNLOAD_CANCELED, &CBSClientDlg::OnDownloadCanceled)
    ON_MESSAGE(LAUNCHER_WM_DIVISION_SELECTED, &CBSClientDlg::OnDivisionSelected)
    ON_WM_TIMER()
END_MESSAGE_MAP()

CBSClientDlg::CBSClientDlg(CWnd* pParent)
    : CDialog(CBSClientDlg::IDD, pParent)
{
    m_hIcon = AfxGetApp()->LoadIcon(IDR_MAINFRAME);
    m_byCurPanel = PANEL_NONE;
    m_apPanels[0] = NULL;
    m_apPanels[1] = NULL;
    m_apPanels[2] = NULL;
    m_pOldBitmapBack = NULL;
    m_pOldBitmapBg = NULL;
    m_pConfigWindow = NULL;
    m_hLauncherMutex = NULL;
    m_bRunReplacer = FALSE;
    m_dwNewVersion = 0;
    m_strClientPath = "";
    m_str558 = "";
    m_byState = 0;
    m_byGatewayID = 0xFF;
    g_byBackgroundType = (BYTE)(rand() % 2);
    g_byContentID = 0;
    g_byDivision = 0;
    m_bReviewShown = FALSE;
    m_pReviewWnd = NULL;
}

BOOL CBSClientDlg::PreTranslateMessage(MSG* pMsg)
{
    return PreTranslateDialogMessage(this, pMsg);
}

void CBSClientDlg::DoDataExchange(CDataExchange* pDX)
{
    // IDC_BTN_OPTION is exchanged twice; the second call finds the button subclassed already.
    DDX_Control(pDX, IDC_BTN_OPTION, m_btnOption);
    DDX_Control(pDX, IDC_BTN_MOVIE, m_btnMovie);
    DDX_Control(pDX, IDC_BTN_GUIDE, m_btnGuide);
    DDX_Control(pDX, IDC_BTN_START, m_btnStart);
    DDX_Control(pDX, IDC_BTN_OPTION, m_btnOption);
    DDX_Control(pDX, IDC_BTN_HOMEPAGE, m_btnHomepage);
    DDX_Control(pDX, IDC_BTN_EXIT, m_btnExit);
}

void CBSClientDlg::OnOK()
{
}

void CBSClientDlg::OnCancel()
{
}

BOOL CBSClientDlg::OnInitDialog()
{
    CDialog::OnInitDialog();
    SetIcon(m_hIcon, TRUE);
    SetIcon(m_hIcon, FALSE);

    HANDLE hClientMutex = CreateMutexA(NULL, FALSE, "Silkroad Client");
    if (GetLastError() == ERROR_ALREADY_EXISTS)
    {
        LString strText("Silkroad is already executed!!", 30);
        MessageBox(strText.c_str(), "Silkroad Online", 0);
        ReleaseAll();
        theApp.ExitInstance();
        exit(0);
    }
    CloseHandle(hClientMutex);

    HANDLE hLauncherMutex = CreateMutexA(NULL, FALSE, "Silkroad Online Launcher");
    if (GetLastError() == ERROR_ALREADY_EXISTS)
    {
        LString strText("Silkroad is already executed!!", 30);
        MessageBox(strText.c_str(), "Silkroad Online", 0);
        ReleaseAll();
        theApp.ExitInstance();
        exit(0);
    }
    SetLauncherMutex(hLauncherMutex);
    InitLauncherDir();

    if (!theApp.LoadMediaPk2())
    {
        ::MessageBoxA(NULL, "Failed To Initialize FileManager.", "Silkroad Online", MB_ICONHAND);
        ReleaseAll();
        theApp.ExitInstance();
        exit(0);
    }
    LoadImageResources();

    if (!LoadServerConfig())
    {
        LString strText(g_TextStringManager.GetText("UILM_MSG_FAILED_LOAD_CLIENT"));
        MessageBox(strText.c_str(), "Silkroad Online", 0);
        ReleaseAll();
        theApp.ExitInstance();
        exit(0);
    }

    InitClientPath();
    if (!theApp.KillOtherLaunchers())
    {
        char szText[1024];
        _snprintf_s(szText, sizeof(szText), _TRUNCATE, "Detected Abnormal Process..(System Error)");
        MessageBox(szText, "Silkroad Online", MB_ICONEXCLAMATION);
        ReleaseAll();
        theApp.ExitInstance();
        exit(0);
    }

    SetWindowText("Silkroad Online Launcher");
    REF_RECT rcWindow = GetRefRect(REF_WINDOW);
    MoveWindow(rcWindow.nX, rcWindow.nY, rcWindow.nWidth, rcWindow.nHeight, TRUE);
    ::GetClientRect(m_hWnd, &m_rcClient);
    CreateBackBuffers();
    DrawBackground();
    CreateChildWindows();
    theApp.ReleaseMediaPk2();

    if (m_vecDivisions.size() == 1)
    {
        g_byDivision = 0;
        CDivisionManager::GetInstance()->Hide();
        Connect();
    }
    else
    {
        g_byDivision = 0xFF;
        CDivisionManager::GetInstance()->Show();
    }

    if (g_nServiceType == SERVICE_KOREA)
    {
        ShowReviewWindow();
        ::SetTimer(m_hWnd, TIMER_REVIEW_SHOW, REVIEW_INTERVAL, NULL);
    }
    return TRUE;
}

bool CBSClientDlg::InitClientPath()
{
    char szPath[MAX_PATH];
    char szDrive[_MAX_DRIVE];
    char szDir[_MAX_DIR];
    GetModuleFileNameA(NULL, szPath, MAX_PATH);
    _splitpath_s(szPath, szDrive, sizeof(szDrive), szDir, sizeof(szDir), NULL, 0, NULL, 0);
    _makepath_s(szPath, sizeof(szPath), szDrive, szDir, NULL, NULL);
    size_t nLength = strlen(szPath);
    if (szPath[nLength - 1] == '\\')
        szPath[nLength - 1] = 0;
    m_strClientPath = szPath;

    LString strKey = GetJoymaxRegistryKey();
    BYTE abyData[256];
    memset(abyData, 0, sizeof(abyData));

    HKEY hKey;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, strKey.c_str(), 0, KEY_READ, &hKey))
    {
        DWORD dwDisposition;
        if (RegCreateKeyExA(HKEY_LOCAL_MACHINE, strKey.c_str(), 0, NULL, 0, KEY_ALL_ACCESS,
                            NULL, &hKey, &dwDisposition))
        {
            return false;
        }
    }

    DWORD dwType = REG_DWORD;
    DWORD cbData = sizeof(abyData);
    if (RegQueryValueExA(hKey, "Division", NULL, &dwType, abyData, &cbData))
        g_byDivision = 0xFF;
    else
        g_byDivision = abyData[0];
    RegCloseKey(hKey);
    return true;
}

bool CBSClientDlg::LoadServerConfig()
{
    if (!LoadDivisionInfo())
    {
        ::MessageBoxA(NULL, GetUiText("UILM_MSG_FAILED_LOAD_CONNECT_IP").c_str(), "Silkroad Online",
                    MB_ICONHAND);
        return false;
    }

    HANDLE hFile = theApp.m_pMediaPk2->Open("SV.T", GENERIC_READ, 0);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        ::MessageBoxA(NULL, GetUiText("UILM_MSG_FAILED_LOAD_VERSION").c_str(), "Silkroad Online",
                    MB_ICONHAND);
        return false;
    }
    // DWORD length, then the encrypted version number.
    BYTE abyVersion[1024];
    DWORD dwRead;
    theApp.m_pMediaPk2->Read(hFile, abyVersion, sizeof(abyVersion), &dwRead);
    theApp.m_pMediaPk2->Close(hFile);

    char szPort[8];
    memset(szPort, 0, sizeof(szPort));
    hFile = theApp.m_pMediaPk2->Open("GATEPORT.TXT", GENERIC_READ, 0);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        ::MessageBoxA(NULL, GetUiText("UILM_MSG_FAILED_LOAD_CONNECT_PORT").c_str(),
                    "Silkroad Online", MB_ICONHAND);
        return false;
    }
    theApp.m_pMediaPk2->Read(hFile, szPort, sizeof(szPort), &dwRead);
    theApp.m_pMediaPk2->Close(hFile);
    if (strlen(szPort) < 1)
    {
        ::MessageBoxA(NULL, GetUiText("UILM_MSG_INVALID_CONNECT_PORT").c_str(), "Silkroad Online",
                    MB_ICONHAND);
        return false;
    }
    m_wGatewayPort = (WORD)atol(szPort);

    char szKey[16];
    strncpy(szKey, LAUNCHER_VERSION_KEY, sizeof(szKey));
    char szVersion[1024];
    memset(szVersion, 0, sizeof(szVersion));
    DWORD dwLength = *(DWORD*)abyVersion;
    CBlowFish blowfish;
    blowfish.Initialize((const BYTE*)szKey);
    blowfish.Decrypt(abyVersion + 4, szVersion, dwLength);
    m_dwVersion = atol(szVersion);
    return true;
}

bool CBSClientDlg::LoadDivisionInfo()
{
    HANDLE hFile = theApp.m_pMediaPk2->Open("DIVISIONINFO.TXT", GENERIC_READ, 0);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        MessageBox("Can't find DIVISION INFORMATION DATA FILE!!! \n"
                   "Please check DIVISIONINFO.TXT!",
                   NULL, MB_ICONEXCLAMATION);
        return false;
    }

    DWORD dwSizeHigh;
    DWORD dwSize = theApp.m_pMediaPk2->GetFileSize(hFile, &dwSizeHigh);
    if (dwSize == 0)
    {
        theApp.m_pMediaPk2->Close(hFile);
        return true;
    }

    BYTE* pData = (BYTE*)operator new(dwSize + 1);
    memset(pData, 0, dwSize + 1);
    DWORD dwRead;
    for (DWORD dwOffset = 0; dwOffset < dwSize; dwOffset += dwRead)
    {
        if (!theApp.m_pMediaPk2->Read(hFile, pData + dwOffset, 1024, &dwRead))
        {
            theApp.m_pMediaPk2->Close(hFile);
            if (pData)
                operator delete(pData);
            return false;
        }
    }
    theApp.m_pMediaPk2->Close(hFile);

    CMStream stream;
    if (!stream.SetBuffer(pData, dwSize))
    {
        operator delete(pData);
        return false;
    }

    m_vecDivisions.clear();
    stream.Read(&g_byContentID, 1);

    char szClientName[MAX_PATH];
    memset(szClientName + 1, 0, sizeof(szClientName) - 1);
    if (g_byContentID == 1)
        strcpy_s(szClientName, sizeof(szClientName), "Silkroad_TestIn");
    else if (g_byContentID == 6)
        strcpy_s(szClientName, sizeof(szClientName), "Silkroad_TestExt");
    else
        strcpy_s(szClientName, sizeof(szClientName), "Silkroad");

    char szTextPath[MAX_PATH];
    _makepath_s(szTextPath, sizeof(szTextPath), NULL, "server_dep", szClientName, NULL);
    _makepath_s(szTextPath, sizeof(szTextPath), NULL, szTextPath, "TextData\\textuisystem", "txt");
    g_TextStringManager.Load(szTextPath, g_nLanguage, theApp.m_pMediaPk2);

    LString strName;
    BYTE byDivisions;
    stream.Read(&byDivisions, 1);
    for (BYTE byDivision = 0; byDivision < byDivisions; ++byDivision)
    {
        DIVISION_INFO* pDivision = new DIVISION_INFO;
        // The name in the file is not used; the text table names the division.
        LString strFileName;
        ReadDivisionString(stream, strFileName);

        char szKey[256];
        _snprintf_s(szKey, sizeof(szKey), _TRUNCATE, "DIV0%d", byDivision + 1);
        strName.assign(szKey, strlen(szKey));
        strName.assign(g_TextStringManager.GetText(strName), 0, LString::npos);
        if (strName.size() == 0)
            strName.assign("Unknown", 7);
        pDivision->strName.assign(strName, 0, LString::npos);

        BYTE byGateways;
        stream.Read(&byGateways, 1);
        pDivision->vecGateways.resize(byGateways, DIVISION_GATEWAY());
        for (BYTE byGateway = 0; byGateway < byGateways; ++byGateway)
        {
            DIVISION_GATEWAY& gateway = pDivision->vecGateways[byGateway];
            gateway.byID = byGateway;
            ReadDivisionString(stream, gateway.strAddress);
        }
        m_vecDivisions.push_back(pDivision);
    }

    if (pData)
        operator delete(pData);
    return true;
}

// The bitmaps stay selected into the memory DCs; ReleaseAll deletes them with the DCs.
void CBSClientDlg::CreateBackBuffers()
{
    CDC* pDC = CDC::FromHandle(::GetDC(m_hWnd));
    int nWidth = m_rcClient.right - m_rcClient.left;
    int nHeight = m_rcClient.bottom - m_rcClient.top;

    CBitmap bmBack;
    m_dcBack.Attach(CreateCompatibleDC(pDC->GetSafeHdc()));
    bmBack.Attach(CreateCompatibleBitmap(pDC->m_hDC, nWidth, nHeight));
    m_pOldBitmapBack = m_dcBack.SelectObject(&bmBack);
    bmBack.Detach();

    CBitmap bmBg;
    m_dcBg.Attach(CreateCompatibleDC(pDC->m_hDC));
    if (g_byBackgroundType)
        GetImageBitmap("\\Launcher_Europe\\bg_5.dat", &bmBg);
    else
        GetImageBitmap("\\Launcher_Europe\\bg_4.dat", &bmBg);
    m_pOldBitmapBg = m_dcBg.SelectObject(&bmBg);
    bmBg.Detach();

    CBitmap bmPatch;
    m_dcPatch.Attach(CreateCompatibleDC(pDC->m_hDC));
    GetImageBitmap("\\Launcher\\patch.dat", &bmPatch);
    m_pOldBitmapPatch = m_dcPatch.SelectObject(&bmPatch);
    bmPatch.Detach();

    ::ReleaseDC(m_hWnd, pDC->m_hDC);
}

void CBSClientDlg::DrawBackground()
{
    if (m_dcBack.m_hDC == NULL)
        return;

    BitBlt(m_dcBack.m_hDC, 0, 0, m_rcClient.right - m_rcClient.left,
           m_rcClient.bottom - m_rcClient.top, m_dcBg.GetSafeHdc(), 0, 0, SRCCOPY);

    LString strFace;
    strFace.assign(g_TextStringManager.GetText("UIC_STT_FONTNAME"), 0, LString::npos);
    HFONT hFont = CreateFontA(11, 6, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0,
                              PROOF_QUALITY, 0, strFace.c_str());
    m_dcBack.SetBkMode(TRANSPARENT);
    HGDIOBJ hOldFont = hFont ? SelectObject(m_dcBack.m_hDC, hFont) : NULL;
    m_dcBack.SetTextColor(RGB(255, 255, 255));

    CString strVersion;
    strVersion.Format("ver %.3f", (double)(DWORD)(m_dwVersion + 1000) / 1000.0);
    REF_RECT ref = GetRefRect(REF_VERSION_TEXT);
    CRect rcText(ref.nX, ref.nY, ref.nX + ref.nWidth, ref.nY + ref.nHeight);
    m_dcBack.DrawText(strVersion, strVersion.GetLength(), &rcText, DT_CENTER);

    if (hOldFont)
        SelectObject(m_dcBack.m_hDC, hOldFont);
    DeleteObject(hFont);

    if (m_byState == 2)
    {
        REF_RECT rcPatch = GetRefRect(REF_PATCH_IMAGE);
        BitBlt(m_dcBack.m_hDC, rcPatch.nX, rcPatch.nY, rcPatch.nWidth, rcPatch.nHeight,
               m_dcPatch.GetSafeHdc(), 0, 0, SRCCOPY);
    }
}

void CBSClientDlg::CreateChildWindows()
{
    CreateConfigWindow();
    CreateControls();
}

void CBSClientDlg::CreateConfigWindow()
{
    REF_RECT ref = GetRefRect(REF_CONFIG_WINDOW);
    CRect rc(ref.nX, ref.nY, ref.nX + ref.nWidth, ref.nY + ref.nHeight);
    m_pConfigWindow = new CConfigWindow(NULL);
    m_pConfigWindow->Create(CConfigWindow::IDD, this);
    m_apPanels[PANEL_CONFIG] = m_pConfigWindow;
    m_pConfigWindow->MoveWindow(&rc, FALSE);
    m_pConfigWindow->ShowWindow(SW_HIDE);
}

void CBSClientDlg::CreateControls()
{
    m_ArticleMgr.Create(this);
    m_apPanels[PANEL_ARTICLE] = m_ArticleMgr.GetWindow();
    CDivisionManager::GetInstance()->Create(this, &m_vecDivisions);
    if (g_nServiceType == SERVICE_KOREA)
        CToolBarManager::GetInstance()->Create(this, m_strClientPath);

    struct BUTTON_PLACE
    {
        int                 nRef;
        CDlgHoverButton*    pButton;
    };
    const BUTTON_PLACE aPlaces[] =
    {
        { REF_BTN_START,    &m_btnStart },
        { REF_BTN_OPTION,   &m_btnOption },
        { REF_BTN_GUIDE,    &m_btnGuide },
        { REF_BTN_MOVIE,    &m_btnMovie },
        { REF_BTN_HOMEPAGE, &m_btnHomepage },
        { REF_BTN_EXIT,     &m_btnExit },
    };
    for (int i = 0; i < _countof(aPlaces); ++i)
    {
        REF_RECT ref = GetRefRect(aPlaces[i].nRef);
        aPlaces[i].pButton->MoveWindow(ref.nX, ref.nY, ref.nWidth, ref.nHeight, TRUE);
    }

    m_btnStart.ShowWindow(SW_HIDE);
    LoadButtonImages();
}

void CBSClientDlg::LoadButtonImages()
{
    m_btnStart.LoadButtonImage("\\Launcher\\start.dat", 0, 0, 3);
    m_btnOption.LoadButtonImage("\\Launcher\\option.dat", 0, 0, 3);
    m_btnHomepage.LoadButtonImage(g_byBackgroundType ? "\\Launcher_Europe\\homepage_5.dat"
                                                     : "\\Launcher_Europe\\homepage_4.dat",
                                  0, 0, 3);
    m_btnExit.LoadButtonImage("\\Launcher\\exit.dat", 0, 0, 3);
    m_btnGuide.LoadButtonImage("\\Launcher\\guide.dat", 0, 0, 3);
    m_btnMovie.LoadButtonImage("\\Launcher\\movie.dat", 0, 0, 3);
}

void CBSClientDlg::ShowReviewWindow()
{
    if (g_nServiceType != SERVICE_KOREA)
        return;

    m_pReviewWnd = new CImgStaticWnd;
    CRect rc(0, 0, 700, 340);
    if (m_pReviewWnd->Create("", WS_CHILD | WS_VISIBLE, rc, this, REVIEW_WND_ID) != 1)
        return;

    if (!m_pReviewWnd->SetImages(REVIEW_WND_ID, 0, "\\Launcher\\LauncherReview.dat",
                                 "\\Launcher\\LauncherReview.dat",
                                 "\\Launcher\\LauncherReview.dat"))
    {
        m_pReviewWnd->ReleaseImages();
        delete m_pReviewWnd;
        m_pReviewWnd = NULL;
        return;
    }

    m_pReviewWnd->m_bImageOnly = 1;
    m_pReviewWnd->ShowWindow(SW_SHOW);
    ::SetTimer(m_hWnd, TIMER_REVIEW_CLOSE, REVIEW_TIME, NULL);
    m_btnHomepage.ShowWindow(SW_HIDE);
    if (g_ToolBarManager.GetButton(0))
        g_ToolBarManager.GetButton(0)->ShowWindow(SW_HIDE);
    m_bReviewShown = TRUE;
    if (m_pConfigWindow)
        HidePanel(PANEL_CONFIG);
}

void CBSClientDlg::ShowPanel(BYTE byPanel)
{
    CWnd** ppPanel = &m_apPanels[byPanel];
    if (*ppPanel == NULL)
        return;

    CWnd* pCurrent = m_apPanels[m_byCurPanel];
    if (pCurrent && pCurrent->m_hWnd)
        HidePanel(byPanel);
    (*ppPanel)->ShowWindow(SW_SHOW);
    m_byCurPanel = byPanel;
}

void CBSClientDlg::HidePanel(BYTE byNext)
{
    BYTE byCurrent = m_byCurPanel;
    if (byCurrent == 0xFF)
        return;

    CWnd* pCurrent = m_apPanels[byCurrent];
    if (pCurrent && pCurrent->m_hWnd)
        pCurrent->ShowWindow(SW_HIDE);
    if (byNext == PANEL_ARTICLE)
        m_ArticleMgr.HideArticle(0);
    m_byCurPanel = PANEL_NONE;
}

void CBSClientDlg::BuildGatewayMap()
{
    m_mapGateways.clear();

    BYTE byIndex = 0;
    DivisionVector::iterator it;
    for (it = m_vecDivisions.begin(); it != m_vecDivisions.end(); ++it, ++byIndex)
    {
        if (byIndex == g_byDivision)
            break;
    }
    if (it == m_vecDivisions.end())
        return;

    DIVISION_INFO* pDivision = *it;
    BYTE byGateways = (BYTE)pDivision->vecGateways.size();
    for (BYTE byGateway = 0; byGateway < byGateways; ++byGateway)
    {
        const DIVISION_GATEWAY& gateway = pDivision->vecGateways[byGateway];
        DWORD dwKey;
        do
        {
            dwKey = rand() % 10000;
        }
        while (m_mapGateways.find(dwKey) != m_mapGateways.end());

        m_mapGateways.insert(GatewayAddrMap::value_type(
            dwKey, std::pair<BYTE, LString>(gateway.byID, gateway.strAddress)));
    }
}

BYTE CBSClientDlg::ConnectGateway(DWORD* pdwUnused)
{
    SetCurrentDirectoryA(m_strClientPath);
    BuildGatewayMap();

    m_byGatewayID = 0xFF;
    BYTE byGatewayID = 0xFF;
    BYTE byResult = g_pClientNet->Start(1, (DWORD)(DWORD_PTR)m_hWnd, g_byContentID, "SR_Client",
                                        m_dwVersion, &m_mapGateways, &byGatewayID,
                                        m_wGatewayPort, m_strClientPath,
                                        (DWORD)(DWORD_PTR)pdwUnused, 0);
    if (byResult == CLIENTNET_START_OK)
        m_byGatewayID = byGatewayID;
    return byResult;
}

bool CBSClientDlg::Connect()
{
    if (g_byDivision >= 0xFF)
        return false;

    DWORD dwError;
    BYTE byResult = ConnectGateway(&dwError);
    if (byResult == CLIENTNET_START_OK)
    {
        CDivisionManager::GetInstance()->Hide();
        return true;
    }

    dwError = GetLastError();
    char szText[1024];
    if (byResult == CLIENTNET_START_NO_GATEWAY)
    {
        FormatUiText(szText, sizeof(szText), "UILM_MSG_GATEWAY_NOT_IN_SERVICE", "s", "http://");
        ::MessageBoxA(NULL, szText, "Silkroad Online", 0);
    }
    else
    {
        FormatUiText(szText, sizeof(szText), "UILM_MSG_FAILED_INIT_NETENGINE", "dd", byResult,
                     dwError);
        ::MessageBoxA(NULL, szText, "Silkroad Online", MB_ICONEXCLAMATION);
    }
    ShowDivisionWindow();
    return false;
}

void CBSClientDlg::ShowDivisionWindow()
{
    CDivisionManager::GetInstance()->Show();
}

void CBSClientDlg::CheckDirectX()
{
    DWORD dwMajor = 0;
    DWORD dwMinor = 0;
    char cLetter = ' ';
    if (GetDXVersion(&dwMajor, &dwMinor, &cLetter) < 0
        || ((dwMajor < 9 || dwMinor != 0 || cLetter < 'b') && dwMajor < 10))
    {
        char szText[1024];
        FormatUiText(szText, sizeof(szText), "UILM_MSG_DETECTED_ABNORMAL_DIRECTX", "");
        if (MessageBox(szText, "Silkroad Online", MB_YESNO | MB_ICONHAND) != IDYES)
        {
            ::SendMessageA(m_hWnd, WM_DESTROY, 0, 0);
            return;
        }

        char szFile[256];
        _snprintf_s(szFile, sizeof(szFile), _TRUNCATE, "IEXPLORE.EXE");
        LString strUrl = GetRefLinkUrl(LINK_DIRECTX);
        HINSTANCE hResult = ShellExecuteA(NULL, "open", szFile, strUrl.c_str(), NULL,
                                          SW_SHOWNORMAL);
        if ((int)(INT_PTR)hResult < 32)
        {
            char szError[1024];
            _snprintf_s(szError, sizeof(szError), _TRUNCATE, "Explorer Execute Error (%d)", hResult);
            ::MessageBoxA(NULL, szError, "Silkroad Online", 0);
        }
        return;
    }

    // Tells the client that the launcher is ready; the handle stays open.
    CreateMutexA(NULL, FALSE, "Ready");
    if (GetLastError() == ERROR_ALREADY_EXISTS)
    {
        ::MessageBoxA(NULL, "Critical Error!! Mutex already created!!", "Silkroad Online",
                    MB_ICONHAND);
        ReleaseAll();
        theApp.ExitInstance();
        exit(0);
    }
    DrawBackground();
    m_btnStart.ShowWindow(SW_SHOW);
    ::InvalidateRect(m_hWnd, NULL, FALSE);
}

void CBSClientDlg::ReleaseAll()
{
    DestroyConfigWindow();
    CDivisionManager::GetInstance()->Release();
    CToolBarManager::GetInstance()->ReleaseButtons();
    if (m_bRunReplacer == TRUE)
    {
        RunReplacer();
        m_bRunReplacer = FALSE;
    }
    PostQuitMessage(0);

    DeleteMemDC(m_dcPatch);
    DeleteMemDC(m_dcBg);
    DeleteMemDC(m_dcBack);
    if (m_hLauncherMutex)
        CloseLauncherMutex(m_hLauncherMutex);

    for (DivisionVector::iterator it = m_vecDivisions.begin(); it != m_vecDivisions.end(); ++it)
    {
        DIVISION_INFO* pDivision = *it;
        if (pDivision)
            delete pDivision;
    }
    m_vecDivisions.erase(m_vecDivisions.begin(), m_vecDivisions.end());

    if (m_pReviewWnd)
    {
        m_pReviewWnd->ReleaseImages();
        if (m_pReviewWnd)
            delete m_pReviewWnd;
        m_pReviewWnd = NULL;
    }
}

void CBSClientDlg::RunReplacer()
{
    CString strPath = m_strClientPath;
    char szReplacer[1024];
    _snprintf_s(szReplacer, sizeof(szReplacer), _TRUNCATE, "%s\\Replacer.exe", strPath.GetBuffer(0));

    if (GetFileAttributesA(szReplacer) == INVALID_FILE_ATTRIBUTES)
    {
        ::MessageBoxA(NULL, GetUiText("UILM_MSG_NOTEXITS_REPLACERFILE").c_str(),
                    "Silkroad Online", MB_ICONHAND);
        return;
    }

    char* pszPath = strPath.GetBuffer(0);
    DWORD dwNewVersion = m_dwNewVersion;
    char szCommandLine[1024];
    _snprintf_s(szCommandLine, sizeof(szCommandLine), _TRUNCATE, "%s %s %d %ld %s", szReplacer, "Silkroad.exe",
            GetModuleHandleA(NULL), dwNewVersion, pszPath);

    STARTUPINFOA si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = 0;
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, szCommandLine, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
    {
        DWORD dwError = GetLastError();
        char szText[1024];
        FormatUiText(szText, sizeof(szText), "UILM_MSG_DETECTED_ABNORMAL_REPLACERFILE", "d",
                     dwError);
        ::MessageBoxA(NULL, szText, "Silkroad Online", MB_ICONHAND);
        return;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

void CBSClientDlg::SetLauncherMutex(HANDLE hMutex)
{
    m_hLauncherMutex = hMutex;
}

void CBSClientDlg::CloseLauncherMutex(HANDLE)
{
    if (m_hLauncherMutex)
    {
        CloseHandle(m_hLauncherMutex);
        m_hLauncherMutex = NULL;
    }
}

void CBSClientDlg::DestroyConfigWindow()
{
    m_DownloadMgr.Release();
    if (m_pConfigWindow)
        ::SendMessageA(m_pConfigWindow->m_hWnd, WM_DESTROY, 0, 0);
    if (m_pConfigWindow)
    {
        delete m_pConfigWindow;
        m_pConfigWindow = NULL;
    }
}

HCURSOR CBSClientDlg::OnQueryDragIcon()
{
    return (HCURSOR)m_hIcon;
}

void CBSClientDlg::OnBnClickedExit()
{
    // While downloading, the cancellation is acknowledged with CLIENT_WM_DOWNLOAD_CANCELED.
    if (g_pClientNet->IsConnecting() != 1 || !g_pClientNet->PostCancelDownload())
    {
        ReleaseAll();
        g_pClientNet->Shutdown();
    }
}

void CBSClientDlg::OnBnClickedHomepage()
{
    if (g_nServiceType == SERVICE_KOREA)
    {
        CDlgSelectHomePage dlg(NULL);
        dlg.DoModal();
        return;
    }
    OpenLinkInExplorer(LINK_HOMEPAGE);
}

BOOL CBSClientDlg::OnEraseBkgnd(CDC* pDC)
{
    DrawBackground();
    BitBlt(pDC->m_hDC, 0, 0, m_rcClient.right - m_rcClient.left,
           m_rcClient.bottom - m_rcClient.top, m_dcBack.GetSafeHdc(), 0, 0, SRCCOPY);
    return TRUE;
}

void CBSClientDlg::OnBnClickedStart()
{
    m_btnStart.ShowWindow(SW_HIDE);

    char szClient[MAX_PATH];
    _makepath_s(szClient, sizeof(szClient), NULL, m_strClientPath.GetBuffer(0), "sro_client", "exe");

    STARTUPINFOA si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = 0;

    // <client> <launcher window handle> /<content ID> <division> <gateway ID>
    char szWindow[16];
    _itoa((int)(INT_PTR)GetSafeHwnd(), szWindow, 10);
    char szCommandLine[1024];
    _snprintf_s(szCommandLine, sizeof(szCommandLine), _TRUNCATE, "%s %s /%d %d %d", szClient, szWindow, g_byContentID, g_byDivision,
            m_byGatewayID);

    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, szCommandLine, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
    {
        DWORD dwError = GetLastError();
        char szText[256];
        FormatUiText(szText, sizeof(szText), "UILM_MSG_FAILED_EXECUTE_CLIENT", "d", dwError);
        ::MessageBoxA(NULL, szText, "Silkroad Online", MB_ICONHAND);
        return;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

void CBSClientDlg::OnDestroy()
{
    CDialog::OnDestroy();
    ReleaseAll();
    EndDialog(1);
    PostQuitMessage(-1);
}

LRESULT CBSClientDlg::OnNcHitTest(CPoint)
{
    // The window is moved by dragging it anywhere.
    return HTCAPTION;
}

void CBSClientDlg::OnClose()
{
    CDialog::OnClose();
    ::PostMessageA(m_hWnd, WM_DESTROY, 0, 0);
}

BOOL CBSClientDlg::OnMouseWheel(UINT nFlags, short zDelta, CPoint pt)
{
    CArticleWindow* pArticles = m_ArticleMgr.GetWindow();
    if (pArticles)
        pArticles->OnMouseWheel(nFlags, zDelta, pt);
    return (BOOL)Default();
}

void CBSClientDlg::OnBnClickedOption()
{
    if (m_bReviewShown && g_nServiceType == SERVICE_KOREA)
        return;
    if (m_byCurPanel == PANEL_CONFIG)
        return;
    ShowPanel(PANEL_CONFIG);
    m_pConfigWindow->Refresh();
}

void CBSClientDlg::OnBnClickedGuide()
{
    OpenLinkInExplorer(LINK_GUIDE);
}

void CBSClientDlg::OnBnClickedMovie()
{
    OpenLinkInExplorer(LINK_MOVIE);
}

void CBSClientDlg::OnBnClickedDivision()
{
    if (g_byDivision < 0xFF && !::IsWindowVisible(m_btnStart.m_hWnd))
        return;
    CDivisionManager::GetInstance()->Show();
}

LRESULT CBSClientDlg::OnShowPanel(WPARAM wParam, LPARAM)
{
    ShowPanel((BYTE)wParam);
    return 0;
}

LRESULT CBSClientDlg::OnClosePanel(WPARAM wParam, LPARAM)
{
    HidePanel((BYTE)wParam);
    ShowPanel(PANEL_ARTICLE);
    return 0;
}

LRESULT CBSClientDlg::OnShowArticle(WPARAM wParam, LPARAM)
{
    if (wParam < 4)
    {
        ShowPanel(PANEL_ARTICLE);
        m_ArticleMgr.ShowArticle((BYTE)wParam);
    }
    return 0;
}

// The message is not handled, only given back.
LRESULT CBSClientDlg::OnUnhandledMsg(WPARAM wParam, LPARAM lParam)
{
    if (wParam == 0)
        g_pClientNet->ReleaseMsg((CMsg*)lParam);
    else
        ((ServerFramework::CMassiveMsg*)lParam)->Free();
    return 0;
}

LRESULT CBSClientDlg::OnPatchResult(WPARAM wParam, LPARAM lParam)
{
    char szText[1024];
    switch (wParam)
    {
    case 1:     // up to date
        CheckDirectX();
        break;

    case 2:     // patch needed, lParam the new version
    {
        m_byState = 1;
        ::InvalidateRect(m_hWnd, NULL, TRUE);
        ClientPatchFileList* pFiles = g_pClientNet->GetPatchFileList();
        BYTE byError = m_DownloadMgr.Start(this, (DWORD)lParam, m_strClientPath.GetBuffer(0),
                                           TRUE, pFiles);
        if (byError)
        {
            _snprintf_s(szText, sizeof(szText), _TRUNCATE, "Download Manager Init Failed with [ error_code = (%d)]", byError);
            ::MessageBoxA(NULL, szText, "Silkroad Online", MB_ICONHAND);
        }
        else
        {
            g_pClientNet->PostConnectDownload();
        }
        break;
    }

    case 3:
        FormatUiText(szText, sizeof(szText), "UILM_MSG_GATEWAY_NOT_IN_SERVICE", "s", "http://");
        ::MessageBoxA(NULL, szText, "Silkroad Online", MB_ICONEXCLAMATION);
        break;

    case 4:
        ::MessageBoxA(NULL, GetUiText("UILM_MSG_DETECTED_ABNORMAL_MODULE").c_str(), "WARNING",
                    MB_ICONHAND);
        break;

    case 5:     // patching disabled: offer the web page, then close
    {
        int nAnswer = ::MessageBoxA(NULL, GetUiText("UILM_MSG_DETECTED_PATCH_DIABLE").c_str(),
                                  "Silkroad Onlone", MB_YESNO | MB_ICONEXCLAMATION);
        if (nAnswer == IDYES)
        {
            char szFile[MAX_PATH];
            wsprintfA(szFile, "IEXPLORE.EXE");
            LString strUrl = GetRefLinkUrl(LINK_PATCH_DISABLED);
            if ((int)(INT_PTR)ShellExecuteA(NULL, "open", szFile, strUrl.c_str(), NULL,
                                            SW_SHOWNORMAL) < 32)
            {
                ::MessageBoxA(NULL, GetUiText("UILM_MSG_FAILED_EXECUTE_EXPLORER").c_str(),
                            "Silkroad Online", 0);
            }
        }
        OnDestroy();
        break;
    }
    }
    return 0;
}

LRESULT CBSClientDlg::OnNotices(WPARAM, LPARAM)
{
    if (m_bReviewShown)
        return 0;

    ClientNoticeVector* pNotices = g_pClientNet->GetNotices();
    m_ArticleMgr.SetNotices(pNotices);
    if (pNotices->size())
    {
        ShowPanel(PANEL_ARTICLE);
        m_ArticleMgr.ShowArticle(0);
    }
    return 0;
}

LRESULT CBSClientDlg::OnDownloadStart(WPARAM, LPARAM)
{
    m_DownloadMgr.ShowDownloadWindow();
    m_byState = 2;
    ::InvalidateRect(m_hWnd, NULL, TRUE);
    return 0;
}

LRESULT CBSClientDlg::OnFileReceived(WPARAM, LPARAM lParam)
{
    m_DownloadMgr.AddReceivedFile((CLIENT_PATCH_FILE*)lParam);
    return 0;
}

LRESULT CBSClientDlg::OnDownloadProgress(WPARAM wParam, LPARAM lParam)
{
    m_DownloadMgr.UpdateProgress(wParam, (CLIENTNET_SHARED*)lParam);
    return 0;
}

LRESULT CBSClientDlg::OnDownloadDone(WPARAM, LPARAM lParam)
{
    m_DownloadMgr.FinishDownload();
    m_bRunReplacer = TRUE;
    m_dwNewVersion = (DWORD)lParam;
    OnBnClickedExit();
    return 0;
}

// ReleaseAll posts the quit message; MFC runs ExitInstance when the message loop ends.
LRESULT CBSClientDlg::OnDownloadError(WPARAM wParam, LPARAM)
{
    char szText[256];
    FormatUiText(szText, sizeof(szText), "UILM_MSG_FAILED_PATCH", "d", wParam);
    ::MessageBoxA(NULL, szText, "Silkroad Online", MB_ICONHAND);
    ReleaseAll();
    return 0;
}

LRESULT CBSClientDlg::OnDownloadCanceled(WPARAM, LPARAM)
{
    ReleaseAll();
    g_pClientNet->Shutdown();
    return 0;
}

LRESULT CBSClientDlg::OnDivisionSelected(WPARAM, LPARAM)
{
    if (!g_pClientNet->IsConnecting())
        Connect();
    return 0;
}

void CBSClientDlg::OnTimer(UINT_PTR nIDEvent)
{
    if (g_nServiceType == SERVICE_KOREA)
    {
        if (m_pReviewWnd)
        {
            if (nIDEvent == TIMER_REVIEW_CLOSE)
            {
                m_pReviewWnd->ReleaseImages();
                if (m_pReviewWnd)
                    delete m_pReviewWnd;
                m_pReviewWnd = NULL;
                ::KillTimer(m_hWnd, TIMER_REVIEW_CLOSE);
                m_btnHomepage.ShowWindow(SW_SHOW);
                if (g_ToolBarManager.GetButton(0))
                    g_ToolBarManager.GetButton(0)->ShowWindow(SW_SHOW);
                m_bReviewShown = FALSE;
                OnNotices(0, 0);
                ::InvalidateRect(m_hWnd, NULL, TRUE);
            }
        }
        else if (nIDEvent == TIMER_REVIEW_SHOW)
        {
            ShowReviewWindow();
        }
    }
    CDialog::OnTimer(nIDEvent);
}

LString GetJoymaxRegistryKey()
{
    LString strKey;
    strKey.assign("SOFTWARE\\Joymax\\", 16);
    strKey.append(g_strServiceName, 0, LString::npos);
    return strKey;
}
