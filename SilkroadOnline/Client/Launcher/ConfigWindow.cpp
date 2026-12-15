#include "Launcher/StdAfx.h"

#include "Launcher/ConfigWindow.h"

#include <stdlib.h>
#include <string.h>

#include "Launcher/BSClientApp.h"
#include "Launcher/BSClientDlg.h"
#include "Launcher/BitmapCheckButton.h"
#include "GFXFileManager/GFXFileManager.h"
#include "Launcher/ImageResource.h"
#include "Launcher/ImgComboBox.h"
#include "Launcher/LauncherConfig.h"
#include "Launcher/MemDC.h"
#include "Launcher/TextParser.h"
#include "Launcher/TextStringManager.h"

ConfigResolutionVector g_vecResolutions;

namespace
{
    // Elements of launcher\refresources.txt (the controls' y is relative to the main window;
    // the panel starts 100 pixels lower).
    enum
    {
        REF_CONFIG_WINDOW       = 6,
        REF_COMBO_RESOLUTION    = 1100,
        REF_COMBO_BRIGHT        = 1101,
        REF_BTN_MODE1           = 1102,
        REF_BTN_MODE2           = 1103,
        REF_COMBO_GRAPHIC       = 1104,
        REF_COMBO_GRAPHIC2      = 1105,
        REF_COMBO_LANGUAGE      = 1106,
        REF_BTN_SOUND_ON        = 1107,
        REF_BTN_SOUND_OFF       = 1108,
        REF_BTN_OK              = 1109,
        REF_LABEL_RESOLUTION    = 2100,
        REF_LABEL_BRIGHT        = 2101,
        REF_LABEL_GRAPHIC       = 2102,
        REF_LABEL_GRAPHIC2      = 2103,
        REF_LABEL_LANGUAGE      = 2104,
        REF_LABEL_SOUND         = 2105,
        REF_LABEL_SOUND_ON      = 2106,
        REF_LABEL_SOUND_OFF     = 2107,
        REF_OPTION_IMAGE        = 3004,
        PANEL_Y_OFFSET          = 100,
    };

    // IDs of the controls CreateControls creates.
    enum
    {
        ID_SOUND_ON     = 1,
        ID_SOUND_OFF    = 2,
        ID_RESOLUTION   = 3,
        ID_BRIGHT       = 5,
        ID_LANGUAGE     = 6,
        ID_MODE1        = 7,
        ID_MODE2        = 8,
        ID_GRAPHIC      = 9,
        ID_GRAPHIC2     = 10,
    };

    const DWORD CHECK_BUTTON_STYLE = WS_CHILD | WS_VISIBLE | BS_OWNERDRAW;
    const DWORD COMBO_BOX_STYLE = WS_CHILD | WS_VISIBLE | WS_VSCROLL | CBS_DROPDOWNLIST;

    const char* const CHECK_BUTTON_IMAGE = "\\Launcher\\soundbox.dat";
    const char* const COMBO_BOX_IMAGE = "\\Launcher\\config_box_02.dat";
    const char* const COMBO_BUTTON_IMAGE = "\\Launcher\\new_scroll_down.dat";

    struct RESOLUTION_ENTRY
    {
        int         nWidth;
        int         nHeight;
        const char* pszText;
    };

    // The resolutions in list order (g_vecResolutions and the combo box).
    const RESOLUTION_ENTRY RESOLUTIONS[] =
    {
        { 800, 600, "800  * 600" },
        { 1024, 768, "1024 * 768" },
        { 1152, 864, "1152 * 864" },
        { 1280, 1024, "1280 * 1024" },
        { 1600, 1200, "1600 * 1200" },
        { 1280, 768, "1280 * 768" },
        { 1440, 900, "1440 * 900" },
        { 1600, 900, "1600 * 900" },
        { 1680, 1050, "1680 * 1050" },
        { 1920, 1080, "1920 * 1080" },
        { 1920, 1200, "1920 * 1200" },
    };

    const char* const GRAPHIC_TEXTS[] =
    {
        "UIIT_STT_LOW",
        "UIIT_STT_MIDDLE",
        "UIIT_STT_HIGH",
        "UIIT_STT_GRAPHIC_QUALITY_CONTROL_WAR",
        "UILM_TEXT_CONFIG_GRAPHIC_USER_DEF",
    };

    const char* const BRIGHT_TEXTS[] =
    {
        "UILM_TEXT_BRIGHT_FIRST",
        "UILM_TEXT_BRIGHT_SECOND",
        "UILM_TEXT_BRIGHT_THIRD",
        "UILM_TEXT_BRIGHT_FORTH",
        "UILM_TEXT_BRIGHT_FIFTH",
    };

    struct LABEL_ENTRY
    {
        int         nRefID;
        const char* pszKey;
        bool        bGlobalOnly;
    };

    // The labels DrawLabels draws, in drawing order.
    const LABEL_ENTRY LABELS[] =
    {
        { REF_LABEL_RESOLUTION, "UILM_TEXT_RESOLUTION", false },
        { REF_LABEL_GRAPHIC, "UIIT_STT_GRAPHIC_QUALITY_CONTROL1", false },
        { REF_LABEL_GRAPHIC2, "UIIT_STT_GRAPHIC_QUALITY_CONTROL2", false },
        { REF_LABEL_BRIGHT, "UILM_TEXT_BRIGHT", false },
        { REF_LABEL_LANGUAGE, "UILM_TEXT_MANY_LANGUAGES_SUPPORT", true },
        { REF_LABEL_SOUND, "UILM_TEXT_SOUND", false },
        { REF_LABEL_SOUND_ON, "UILM_TEXT_TURN_ON", false },
        { REF_LABEL_SOUND_OFF, "UILM_TEXT_TURN_OFF", false },
    };

    // A control or label rectangle of the panel.
    CRect GetPanelRect(int nRefID)
    {
        REF_RECT ref = GetRefRect(nRefID);
        int nTop = ref.nY - PANEL_Y_OFFSET;
        return CRect(ref.nX, nTop, ref.nX + ref.nWidth, nTop + ref.nHeight);
    }

    // Text of a textuisystem.txt key, converted for display.
    LString GetDisplayText(const char* pszKey)
    {
        return g_TextStringManager.ConvertText(g_TextStringManager.GetText(pszKey).c_str());
    }

    LString GetSettingsPath()
    {
        return LString(g_szLauncherDir) + LString("\\silkcfg.dat");
    }

    int GetCurSel(CWnd* pCombo, int nDefault)
    {
        if (::SendMessageA(pCombo->m_hWnd, CB_GETCURSEL, 0, 0) >= 0)
            return (int)::SendMessageA(pCombo->m_hWnd, CB_GETCURSEL, 0, 0);
        return nDefault;
    }
}

CConfigWindow::CConfigWindow(CWnd* pParent)
    : CDialog(CConfigWindow::IDD, pParent)
{
    m_dw188 = 1;
    m_bChanged = 0;
    m_nWidth = 1024;
    m_nHeight = 768;
    m_byGraphic = 2;
    m_byBright = 2;
    m_bSound = 1;
    m_byLanguage = 0;
    m_byGraphic2 = 2;
    m_byMode = 1;
    m_pOldBitmapBack = NULL;
    m_pOldBitmapBg = NULL;
    m_pResolution = NULL;
    m_pGraphic = NULL;
    m_pBright = NULL;
    m_pLanguage = NULL;

    if (g_vecResolutions.empty())
    {
        for (size_t i = 0; i < sizeof(RESOLUTIONS) / sizeof(RESOLUTIONS[0]); ++i)
        {
            CONFIG_RESOLUTION resolution;
            resolution.nWidth = RESOLUTIONS[i].nWidth;
            resolution.nHeight = RESOLUTIONS[i].nHeight;
            g_vecResolutions.push_back(resolution);
        }
    }
    m_dwFileVersion = 3;
}

void CConfigWindow::DoDataExchange(CDataExchange* pDX)
{
    DDX_Control(pDX, IDC_CONFIG_OK, m_btnOK);
}

BEGIN_MESSAGE_MAP(CConfigWindow, CDialog)
    ON_WM_ERASEBKGND()
    ON_WM_DESTROY()
    ON_BN_CLICKED(IDC_CONFIG_OK, &CConfigWindow::OnBnClickedOK)
    ON_WM_PAINT()
END_MESSAGE_MAP()

BOOL CConfigWindow::OnInitDialog()
{
    CDialog::OnInitDialog();
    Init();
    return TRUE;
}

void CConfigWindow::Init()
{
    if (g_nServiceType == SERVICE_GLOBAL)
        LoadLanguages();
    ::GetClientRect(m_hWnd, &m_rcClient);

    LString strFace;
    strFace.assign(g_TextStringManager.GetText("UIC_STT_FONTNAME"), 0, LString::npos);
    m_hFont = CreateFontA(12, 6, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, 0,
                          VARIABLE_PITCH, strFace.c_str());
    m_font.Attach(CreateFontA(12, 6, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0,
                              0, VARIABLE_PITCH, strFace.c_str()));

    CreateControls();
    CreateBackBuffers();
    DrawLabels();
    if (!Load())
    {
        m_bChanged = 1;
        if (g_nServiceType == SERVICE_GLOBAL)
        {
            m_byGraphic = 0;
            m_byLanguage = 4;
        }
        Save();
    }
}

void CConfigWindow::Refresh()
{
    m_bChanged = 0;
    m_byLanguage = 0;
    m_dw188 = 1;
    m_nWidth = 1024;
    m_nHeight = 768;
    m_byGraphic = 2;
    m_byBright = 2;
    m_bSound = 1;
    m_byGraphic2 = 2;
    m_byMode = 1;
    if (!Load())
    {
        m_bChanged = 1;
        Save();
        Load();
    }
    UpdateControls();
    DrawLabels();
}

void CConfigWindow::LoadLanguages()
{
    char szClient[MAX_PATH];
    memset(szClient, 0, sizeof(szClient));
    if (g_byContentID == 1)
        strcpy_s(szClient, sizeof(szClient), "Silkroad_TestIn");
    else if (g_byContentID == 6)
        strcpy_s(szClient, sizeof(szClient), "Silkroad_TestExt");
    else
        strcpy_s(szClient, sizeof(szClient), "Silkroad");

    char szPath[MAX_PATH];
    _makepath_s(szPath, sizeof(szPath), NULL, "server_dep", szClient, NULL);
    _makepath_s(szPath, sizeof(szPath), NULL, szPath, "TextData\\manylanguage", "txt");

    IFileManager* pMedia = theApp.m_pMediaPk2;
    HANDLE hPackFile = NULL;
    HANDLE hFile = NULL;
    DWORD dwSize;
    if (pMedia)
    {
        hPackFile = pMedia->Open(szPath, GENERIC_READ, 0);
        if (hPackFile == INVALID_HANDLE_VALUE)
            return;
        dwSize = pMedia->GetFileSize(hPackFile, NULL);
    }
    else
    {
        hFile = CreateFileA(szPath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                            FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE)
            return;
        dwSize = ::GetFileSize(hFile, NULL);
    }

    // UTF-16 with byte order mark.
    WCHAR* pwszText = (WCHAR*)operator new(dwSize);
    DWORD dwRead;
    if (pMedia)
    {
        pMedia->Read(hPackFile, pwszText, dwSize, &dwRead);
        pMedia->Close(hPackFile);
    }
    else
    {
        ReadFile(hFile, pwszText, dwSize, &dwRead, NULL);
        CloseHandle(hFile);
    }

    int nChars = (int)(dwSize >> 1) - 1;
    int nLength = WideCharToMultiByte(CP_ACP, 0, pwszText + 1, nChars, NULL, 0, NULL, NULL);
    char* pszText = (char*)operator new(nLength + 1);
    WideCharToMultiByte(CP_ACP, 0, pwszText + 1, nChars, pszText, nLength, NULL, NULL);
    pszText[nLength] = 0;
    operator delete(pwszText);

    // One language ID per line.
    CTextParser parser(pszText, nLength, false, FALSE);
    LString strToken;
    TEXT_SEPARATORS separators;
    separators.Add(0, 0);
    separators.Add('\t', 0);
    separators.Add('\r', 0);
    for (CTextLine* pLine = parser.NextLine(); pLine; pLine = parser.NextLine())
    {
        pLine->GetToken(&strToken, &separators, true, false);
        if (strToken.size() == 0)
            break;
        int nID = atol(strToken.c_str());
        m_vecLanguages.push_back(nID);
    }
    operator delete(pszText);
}

CBitmapCheckButton* CConfigWindow::CreateCheckButton(int nRefID, UINT nID)
{
    CRect rc = GetPanelRect(nRefID);
    CBitmapCheckButton* pButton = new CBitmapCheckButton;
    pButton->Create(NULL, CHECK_BUTTON_STYLE, rc, this, nID);
    pButton->m_pszImage = CHECK_BUTTON_IMAGE;
    return pButton;
}

CImgComboBox* CConfigWindow::CreateComboBox(int nRefID, UINT nID)
{
    CRect rc = GetPanelRect(nRefID);
    CImgComboBox* pCombo = new CImgComboBox;
    pCombo->Create(COMBO_BOX_STYLE, rc, this, nID);
    pCombo->LoadImages(COMBO_BOX_IMAGE, COMBO_BUTTON_IMAGE);
    pCombo->SetItemFont(&m_font);
    pCombo->OffsetItemRect(0, -4);
    pCombo->OffsetListRect(0, 4);
    return pCombo;
}

void CConfigWindow::AddComboText(CImgComboBox* pCombo, const char* pszText)
{
    ::SendMessageA(pCombo->m_hWnd, CB_ADDSTRING, (WPARAM)-1, (LPARAM)pszText);
}

void CConfigWindow::CreateControls()
{
    m_btnOK.LoadButtonImage("\\Launcher\\ok.dat", 0, 0, 7);
    CRect rcOK = GetPanelRect(REF_BTN_OK);
    m_btnOK.MoveWindow(rcOK.left, rcOK.top, rcOK.right - rcOK.left, rcOK.bottom - rcOK.top,
                       TRUE);

    m_pSoundOn = CreateCheckButton(REF_BTN_SOUND_ON, ID_SOUND_ON);
    m_pSoundOff = CreateCheckButton(REF_BTN_SOUND_OFF, ID_SOUND_OFF);
    m_pSoundOn->AddToGroup(m_pSoundOff);
    m_pSoundOff->AddToGroup(m_pSoundOn);

    m_pResolution = CreateComboBox(REF_COMBO_RESOLUTION, ID_RESOLUTION);
    for (size_t i = 0; i < sizeof(RESOLUTIONS) / sizeof(RESOLUTIONS[0]); ++i)
        AddComboText(m_pResolution, RESOLUTIONS[i].pszText);

    m_pMode1 = CreateCheckButton(REF_BTN_MODE1, ID_MODE1);
    m_pMode2 = CreateCheckButton(REF_BTN_MODE2, ID_MODE2);
    m_pMode1->AddToGroup(m_pMode2);
    m_pMode2->AddToGroup(m_pMode1);

    m_pGraphic = CreateComboBox(REF_COMBO_GRAPHIC, ID_GRAPHIC);
    for (size_t i = 0; i < sizeof(GRAPHIC_TEXTS) / sizeof(GRAPHIC_TEXTS[0]); ++i)
        AddComboText(m_pGraphic, GetDisplayText(GRAPHIC_TEXTS[i]).c_str());

    m_pGraphic2 = CreateComboBox(REF_COMBO_GRAPHIC2, ID_GRAPHIC2);
    for (size_t i = 0; i < sizeof(GRAPHIC_TEXTS) / sizeof(GRAPHIC_TEXTS[0]); ++i)
        AddComboText(m_pGraphic2, GetDisplayText(GRAPHIC_TEXTS[i]).c_str());

    m_pBright = CreateComboBox(REF_COMBO_BRIGHT, ID_BRIGHT);
    for (size_t i = 0; i < sizeof(BRIGHT_TEXTS) / sizeof(BRIGHT_TEXTS[0]); ++i)
        AddComboText(m_pBright, GetDisplayText(BRIGHT_TEXTS[i]).c_str());

    if (g_nServiceType != SERVICE_GLOBAL)
        return;

    // "UILM_TEXT_MANY_LANGUAGES_SUPPORT_<language ID>" for every language of
    // manylanguage.txt.
    m_pLanguage = CreateComboBox(REF_COMBO_LANGUAGE, ID_LANGUAGE);
    for (size_t i = 0; i < m_vecLanguages.size(); ++i)
    {
        char szID[10] = { 0 };
        _itoa(m_vecLanguages.at(i), szID, 10);
        LString strKey("UILM_TEXT_MANY_LANGUAGES_SUPPORT_", 33);
        strKey.append(szID, strlen(szID));
        LString strText = g_TextStringManager.ConvertText(
            g_TextStringManager.GetText(strKey).c_str());
        AddComboText(m_pLanguage, strText.c_str());
    }
}

void CConfigWindow::CreateBackBuffers()
{
    CDC* pDC = CDC::FromHandle(::GetDC(m_hWnd));
    m_pOldBitmapBack = CreateBufferDC(m_dcBack, pDC->GetSafeHdc(),
                                      m_rcClient.right - m_rcClient.left,
                                      m_rcClient.bottom - m_rcClient.top);
    m_dcBack.SetBkMode(TRANSPARENT);
    m_dcBack.SetTextColor(RGB(0, 0, 0));

    m_pOldBitmapBg = CreateImageDC(m_dcBg, pDC->m_hDC,
                                   g_byBackgroundType ? "\\Launcher_Europe\\bg_5.dat"
                                                      : "\\Launcher_Europe\\bg_4.dat");

    // The panel's frame image goes into the background at the panel's position.
    CDC dcImage;
    dcImage.Attach(CreateCompatibleDC(pDC->m_hDC));
    CBitmap bmImage;
    GetImageBitmap("\\Launcher\\window_option.dat", &bmImage);
    CBitmap* pOldImage = dcImage.SelectObject(&bmImage);
    REF_RECT refImage = GetRefRect(REF_OPTION_IMAGE);
    REF_RECT refPanel = GetRefRect(REF_CONFIG_WINDOW);
    BitBlt(m_dcBg.m_hDC, refPanel.nX, refPanel.nY, refImage.nWidth, refImage.nHeight,
           dcImage.m_hDC, 0, 0, SRCCOPY);
    dcImage.SelectObject(pOldImage);
    bmImage.DeleteObject();
    dcImage.DeleteDC();

    m_dcBg.SetBkMode(TRANSPARENT);
    ::ReleaseDC(m_hWnd, pDC->m_hDC);
}

void CConfigWindow::DrawLabels()
{
    REF_RECT refPanel = GetRefRect(REF_CONFIG_WINDOW);
    BitBlt(m_dcBack.m_hDC, 0, 0, m_rcClient.right - m_rcClient.left,
           m_rcClient.bottom - m_rcClient.top, m_dcBg.GetSafeHdc(), refPanel.nX, refPanel.nY,
           SRCCOPY);
    // The previous font is kept but never selected back.
    m_hOldFont = m_hFont ? SelectObject(m_dcBack.m_hDC, m_hFont) : NULL;
    m_dcBack.SetTextColor(RGB(255, 255, 255));

    for (size_t i = 0; i < sizeof(LABELS) / sizeof(LABELS[0]); ++i)
    {
        if (LABELS[i].bGlobalOnly && g_nServiceType != SERVICE_GLOBAL)
            continue;
        CRect rc = GetPanelRect(LABELS[i].nRefID);
        CString strText(GetDisplayText(LABELS[i].pszKey).c_str());
        m_dcBack.DrawText(strText, strText.GetLength(), &rc, 0);
    }
}

void CConfigWindow::UpdateControls()
{
    size_t nResolution = 0;
    for (; nResolution < g_vecResolutions.size(); ++nResolution)
    {
        if (g_vecResolutions[nResolution].nWidth == m_nWidth
            && g_vecResolutions[nResolution].nHeight == m_nHeight)
        {
            break;
        }
    }
    if (nResolution >= g_vecResolutions.size())
        nResolution = 1;
    ::SendMessageA(m_pResolution->m_hWnd, CB_SETCURSEL, nResolution, 0);
    ::SendMessageA(m_pBright->m_hWnd, CB_SETCURSEL, m_byBright, 0);
    ::SendMessageA(m_pGraphic->m_hWnd, CB_SETCURSEL, m_byGraphic, 0);
    ::SendMessageA(m_pGraphic2->m_hWnd, CB_SETCURSEL, m_byGraphic2, 0);

    if (m_byMode == 1)
        m_pMode1->Check();
    else if (m_byMode == 2)
        m_pMode2->Check();

    if (m_pLanguage)
    {
        // The last entry with the language ID.
        size_t nLanguage = 0;
        for (size_t i = 0; i < m_vecLanguages.size(); ++i)
        {
            if (m_vecLanguages.at(i) == m_byLanguage)
                nLanguage = i;
        }
        ::SendMessageA(m_pLanguage->m_hWnd, CB_SETCURSEL, nLanguage, 0);
    }

    if (m_bSound)
        m_pSoundOn->Check();
    else
        m_pSoundOff->Check();
}

bool CConfigWindow::Load()
{
    LString strPath = GetSettingsPath();
    HANDLE hFile = CreateFileA(strPath.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
        return false;

    DWORD dwRead;
    DWORD dwVersion;
    ReadFile(hFile, &dwVersion, 4, &dwRead, NULL);
    if (dwVersion == 1)
    {
        // Version 1 is read as one block over m_dw188 .. m_bSound.
        ReadFile(hFile, &m_dw188, 16, &dwRead, NULL);
    }
    else
    {
        if (dwVersion >= 4)
        {
            CloseHandle(hFile);
            return false;
        }
        ReadFile(hFile, &m_dw188, 4, &dwRead, NULL);
        ReadFile(hFile, &m_nWidth, 4, &dwRead, NULL);
        ReadFile(hFile, &m_nHeight, 4, &dwRead, NULL);
        ReadFile(hFile, &m_byGraphic, 1, &dwRead, NULL);
        ReadFile(hFile, &m_byBright, 1, &dwRead, NULL);
        ReadFile(hFile, &m_bChanged, 1, &dwRead, NULL);
        ReadFile(hFile, &m_bSound, 1, &dwRead, NULL);
        ReadFile(hFile, &m_byLanguage, 1, &dwRead, NULL);
        if (dwVersion == 3)
        {
            ReadFile(hFile, &m_byGraphic2, 1, &dwRead, NULL);
            ReadFile(hFile, &m_byMode, 1, &dwRead, NULL);
        }
    }
    CloseHandle(hFile);
    return true;
}

bool CConfigWindow::Save()
{
    LString strPath = GetSettingsPath();
    HANDLE hFile = CreateFileA(strPath.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
        return false;

    DWORD dwWritten;
    DWORD dwVersion = m_dwFileVersion;
    WriteFile(hFile, &dwVersion, 4, &dwWritten, NULL);
    WriteFile(hFile, &m_dw188, 4, &dwWritten, NULL);
    WriteFile(hFile, &m_nWidth, 4, &dwWritten, NULL);
    WriteFile(hFile, &m_nHeight, 4, &dwWritten, NULL);
    WriteFile(hFile, &m_byGraphic, 1, &dwWritten, NULL);
    WriteFile(hFile, &m_byBright, 1, &dwWritten, NULL);
    WriteFile(hFile, &m_bChanged, 1, &dwWritten, NULL);
    WriteFile(hFile, &m_bSound, 1, &dwWritten, NULL);
    WriteFile(hFile, &m_byLanguage, 1, &dwWritten, NULL);
    WriteFile(hFile, &m_byGraphic2, 1, &dwWritten, NULL);
    WriteFile(hFile, &m_byMode, 1, &dwWritten, NULL);
    CloseHandle(hFile);
    return true;
}

BOOL CConfigWindow::OnEraseBkgnd(CDC* pDC)
{
    BitBlt(pDC->m_hDC, 0, 0, m_rcClient.right - m_rcClient.left,
           m_rcClient.bottom - m_rcClient.top, m_dcBack.GetSafeHdc(), 0, 0, SRCCOPY);
    return TRUE;
}

void CConfigWindow::OnDestroy()
{
    CDialog::OnDestroy();
    DeleteObject(m_hFont);
    m_bmp14C.DeleteObject();
    m_bmp15C.DeleteObject();
    m_bmp154.DeleteObject();
    DeleteMemDC(m_dcBack);
    DeleteMemDC(m_dcBg);
    DeleteWindowObject(m_pSoundOn);
    DeleteWindowObject(m_pSoundOff);
    DeleteWindowObject(m_pResolution);
    DeleteWindowObject(m_pGraphic);
    DeleteWindowObject(m_pBright);
    DeleteWindowObject(m_pLanguage);
    DeleteWindowObject(m_pGraphic2);
    DeleteWindowObject(m_pMode1);
    DeleteWindowObject(m_pMode2);
}

void CConfigWindow::OnBnClickedOK()
{
    int nResolution = GetCurSel(m_pResolution, 1);
    if ((size_t)nResolution >= g_vecResolutions.size())
        nResolution = 1;
    const CONFIG_RESOLUTION& resolution = g_vecResolutions.at(nResolution);
    int nWidth = resolution.nWidth;
    int nHeight = resolution.nHeight;

    int nGraphic = GetCurSel(m_pGraphic, 0);
    int nBright = GetCurSel(m_pBright, 0);
    BYTE bSound = m_pSoundOn->IsChecked();
    if (m_nWidth != nWidth || m_nHeight != nHeight || m_byGraphic != nGraphic
        || m_byBright != nBright || m_bSound != bSound)
    {
        m_bChanged = 1;
    }
    m_byBright = (BYTE)nBright;
    m_nWidth = nWidth;
    m_nHeight = nHeight;
    m_bSound = bSound;

    int nGraphic2 = GetCurSel(m_pGraphic2, 0);
    BYTE byMode = (BYTE)((m_pMode1->IsChecked() != 1) + 1);
    if (m_byGraphic2 != nGraphic2 || m_byMode != byMode)
        m_bChanged = 1;
    m_byGraphic = (BYTE)nGraphic;
    m_byGraphic2 = (BYTE)nGraphic2;
    m_byMode = byMode;
    // Set in any case, which makes the comparisons above moot.
    m_bChanged = 1;

    if (g_nServiceType == SERVICE_GLOBAL)
    {
        int nLanguage = GetCurSel(m_pLanguage, 0);
        m_byLanguage = (BYTE)m_vecLanguages.at(nLanguage);
    }

    Save();
    CWnd* pParent = CWnd::FromHandle(::GetParent(m_hWnd));
    ::PostMessageA(pParent ? pParent->m_hWnd : NULL, LAUNCHER_WM_CLOSE_PANEL, PANEL_CONFIG, 0);
}

void CConfigWindow::OnPaint()
{
    CPaintDC dc(this);
    BitBlt(dc.m_hDC, 0, 0, m_rcClient.right, m_rcClient.bottom, m_dcBack.GetSafeHdc(), 0, 0,
           SRCCOPY);
}
