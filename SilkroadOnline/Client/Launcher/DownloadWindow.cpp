#include "Launcher/StdAfx.h"

#include "Launcher/DownloadWindow.h"

#include <stdio.h>
#include <string.h>

#include "Launcher/ClientNet.h"
#include "Launcher/LauncherConfig.h"
#include "Launcher/MemDC.h"
#include "Launcher/Progress.h"

namespace
{
    // Elements of launcher\refresources.txt.
    enum
    {
        REF_TOTAL_PROGRESS  = 7,
        REF_FILE_PROGRESS   = 8,
    };

    enum
    {
        ID_TOTAL_PROGRESS   = 145,
        ID_FILE_PROGRESS    = 146,
    };

    const char* const GAUGE_IMAGE = "\\Launcher\\gauge.dat";

    CProgress* CreateGauge(int nRefID, CWnd* pParent, UINT nID)
    {
        REF_RECT ref = GetRefRect(nRefID);
        CRect rc(ref.nX, ref.nY, ref.nX + ref.nWidth, ref.nY + ref.nHeight);
        CProgress* pProgress = new CProgress;
        pProgress->Create(NULL, NULL, WS_CHILD | WS_VISIBLE, rc, pParent, nID, NULL);
        pProgress->InitBuffer(0);
        pProgress->SetGaugeImage(GAUGE_IMAGE);
        pProgress->ShowWindow(SW_HIDE);
        return pProgress;
    }
}

CDownloadWindow::CDownloadWindow(CWnd* pParent)
    : CDialog(CDownloadWindow::IDD, pParent)
{
    m_pOldBitmapBack = NULL;
    m_pOldBitmapBg = NULL;
    m_pFileProgress = NULL;
    m_pTotalProgress = NULL;
}

void CDownloadWindow::DoDataExchange(CDataExchange* pDX)
{
    CDialog::DoDataExchange(pDX);
}

BEGIN_MESSAGE_MAP(CDownloadWindow, CDialog)
    ON_WM_CLOSE()
    ON_WM_ERASEBKGND()
END_MESSAGE_MAP()

BOOL CDownloadWindow::OnInitDialog()
{
    CDialog::OnInitDialog();
    return TRUE;
}

BOOL CDownloadWindow::Init()
{
    ::GetClientRect(m_hWnd, &m_rcClient);
    CWnd* pParent = CWnd::FromHandle(::GetParent(m_hWnd));
    CreateProgress(pParent);
    CreateBackBuffers();
    return DrawBackground();
}

void CDownloadWindow::CreateProgress(CWnd*)
{
    m_pTotalProgress = CreateGauge(REF_TOTAL_PROGRESS, this, ID_TOTAL_PROGRESS);
    m_pFileProgress = CreateGauge(REF_FILE_PROGRESS, this, ID_FILE_PROGRESS);
}

void CDownloadWindow::ReleaseProgress()
{
    if (m_pTotalProgress)
        ::SendMessageA(m_pTotalProgress->m_hWnd, WM_DESTROY, 0, 0);
    DeleteWindowObject(m_pTotalProgress);
    if (m_pFileProgress)
        ::SendMessageA(m_pFileProgress->m_hWnd, WM_DESTROY, 0, 0);
    DeleteWindowObject(m_pFileProgress);
}

void CDownloadWindow::CreateBackBuffers()
{
    CDC* pDC = CDC::FromHandle(::GetDC(m_hWnd));
    m_pOldBitmapBack = CreateBufferDC(m_dcBack, pDC->GetSafeHdc(),
                                      m_rcClient.right - m_rcClient.left,
                                      m_rcClient.bottom - m_rcClient.top);
    m_pOldBitmapBg = CreateImageDC(m_dcBg, pDC->m_hDC, "\\Launcher\\bitmap_g.dat");
    ::ReleaseDC(m_hWnd, pDC->m_hDC);
}

BOOL CDownloadWindow::DrawBackground()
{
    return BitBlt(m_dcBack.m_hDC, 0, 0, m_rcClient.right - m_rcClient.left,
                  m_rcClient.bottom - m_rcClient.top, m_dcBg.GetSafeHdc(), 0, 0, SRCCOPY);
}

void CDownloadWindow::ShowProgress()
{
    if (m_pFileProgress && m_pTotalProgress)
    {
        ShowWindow(SW_SHOW);
        m_pTotalProgress->ShowWindow(SW_SHOW);
        m_pFileProgress->ShowWindow(SW_SHOW);
        if (m_pTotalProgress)
            m_pTotalProgress->SetText(100, NULL);
        ::InvalidateRect(m_hWnd, NULL, TRUE);
    }
}

BOOL CDownloadWindow::UpdateProgress(const CLIENTNET_SHARED* pShared)
{
    if (pShared && m_pTotalProgress && m_pFileProgress)
    {
        // A download of one file shows its progress in both gauges.
        if (pShared->dwFileCount == 1)
            m_pTotalProgress->SetPos(pShared->byFilePercent);
        else
            m_pTotalProgress->SetPos(pShared->byTotalPercent);

        char szPath[2 * MAX_PATH];
        _snprintf_s(szPath, sizeof(szPath), _TRUNCATE, "%s\\%s", pShared->pCurrentFile->szPath, pShared->pCurrentFile->szName);
        CString strText(m_pFileProgress->GetText());
        if (strcmp(strText.GetBuffer(), szPath))
            m_pFileProgress->SetText(100, szPath);
        m_pFileProgress->SetPos(pShared->byFilePercent);
    }
    return ::InvalidateRect(m_hWnd, NULL, TRUE);
}

void CDownloadWindow::OnClose()
{
    ReleaseProgress();
    if (m_pOldBitmapBg)
        DeleteMemDC(m_dcBg);
    if (m_pOldBitmapBack)
        DeleteMemDC(m_dcBack);
    CDialog::OnClose();
}

BOOL CDownloadWindow::OnEraseBkgnd(CDC* pDC)
{
    BitBlt(pDC->m_hDC, 0, 0, m_rcClient.right - m_rcClient.left,
           m_rcClient.bottom - m_rcClient.top, m_dcBack.GetSafeHdc(), 0, 0, SRCCOPY);
    return TRUE;
}
