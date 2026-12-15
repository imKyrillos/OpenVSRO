#include "Launcher/StdAfx.h"

#include "Launcher/Progress.h"

#include <stdio.h>
#include <string.h>

#include "Launcher/TextStringManager.h"

CProgress::CProgress()
{
}

BEGIN_MESSAGE_MAP(CProgress, CWnd)
    ON_WM_CREATE()
    ON_WM_ERASEBKGND()
    ON_WM_DESTROY()
END_MESSAGE_MAP()

void CProgress::InitBuffer(UINT nBitmapID)
{
    CDC* pDC = CDC::FromHandle(::GetDC(m_hWnd));
    CBitmap bitmap;
    m_bg.dc.Attach(CreateCompatibleDC(pDC ? pDC->m_hDC : NULL));
    if (nBitmapID)
    {
        bitmap.Attach(LoadBitmapA(AfxGetResourceHandle(), MAKEINTRESOURCEA((WORD)nBitmapID)));
        m_bg.pOldBitmap = m_bg.dc.SelectObject(&bitmap);
    }
    else
    {
        bitmap.Attach(CreateCompatibleBitmap(pDC->m_hDC, m_rcClient.right - m_rcClient.left,
                                             m_rcClient.bottom - m_rcClient.top));
        m_bg.pOldBitmap = m_bg.dc.SelectObject(&bitmap);
        PatBlt(m_bg.dc.m_hDC, 0, 0, m_rcClient.right - m_rcClient.left,
               m_rcClient.bottom - m_rcClient.top, BLACKNESS);
    }
    bitmap.Detach();
    ::ReleaseDC(m_hWnd, pDC->m_hDC);
    DrawBackground();
}

void CProgress::SetGaugeImage(const char* pszImage)
{
    CDC* pDC = CDC::FromHandle(::GetDC(m_hWnd));
    m_gauge.CreateImage(pDC->GetSafeHdc(), pszImage);
    ::ReleaseDC(m_hWnd, pDC->m_hDC);
}

BOOL CProgress::SetPos(UINT nPos)
{
    int nWidth = m_rcClient.right - m_rcClient.left;
    int nHeight = m_rcClient.bottom - m_rcClient.top;
    BitBlt(m_back.dc.m_hDC, 0, 0, nWidth, nHeight, m_bg.dc.GetSafeHdc(), 0, 0, SRCCOPY);
    double dPercent = (double)nPos / (double)m_nRange * 100.0;
    BitBlt(m_back.dc.m_hDC, 0, 0, (int)dPercent * m_rcClient.right / 100,
           m_rcClient.bottom - m_rcClient.top, m_gauge.dc.GetSafeHdc(), 0, 0, SRCCOPY);

    CString strText;
    if (m_strText.GetLength())
    {
        strText = m_strText.GetBuffer(0);
    }
    else
    {
        char szPercent[32];
        _snprintf_s(szPercent, sizeof(szPercent), _TRUNCATE, "%d%%", (int)dPercent);
        strText = szPercent;
    }
    CRect rc(0, 0, m_rcClient.right, m_rcClient.bottom - 1);
    m_back.dc.DrawText(strText, strText.GetLength(), &rc, DT_CENTER);

    {
        CClientDC dc(this);
        BitBlt(dc.m_hDC, 0, 0, m_rcClient.right - m_rcClient.left,
               m_rcClient.bottom - m_rcClient.top, m_back.dc.GetSafeHdc(), 0, 0, SRCCOPY);
    }
    return ::InvalidateRect(m_hWnd, NULL, TRUE);
}

BOOL CProgress::SetText(UINT nRange, const char* pszText)
{
    m_nRange = nRange;
    m_strText.SetString("", 0);
    if (pszText)
        m_strText.SetString(pszText, (int)strlen(pszText));
    m_dwA4 = 0;
    m_dwA8 = 0;
    return SetPos(0);
}

BOOL CProgress::DrawBackground()
{
    BitBlt(m_back.dc.m_hDC, 0, 0, m_rcClient.right - m_rcClient.left,
           m_rcClient.bottom - m_rcClient.top, m_bg.dc.GetSafeHdc(), 0, 0, SRCCOPY);
    return ::InvalidateRect(m_hWnd, NULL, TRUE);
}

int CProgress::OnCreate(LPCREATESTRUCT lpCreateStruct)
{
    int nResult = CWnd::OnCreate(lpCreateStruct);
    if (nResult == -1)
        return nResult;

    ::GetClientRect(m_hWnd, &m_rcClient);
    CDC* pDC = CDC::FromHandle(::GetDC(m_hWnd));
    int nWidth = m_rcClient.right - m_rcClient.left;
    int nHeight = m_rcClient.bottom - m_rcClient.top;
    m_back.CreateBuffer(pDC->GetSafeHdc(), nWidth, nHeight);
    PatBlt(m_back.dc.m_hDC, 0, 0, nWidth, nHeight, WHITENESS);
    m_back.dc.SetBkMode(TRANSPARENT);
    m_back.dc.SetTextColor(RGB(255, 255, 255));

    LString strFace = g_TextStringManager.GetText("UIC_STT_FONTNAME");
    m_hFont = CreateFontA(12, 6, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, 0,
                          VARIABLE_PITCH, strFace.c_str());
    m_hOldFont = m_hFont ? ::SelectObject(m_back.dc.m_hDC, m_hFont) : NULL;
    ::ReleaseDC(m_hWnd, pDC->m_hDC);
    return nResult;
}

BOOL CProgress::OnEraseBkgnd(CDC* pDC)
{
    BitBlt(pDC->m_hDC, 0, 0, m_rcClient.right - m_rcClient.left,
           m_rcClient.bottom - m_rcClient.top, m_back.dc.GetSafeHdc(), 0, 0, SRCCOPY);
    return FALSE;
}

// The default handler is not called.
void CProgress::OnDestroy()
{
    if (m_hOldFont)
        ::SelectObject(m_back.dc.m_hDC, m_hOldFont);
    if (m_hFont)
        DeleteObject(m_hFont);
    DeleteMemDC(m_back.dc);
    DeleteMemDC(m_bg.dc);
    DeleteMemDC(m_gauge.dc);
}
