#include "GFXFileManager/JArchiveFm.h"

#include <stdlib.h>
#include <string.h>

#include "GFXFileManager/GFXFileManager.h"

// sro_client (SRO_CLIENT build, same class: vftable 0xDD2BEC, layout and code as below): destructor
// 0x425D70 (scalar deleting 0x425DB0), the out-of-line inline constructor 0x425E00, Flush 0x40EEC0,
// Read 0x410F90, Refill 0x40EBA0 (the C4 "buffered stream"), Write 0x40EE60 (differs, see Write).

CJArchiveFm::~CJArchiveFm()
{
    Flush();
    if (m_bOwnHandle)
    {
        if (m_hFile != INVALID_HANDLE_VALUE)
        {
            Flush();
            m_pFileManager->Close(m_hFile);
        }
        m_hFile = INVALID_HANDLE_VALUE;
    }
}

void CJArchiveFm::Flush()
{
    if (m_hFile == INVALID_HANDLE_VALUE)
        return;
    BYTE* pCur = m_pCur;
    if (m_bWrite)
    {
        if (pCur != m_abBuffer)
            m_pFileManager->Write(m_hFile, m_abBuffer, (DWORD)(pCur - m_abBuffer), &m_dwWritten);
        m_pCur = m_abBuffer;
    }
    else
    {
        if (m_pEnd != pCur)
            m_pFileManager->Seek(m_hFile, (LONG)(pCur - m_pEnd), FILE_CURRENT);
        m_pCur = m_pEnd;
    }
}

UINT CJArchiveFm::Read(char* pDst, UINT nSize)
{
    UINT nBuffered = (UINT)(m_pEnd - m_pCur);
    if (nSize < nBuffered)
        nBuffered = nSize;
    memcpy(pDst, m_pCur, nBuffered);
    m_pCur += nBuffered;
    pDst += nBuffered;
    UINT nLeft = nSize - nBuffered;
    if (nSize != nBuffered)
    {
        // Whole pages straight into the destination (one call even for none).
        UINT nPages = nLeft - (nLeft & 0xFFF);
        UINT nWant = nPages;
        UINT nGot = 0;
        DWORD dwRead;
        do
        {
            dwRead = 0;
            m_pFileManager->Read(m_hFile, pDst, nWant, &dwRead);
            nGot += dwRead;
            pDst += dwRead;
            nWant -= dwRead;
        } while (dwRead && nWant);
        nLeft -= nGot;
        if (nGot == nPages)
        {
            // The rest through the refilled buffer.
            UINT nFill = nLeft;
            if (nLeft <= 0x1000)
                nFill = 0x1000;
            BYTE* pFill = m_abBuffer;
            UINT nFilled = 0;
            do
            {
                dwRead = 0;
                m_pFileManager->Read(m_hFile, pFill, nFill, &dwRead);
                nFilled += dwRead;
                pFill += dwRead;
                nFill -= dwRead;
            } while (dwRead && nFill && nFilled < nLeft);
            m_pEnd = m_abBuffer + nFilled;
            m_pCur = m_abBuffer;
            UINT nCopy = nLeft;
            if (nLeft >= nFilled)
                nCopy = nFilled;
            memcpy(pDst, m_abBuffer, nCopy);
            m_pCur += nCopy;
            nLeft -= nCopy;
        }
    }
    return nSize - nLeft;
}

BYTE* CJArchiveFm::Refill(UINT nMissing)
{
    const UINT nLeft = (UINT)(m_pEnd - m_pCur);
    if (nLeft > sizeof(m_abBuffer) || nMissing > sizeof(m_abBuffer) - nLeft)
        return NULL;
    if (nLeft && m_pCur != m_abBuffer)
        memmove(m_abBuffer, m_pCur, nLeft);
    m_pCur = m_abBuffer;
    m_pEnd = m_abBuffer + nLeft;
    while (nMissing)
    {
        DWORD dwRead = 0;
        DWORD dwRoom = (DWORD)(m_abBuffer + sizeof(m_abBuffer) - m_pEnd);
        m_pFileManager->Read(m_hFile, m_pEnd, dwRoom, &dwRead);
        if (!dwRead || dwRead > dwRoom)
            return NULL;
        m_pEnd += dwRead;
        if (dwRead >= nMissing)
            break;
        nMissing -= dwRead;
    }
    return m_pEnd;
}

// sro_client 0x40EE60 (archive in ecx): the client build writes everything that does not fit
// into the buffer straight to the file in one call (no 4 KB page split, nothing goes back into
// the buffer); abort() when the file manager writes fewer bytes.
void CJArchiveFm::Write(const char* pSrc, UINT nSize)
{
    UINT nCopy = (UINT)(m_pEnd - m_pCur);
    if (nSize < nCopy)
        nCopy = nSize;
    memcpy(m_pCur, pSrc, nCopy);
    m_pCur += nCopy;
    UINT nLeft = nSize - nCopy;
    pSrc += nCopy;
#ifdef SRO_CLIENT
    if (nLeft)
    {
        Flush();
        m_pFileManager->Write(m_hFile, pSrc, nLeft, &m_dwWritten);
        if (nLeft != m_dwWritten)
            abort();
    }
#else
    if (nLeft)
    {
        Flush();
        UINT nPages = nLeft - (nLeft & 0xFFF);
        m_pFileManager->Write(m_hFile, pSrc, nPages, &m_dwWritten);
        if (nPages != m_dwWritten)
            abort();
        UINT nRest = nLeft & 0xFFF;
        memcpy(m_pCur, pSrc + nPages, nRest);
        m_pCur += nRest;
    }
#endif
}

DWORD CJArchiveFm::SkipBlock()
{
    int nSize;
    ReadValue(nSize);
    if (!m_bWrite && nSize >= 0 && nSize <= (int)(m_pEnd - m_pCur))
    {
        m_pCur += nSize;
        return (DWORD)(INT_PTR)m_pCur;
    }
    Flush();
    return m_pFileManager->Seek(m_hFile, nSize, FILE_CURRENT);
}

bool CJArchiveFm::TryReadString(std::string& str)
{
    UINT nLeft;
    if (!TryReadValue(nLeft))
        return false;
    std::string result;
    while (nLeft)
    {
        // Grow only for data actually present, even if the length itself is corrupt.
        const UINT n = nLeft < sizeof(m_abBuffer) ? nLeft : sizeof(m_abBuffer);
        if (!EnsureBuffered(n))
            return false;
        result.append(reinterpret_cast<const char*>(m_pCur), n);
        m_pCur += n;
        nLeft -= n;
    }
    str.swap(result);
    return true;
}

CJArchiveFm& CJArchiveFm::ReadString(std::string& str)
{
    // Grow only for bytes actually present; a corrupt length must not force a huge allocation.
    if (!TryReadString(str))
        str.clear();
    return *this;
}
