#include "Launcher/StdAfx.h"

#include "Launcher/DivisionInfoButton.h"

#include <stdio.h>
#include <string.h>

#include "Launcher/BSClientDlg.h"
#include "Launcher/DivisionStatus.h"
#include "Launcher/LauncherConfig.h"
#include "Launcher/MemDC.h"
#include "Launcher/TextStringManager.h"

namespace
{
    // Rows of the background image: one per button, 21 pixels apart from y 50, x 3.
    enum
    {
        BG_ROW_X        = 3,
        BG_ROW_Y        = 50,
        BG_ROW_HEIGHT   = 21,
    };

    // Elements of launcher\refresources.txt.
    enum
    {
        REF_DIVISION_LIST       = 9,
        REF_DIVISION_NAME       = 2011,
        REF_DIVISION_PING       = 2012,
        REF_DIVISION_ADVICE     = 2013,
    };

    // A division is recommended with a ping from 1 to under 500 ms; from 100000 it is "N/A".
    const float PING_MIN_RECOMMENDED    = 1.0f;
    const double PING_MAX_RECOMMENDED   = 500.0;
    const float PING_NO_ANSWER          = 100000.0f;
}

CDivisionInfoButton::CDivisionInfoButton(BYTE byIndex, DIVISION_STATUS* pStatus)
{
    m_byIndex = byIndex;
    m_pStatus = pStatus;
    m_bSelected = FALSE;
    m_bHover = FALSE;
    m_bTracking = FALSE;
}

BEGIN_MESSAGE_MAP(CDivisionInfoButton, CButton)
    ON_WM_MOUSEMOVE()
    ON_MESSAGE(WM_MOUSELEAVE, &CDivisionInfoButton::OnMouseLeave)
    ON_MESSAGE(WM_MOUSEHOVER, &CDivisionInfoButton::OnMouseHover)
    ON_CONTROL_REFLECT(BN_CLICKED, &CDivisionInfoButton::OnBnClicked)
    ON_WM_CREATE()
    ON_WM_CLOSE()
    ON_MESSAGE(DIVISION_WM_SELECT, &CDivisionInfoButton::OnSelect)
    ON_MESSAGE(DIVISION_WM_DESELECT, &CDivisionInfoButton::OnDeselect)
    ON_MESSAGE(DIVISION_WM_REDRAW, &CDivisionInfoButton::OnRedraw)
END_MESSAGE_MAP()

void CDivisionInfoButton::CreateBackBuffers()
{
    ::GetClientRect(m_hWnd, &m_rcClient);
    CDC* pDC = CDC::FromHandle(::GetDC(m_hWnd));
    m_pOldBitmapBack = CreateBufferDC(m_dcBack, pDC->GetSafeHdc(),
                                      m_rcClient.right - m_rcClient.left,
                                      m_rcClient.bottom - m_rcClient.top);

    // The previous bitmap of the background DC is not kept.
    const char* pszBg;
    if (g_byBackgroundType == 0)
        pszBg = "\\Launcher\\bg_division_1.dat";
    else if (g_byBackgroundType == 1)
        pszBg = "\\Launcher\\bg_division_2.dat";
    else
        pszBg = "\\Launcher\\bg_division_3.dat";
    CreateImageDC(m_dcBg, pDC->m_hDC, pszBg);

    m_pOldBitmapSelect = CreateImageDC(m_dcSelect, pDC->m_hDC, "\\Launcher\\division_select.dat");
    m_hFont = CreateFontA(12, 6, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, 0,
                          VARIABLE_PITCH, "");
    m_hOldFont = NULL;
    ::ReleaseDC(m_hWnd, pDC->m_hDC);
}

BOOL CDivisionInfoButton::DrawBackground()
{
    int nWidth = m_rcClient.right - m_rcClient.left;
    int nHeight = m_rcClient.bottom - m_rcClient.top;
    PatBlt(m_dcBack.m_hDC, 0, 0, nWidth, nHeight, WHITENESS);
    return BitBlt(m_dcBack.m_hDC, 0, 0, nWidth, nHeight, m_dcBg.GetSafeHdc(), BG_ROW_X,
                  BG_ROW_HEIGHT * m_byIndex + BG_ROW_Y, SRCCOPY);
}

void CDivisionInfoButton::DrawItem(LPDRAWITEMSTRUCT lpDrawItemStruct)
{
    // The list's rectangle is fetched and not used.
    GetRefRect(REF_DIVISION_LIST);

    HDC hDC = lpDrawItemStruct->hDC;
    BitBlt(hDC, 0, 0, m_rcClient.right - m_rcClient.left, m_rcClient.bottom - m_rcClient.top,
           m_dcBack.m_hDC, 0, 0, SRCCOPY);
    SetBkMode(hDC, TRANSPARENT);
    SetTextColor(hDC, RGB(255, 255, 255));
    m_hOldFont = SelectObject(hDC, m_hFont);
    SetTextColor(hDC, RGB(255, 255, 255));

    WORD wNameLength = (WORD)m_pStatus->strName.size();
    LString strRecommended = g_TextStringManager.GetText("UILM_STT_DIVISION_RECOMMENDATION");
    LString strNotRecommended =
        g_TextStringManager.GetText("UILM_STT_DIVISION_NOT_RECOMMENDATION");

    // Name, ping (right aligned at the element's width) and recommendation, each from its
    // element's x.
    REF_RECT ref = GetRefRect(REF_DIVISION_NAME);
    RECT rc;
    rc.left = ref.nX;
    rc.top = m_rcClient.top;
    rc.right = m_rcClient.right - m_rcClient.left;
    rc.bottom = m_rcClient.bottom;
    DrawTextA(hDC, m_pStatus->strName.c_str(), wNameLength, &rc, DT_SINGLELINE | DT_VCENTER);

    ref = GetRefRect(REF_DIVISION_PING);
    char szPing[64];
    if (m_pStatus->fPing >= PING_NO_ANSWER)
        _snprintf_s(szPing, sizeof(szPing), _TRUNCATE, "N/A");
    else
        _snprintf_s(szPing, sizeof(szPing), _TRUNCATE, "%d ms", (int)m_pStatus->fPing);
    rc.left = ref.nX;
    rc.top = m_rcClient.top;
    rc.right = ref.nWidth;
    rc.bottom = m_rcClient.bottom;
    DrawTextA(hDC, szPing, (WORD)strlen(szPing), &rc, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);

    ref = GetRefRect(REF_DIVISION_ADVICE);
    const LString* pstrAdvice;
    if (m_pStatus->fPing >= PING_MIN_RECOMMENDED && m_pStatus->fPing < PING_MAX_RECOMMENDED)
        pstrAdvice = &strRecommended;
    else
        pstrAdvice = &strNotRecommended;
    rc.left = ref.nX;
    rc.top = m_rcClient.top;
    rc.right = m_rcClient.right - m_rcClient.left;
    rc.bottom = m_rcClient.bottom;
    DrawTextA(hDC, pstrAdvice->c_str(), (WORD)pstrAdvice->size(), &rc,
              DT_SINGLELINE | DT_VCENTER);

    SelectObject(hDC, m_hOldFont);
    if (m_bSelected == TRUE)
    {
        BitBlt(hDC, 15, 5, m_rcClient.right - m_rcClient.left, m_rcClient.bottom - m_rcClient.top,
               m_dcSelect.m_hDC, 0, 0, SRCCOPY);
    }
}

void CDivisionInfoButton::OnMouseMove(UINT nFlags, CPoint point)
{
    TrackMouseHover(m_hWnd, m_bTracking);
    CButton::OnMouseMove(nFlags, point);
}

LRESULT CDivisionInfoButton::OnMouseLeave(WPARAM, LPARAM)
{
    m_bTracking = FALSE;
    m_bHover = FALSE;
    return 0;
}

LRESULT CDivisionInfoButton::OnMouseHover(WPARAM, LPARAM)
{
    m_bHover = TRUE;
    return 0;
}

void CDivisionInfoButton::OnBnClicked()
{
    CWnd* pParent = CWnd::FromHandle(::GetParent(m_hWnd));
    ::SendMessageA(pParent ? pParent->m_hWnd : NULL, DIVISION_WM_SELECT, m_byIndex, 0);
}

int CDivisionInfoButton::OnCreate(LPCREATESTRUCT lpCreateStruct)
{
    if (CButton::OnCreate(lpCreateStruct) == -1)
        return -1;
    CreateBackBuffers();
    DrawBackground();
    return 0;
}

void CDivisionInfoButton::OnClose()
{
    DeleteMemDC(m_dcBack);
    DeleteMemDC(m_dcBg);
    DeleteMemDC(m_dcSelect);
    DeleteObject(m_hFont);
    CButton::OnClose();
}

// 0x452b00, the same function as CToolBarButton::OnMouseHover.
LRESULT CDivisionInfoButton::OnSelect(WPARAM, LPARAM)
{
    return SetStateAndRedraw(m_hWnd, m_bSelected);
}

LRESULT CDivisionInfoButton::OnDeselect(WPARAM, LPARAM)
{
    m_bSelected = FALSE;
    ::InvalidateRect(m_hWnd, NULL, TRUE);
    return 0;
}

LRESULT CDivisionInfoButton::OnRedraw(WPARAM, LPARAM)
{
    ::InvalidateRect(m_hWnd, NULL, TRUE);
    return 0;
}
