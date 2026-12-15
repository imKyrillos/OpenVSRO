#include "gfx/gfxmainframe/Tga.h"

#include "gfx/gfxmainframe/TgaHeader.h"
#include "GFXFileManager/GFXFileManager.h"
#include "GFXFileManager/JArchiveFm.h"

// 0xBBA250
CTga::CTga()
{
    m_pData = NULL;
    Release();
}

// 0xBBA270
CTga::~CTga()
{
    Release();
}

// 0xBB9600
void CTga::Release()
{
    if (m_pData)
    {
        delete[] m_pData;
        m_pData = NULL;
    }
    m_nWidth = 0;
    m_nHeight = 0;
    m_nBitCount = 0;
    m_nPitch = 0;
    m_nFormat = 0;
}

// 0xBB9630
BYTE* CTga::Create(int nWidth, int nHeight)
{
    Release();
    if (nWidth <= 0 || nHeight <= 0 || nWidth > 16384 || nHeight > 16384)
        return NULL;
    const __int64 nPixels = (__int64)nWidth * nHeight;
    if (nPixels > 32 * 1024 * 1024)
        return NULL;
    m_nWidth = nWidth;
    m_nHeight = nHeight;
    m_nPitch = nWidth * 4;
    m_nBitCount = 32;
    m_pData = (BYTE*)new DWORD[(size_t)nPixels];
    return m_pData;
}

// 0xBB96B0. The row order comes from descriptor bits 0x20 (top-to-bottom) and
// 0x10 (right-to-left); run-length packets are decoded as one stream across rows,
// and only 24- and 32-bit images are accepted.
BOOL CTga::Load(LPCSTR pszFileName)
{
    HANDLE hFile = CreateFileA(pszFileName, GENERIC_READ, 0, NULL, OPEN_EXISTING,
                               FILE_ATTRIBUTE_ARCHIVE, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
        return FALSE;

    STgaHeader hdr;
    DWORD dwRead = 0;
    if (!ReadFile(hFile, &hdr, sizeof(hdr), &dwRead, NULL) || dwRead != sizeof(hdr))
    {
        CloseHandle(hFile);
        return FALSE;
    }
    if (hdr.byColorMapType || (hdr.byImageType != 10 && hdr.byImageType != 2) ||
        hdr.wWidth == 0 || hdr.wHeight == 0 || hdr.wWidth > 16384 || hdr.wHeight > 16384 ||
        (__int64)hdr.wWidth * hdr.wHeight > 32 * 1024 * 1024)
    {
        CloseHandle(hFile);
        return FALSE;
    }
    if (hdr.byIdLength)
        SetFilePointer(hFile, hdr.byIdLength, NULL, FILE_CURRENT);

    Release();   // the pixels of a previous load
    m_nBitCount = hdr.byBitCount;
    m_nPitch = hdr.wWidth * (m_nBitCount / 8);
    m_nWidth = hdr.wWidth;
    m_nHeight = hdr.wHeight;
    if (m_nBitCount != 24 && m_nBitCount != 32)
    {
        CloseHandle(hFile);
        Release();
        return FALSE;
    }
    m_pData = new BYTE[(size_t)m_nHeight * (size_t)m_nPitch + 128 * 4];
    if (!m_pData)
    {
        CloseHandle(hFile);
        Release();
        return FALSE;
    }

    // The packets form one stream over the whole image (a packet may cross a row end).
    // Descriptor bit 0x20 (top-to-bottom) selects the stored row order, bit 0x10
    // (right-to-left) mirrors each row.
    {
        const int nBpp = m_nBitCount / 8;
        const int nTotal = m_nWidth * m_nHeight;
        int nDecoded = 0;
        if (hdr.byImageType == 10)
        {
            bool bReadOk = true;
            while (nDecoded < nTotal && bReadOk)
            {
                char cPacket = 0;
                if (!ReadFile(hFile, &cPacket, 1, &dwRead, NULL) || dwRead != 1)
                {
                    bReadOk = false;
                    break;
                }
                int n = (cPacket & 0x7F) + 1;
                BYTE pixel[4] = { 0, 0, 0, 0 };
                if (cPacket < 0)
                {
                    if (!ReadFile(hFile, pixel, nBpp, &dwRead, NULL) || dwRead != (DWORD)nBpp)
                    {
                        bReadOk = false;
                        break;
                    }
                    for (int k = 0; k < n; ++k)
                    {
                        if (nDecoded < nTotal)
                        {
                            const int nFileRow = nDecoded / m_nWidth;
                            int nCol = nDecoded % m_nWidth;
                            if (hdr.byDescriptor & 0x10)
                                nCol = m_nWidth - 1 - nCol;
                            const int nMemRow = (hdr.byDescriptor & 0x20) ? nFileRow : m_nHeight - 1 - nFileRow;
                            memcpy(m_pData + (nMemRow * m_nWidth + nCol) * nBpp, pixel, nBpp);
                        }
                        ++nDecoded;
                    }
                }
                else
                {
                    for (int k = 0; k < n; ++k)
                    {
                        if (!ReadFile(hFile, pixel, nBpp, &dwRead, NULL) || dwRead != (DWORD)nBpp)
                        {
                            bReadOk = false;
                            break;
                        }
                        if (nDecoded < nTotal)
                        {
                            const int nFileRow = nDecoded / m_nWidth;
                            int nCol = nDecoded % m_nWidth;
                            if (hdr.byDescriptor & 0x10)
                                nCol = m_nWidth - 1 - nCol;
                            const int nMemRow = (hdr.byDescriptor & 0x20) ? nFileRow : m_nHeight - 1 - nFileRow;
                            memcpy(m_pData + (nMemRow * m_nWidth + nCol) * nBpp, pixel, nBpp);
                        }
                        ++nDecoded;
                    }
                }
            }
            if (!bReadOk)
            {
                CloseHandle(hFile);
                Release();
                return FALSE;
            }
        }
        else
        {
            BYTE* pRow = new BYTE[m_nPitch];
            for (int nFileRow = 0; nFileRow < m_nHeight; ++nFileRow)
            {
                if (!ReadFile(hFile, pRow, m_nPitch, &dwRead, NULL) || dwRead != (DWORD)m_nPitch)
                {
                    delete[] pRow;
                    CloseHandle(hFile);
                    Release();
                    return FALSE;
                }
                const int nMemRow = (hdr.byDescriptor & 0x20) ? nFileRow : m_nHeight - 1 - nFileRow;
                BYTE* pDest = m_pData + nMemRow * m_nPitch;
                if (hdr.byDescriptor & 0x10)
                {
                    for (int x = 0; x < m_nWidth; ++x)
                        memcpy(pDest + x * nBpp, pRow + (m_nWidth - 1 - x) * nBpp, nBpp);
                }
                else
                {
                    memcpy(pDest, pRow, m_nPitch);
                }
            }
            delete[] pRow;
        }
    }
    CloseHandle(hFile);
    return TRUE;
}

// 0xBB9AF0. The file is 32 bits: a 24-bit image is widened row by row (opaque), a 16-bit one is
// refused (the original writes every row as 4 * width bytes whatever the bit depth, reading behind
// its rows and the pixels).
BOOL CTga::Save(LPCSTR pszFileName)
{
    if (!m_pData || (m_nBitCount != 32 && m_nBitCount != 24))
        return FALSE;
    HANDLE hFile = CreateFileA(pszFileName, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_ARCHIVE, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
        return FALSE;

    STgaHeader hdr;
    hdr.wWidth = (WORD)m_nWidth;
    hdr.wHeight = (WORD)m_nHeight;
    DWORD dwWritten;
    WriteFile(hFile, &hdr, sizeof(hdr), &dwWritten, NULL);
    BYTE* pRow = (m_nBitCount == 24) ? new BYTE[4 * m_nWidth] : NULL;
    for (int i = 0; i < m_nHeight; ++i)
    {
        const BYTE* pSource = m_pData + m_nPitch * (m_nHeight - i - 1);
        if (pRow)
        {
            for (int x = 0; x < m_nWidth; ++x)
            {
                pRow[4 * x]     = pSource[3 * x];
                pRow[4 * x + 1] = pSource[3 * x + 1];
                pRow[4 * x + 2] = pSource[3 * x + 2];
                pRow[4 * x + 3] = 0xFF;
            }
            pSource = pRow;
        }
        WriteFile(hFile, pSource, 4 * m_nWidth, &dwWritten, NULL);
    }
    delete[] pRow;
    CloseHandle(hFile);
    return TRUE;
}

// 0xBB9BE0
BOOL CTga::ConvertToA1R5G5B5()
{
    if (m_nBitCount < 24 || !m_pData)
        return FALSE;
    WORD* pNew = new WORD[m_nWidth * m_nHeight];
    if (!pNew)
        return FALSE;

    const BYTE* p = m_pData;
    WORD* q = pNew;
    if (m_nBitCount == 24)
    {
        for (int y = 0; y < m_nHeight; ++y)
        {
            for (int x = 0; x < m_nWidth; ++x, ++q)
            {
                *q = (WORD)((p[0] >> 3) | (((p[1] >> 3) | (((p[2] >> 3) | 0x20) << 5)) << 5));
                p += 3;
            }
        }
    }
    else
    {
        for (int y = 0; y < m_nHeight; ++y)
        {
            for (int x = 0; x < m_nWidth; ++x, ++q)
            {
                WORD w = (WORD)((p[0] >> 3) | (((p[1] >> 3) | ((p[2] >> 3) << 5)) << 5));
                if (p[3])
                    w |= 0x8000;
                p += 4;
                *q = w;
            }
        }
    }
    delete[] m_pData;
    m_pData = (BYTE*)pNew;
    m_nPitch = 2 * m_nWidth;
    m_nBitCount = 16;
    m_nFormat = 2;
    return TRUE;
}

// 0xBB9D80
BOOL CTga::ConvertToR5G6B5()
{
    if (m_nBitCount < 24 || !m_pData)
        return FALSE;
    WORD* pNew = new WORD[m_nWidth * m_nHeight];
    if (!pNew)
        return FALSE;

    const BYTE* p = m_pData;
    WORD* q = pNew;
    if (m_nBitCount == 24)
    {
        for (int y = 0; y < m_nHeight; ++y)
        {
            for (int x = 0; x < m_nWidth; ++x, ++q)
            {
                *q = (WORD)((p[0] >> 3) | (((p[1] >> 2) | ((p[2] >> 3) << 6)) << 5));
                p += 3;
            }
        }
    }
    else
    {
        for (int y = 0; y < m_nHeight; ++y)
        {
            for (int x = 0; x < m_nWidth; ++x, ++q)
            {
                *q = (WORD)((p[0] >> 3) | (((p[1] >> 2) | ((p[2] >> 3) << 6)) << 5));
                p += 4;
            }
        }
    }
    delete[] m_pData;
    m_pData = (BYTE*)pNew;
    m_nPitch = 2 * m_nWidth;
    m_nBitCount = 16;
    m_nFormat = 4;
    return TRUE;
}

// 0xBB9EF0
BOOL CTga::ConvertToA4R4G4B4()
{
    if (m_nBitCount < 24 || !m_pData)
        return FALSE;
    WORD* pNew = new WORD[m_nWidth * m_nHeight];
    if (!pNew)
        return FALSE;

    const BYTE* p = m_pData;
    WORD* q = pNew;
    if (m_nBitCount == 24)
    {
        for (int y = 0; y < m_nHeight; ++y)
        {
            for (int x = 0; x < m_nWidth; ++x, ++q)
            {
                *q = (WORD)((p[0] >> 4) | (((p[1] >> 4) | (((p[2] >> 4) | 0xF0) << 4)) << 4));
                p += 3;
            }
        }
    }
    else
    {
        for (int y = 0; y < m_nHeight; ++y)
        {
            for (int x = 0; x < m_nWidth; ++x)
            {
                *q = (WORD)((p[0] >> 4) | (((p[1] >> 4) | (((p[3] & 0xF0) | (p[2] >> 4)) << 4)) << 4));
                p += 4;
                ++q;
            }
        }
    }
    delete[] m_pData;
    m_nPitch = 2 * m_nWidth;
    m_pData = (BYTE*)pNew;
    m_nBitCount = 16;
    m_nFormat = 1;
    return TRUE;
}

// 0xBBA0D0
void CTga::SetPixel(int x, int y, STgaColor color)
{
    if (x >= 0 && y >= 0 && x < m_nWidth && y < m_nHeight)
    {
        BYTE* p = m_pData + y * m_nPitch + x * (m_nBitCount / 8);
        *p++ = color.byBlue;
        *p++ = color.byGreen;
        *p = color.byRed;
        if (m_nBitCount == 32)
            p[1] = color.byAlpha;
    }
}

// 0xBBA140
BOOL CTga::GetImageSize(LPCSTR pszFileName, int* pnWidth, int* pnHeight)
{
    HANDLE hFile = CreateFileA(pszFileName, GENERIC_READ, 0, NULL, OPEN_EXISTING,
                               FILE_ATTRIBUTE_ARCHIVE, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
        return FALSE;

    STgaHeader hdr;
    DWORD dwRead;
    ReadFile(hFile, &hdr, sizeof(hdr), &dwRead, NULL);
    CloseHandle(hFile);
    if (hdr.byColorMapType || (hdr.byImageType != 10 && hdr.byImageType != 2))
        return FALSE;
    *pnWidth = hdr.wWidth;
    *pnHeight = hdr.wHeight;
    return TRUE;
}

// 0xBBA280
STgaColor CTga::GetPixel(int x, int y)
{
    STgaColor color;
    if (x >= 0 && y >= 0 && x < m_nWidth && y < m_nHeight)
    {
        int nBitCount = m_nBitCount;
        const BYTE* p = m_pData + y * m_nPitch + x * (nBitCount / 8);
        color.byBlue = p[0];
        color.byGreen = p[1];
        color.byRed = p[2];
        if (nBitCount == 32)
            color.byAlpha = p[3];
        else
            color.byAlpha = 0xFF;
    }
    return color;
}

// 0xBBA310
void CTga::Resize(int nWidth, int nHeight)
{
    if (!m_pData)
        return;

    CTga tmp;
    tmp.Create(nWidth, nHeight);
    int nStepY = (m_nHeight << 16) / nHeight;
    int nStepX = (m_nWidth << 16) / nWidth;
    DWORD dwSrcY = 0;
    for (int y = 0; y < nHeight; ++y)
    {
        DWORD dwSrcX = 0;
        for (int x = 0; x < nWidth; ++x)
        {
            tmp.SetPixel(x, y, GetPixel(dwSrcX >> 16, dwSrcY >> 16));
            dwSrcX += nStepX;
        }
        dwSrcY += nStepY;
    }
    Release();
    *this = tmp;
    tmp.m_pData = NULL;
}

// 0xBBA450
void CTga::CopyChannel(int nSrc, int nDst)
{
    // Channel number -> byte of STgaColor (alpha, red, green, blue).
    int nFrom = 0;
    int nTo = 0;
    switch (nSrc)
    {
    case 0: nFrom = 3; break;
    case 1: nFrom = 0; break;
    case 2: nFrom = 1; break;
    case 3: nFrom = 2; break;
    }
    switch (nDst)
    {
    case 0: nTo = 3; break;
    case 1: nTo = 0; break;
    case 2: nTo = 1; break;
    case 3: nTo = 2; break;
    }
    for (int y = 0; y < m_nHeight; ++y)
    {
        for (int x = 0; x < m_nWidth; ++x)
        {
            STgaColor color = GetPixel(x, y);
            ((BYTE*)&color)[nTo] = ((BYTE*)&color)[nFrom];
            SetPixel(x, y, color);
        }
    }
}

// 0xBBA600
BOOL CTga::ConvertTo32()
{
    if (m_nBitCount < 24 || !m_pData)
        return FALSE;
    if (m_nBitCount != 32)
    {
        CTga tmp;
        tmp.Create(m_nWidth, m_nHeight);
        for (int y = 0; y < m_nHeight; ++y)
        {
            for (int x = 0; x < m_nWidth; ++x)
                tmp.SetPixel(x, y, GetPixel(x, y));
        }
        Release();
        *this = tmp;
        tmp.m_pData = NULL;
    }
    return TRUE;
}

// 0xBBA720. The archive's inline constructor, reads (CJArchiveFm::ReadValue), Skip (out-of-line
// 0x43CE10) and destructor (inline at the early returns, 0x425D70 after the failed allocation).
// 0xBBA720. One stream over the whole image, as in Load. The version
// check's result is not used.
BOOL CTga::LoadFromArchive(const char* pszName, IFileManager* pFileManager)
{
    pFileManager->CheckVersion(GFXDLL_INTERFACE_VERSION);
    CJArchiveFm ar;
    if (!pFileManager->OpenArchive(&ar, pszName, GENERIC_READ, 0))
        return FALSE;

    STgaHeader hdr;
    ar.Read((char*)&hdr, sizeof(hdr));
    if (hdr.byColorMapType || (hdr.byImageType != 10 && hdr.byImageType != 2) ||
        hdr.wWidth == 0 || hdr.wHeight == 0 || hdr.wWidth > 16384 || hdr.wHeight > 16384 ||
        (__int64)hdr.wWidth * hdr.wHeight > 32 * 1024 * 1024)
        return FALSE;
    if (hdr.byIdLength)
        ar.Skip(hdr.byIdLength);

    Release();   // the pixels of a previous load
    m_nBitCount = hdr.byBitCount;
    m_nHeight = hdr.wHeight;
    m_nWidth = hdr.wWidth;
    m_nPitch = hdr.wWidth * (m_nBitCount / 8);
    if (m_nBitCount != 24 && m_nBitCount != 32)
    {
        Release();
        return FALSE;
    }
    m_pData = new BYTE[(size_t)m_nPitch * (size_t)m_nHeight + 128 * 4];   // Not in the original (fix): the slack of Load
    if (!m_pData)
    {
        Release();
        return FALSE;
    }

    // One stream over the whole image, as in Load.
    {
        const int nBpp = m_nBitCount / 8;
        const int nTotal = m_nWidth * m_nHeight;
        int nDecoded = 0;
        if (hdr.byImageType == 10)
        {
            while (nDecoded < nTotal)
            {
                BYTE byPacket = 0;
                ar.ReadValue(byPacket);
                int n = (byPacket & 0x7F) + 1;
                BYTE pixel[4] = { 0, 0, 0, 0 };
                if (byPacket & 0x80)
                {
                    ar.Read((char*)pixel, nBpp);
                    for (int k = 0; k < n; ++k)
                    {
                        if (nDecoded < nTotal)
                        {
                            const int nFileRow = nDecoded / m_nWidth;
                            int nCol = nDecoded % m_nWidth;
                            if (hdr.byDescriptor & 0x10)
                                nCol = m_nWidth - 1 - nCol;
                            const int nMemRow = (hdr.byDescriptor & 0x20) ? nFileRow : m_nHeight - 1 - nFileRow;
                            memcpy(m_pData + (nMemRow * m_nWidth + nCol) * nBpp, pixel, nBpp);
                        }
                        ++nDecoded;
                    }
                }
                else
                {
                    for (int k = 0; k < n; ++k)
                    {
                        ar.Read((char*)pixel, nBpp);
                        if (nDecoded < nTotal)
                        {
                            const int nFileRow = nDecoded / m_nWidth;
                            int nCol = nDecoded % m_nWidth;
                            if (hdr.byDescriptor & 0x10)
                                nCol = m_nWidth - 1 - nCol;
                            const int nMemRow = (hdr.byDescriptor & 0x20) ? nFileRow : m_nHeight - 1 - nFileRow;
                            memcpy(m_pData + (nMemRow * m_nWidth + nCol) * nBpp, pixel, nBpp);
                        }
                        ++nDecoded;
                    }
                }
            }
        }
        else
        {
            BYTE* pRow = new BYTE[m_nPitch];
            for (int nFileRow = 0; nFileRow < m_nHeight; ++nFileRow)
            {
                ar.Read((char*)pRow, m_nPitch);
                const int nMemRow = (hdr.byDescriptor & 0x20) ? nFileRow : m_nHeight - 1 - nFileRow;
                BYTE* pDest = m_pData + nMemRow * m_nPitch;
                if (hdr.byDescriptor & 0x10)
                {
                    for (int x = 0; x < m_nWidth; ++x)
                        memcpy(pDest + x * nBpp, pRow + (m_nWidth - 1 - x) * nBpp, nBpp);
                }
                else
                {
                    memcpy(pDest, pRow, m_nPitch);
                }
            }
            delete[] pRow;
        }
    }
    return TRUE;
}
