#include "Msg.h"

#include <stdio.h>

CMsg::CMsg()
{
    ZeroMemory(&m_Overlapped, sizeof(m_Overlapped));
    m_dw32 = 1;
    m_bReadForward = 1;
    m_dw28 = 0;
    m_dwIoType = 2;
    m_dw24 = 0;
    m_wReadPos = 0;
    m_wWritePos = 0;
    m_dw4160 = 0;
    m_lRefCount = 0;
    // The original copies the uninitialised m_pData into m_WsaBuf.buf before setting it;
    // AttachBuffer overwrites the buffer right after anyway.
    m_pData = NULL;
    AttachBuffer(m_InlineBuf, MSG_INLINE_BUF_SIZE);
    m_pExtBuf = NULL;
    m_lInUse = 0;
}

CMsg::~CMsg()
{
    FreeExtBuffer();
}

void CMsg::Reset(DWORD)
{
    m_wWritePos = MSG_HEADER_SIZE;
    m_wReadPos = MSG_HEADER_SIZE;
    m_bReadForward = 1;
    m_lRefCount = 0;
    m_dwSessionID = 0;
    m_pOwner = NULL;
    m_dw4160 = 0;
    AttachBuffer(m_InlineBuf, MSG_INLINE_BUF_SIZE);
    *(DWORD*)m_pData = 0;
    *(WORD*)(m_pData + 4) = 0;
    FreeExtBuffer();
}

// Points the header fields at a new buffer and carries the 6 header bytes over.
void CMsg::AttachBuffer(BYTE* pBuf, int nCapacity)
{
    BYTE* pOld = m_pData;
    if (pOld == pBuf)
        return;

    m_nCapacity = nCapacity;
    m_pOpcode = (WORD*)(pBuf + 2);
    m_pCount = pBuf + 4;
    m_pData = pBuf;
    m_pSize = (WORD*)pBuf;
    m_pCrc = pBuf + 5;
    if (pOld)
    {
        *(DWORD*)pBuf = *(DWORD*)pOld;
        *(WORD*)(pBuf + 4) = *(WORD*)(pOld + 4);
    }
    m_WsaBuf.buf = (char*)pBuf;
}

void CMsg::AllocLargeBuffer(WORD wSize)
{
    if (wSize < MSG_HEADER_SIZE)
        throw 0;
    // AttachBuffer copies the header, so keep its source alive through the switch.
    BYTE* pNew = (BYTE*)operator new(wSize);
    AttachBuffer(pNew, wSize);
    FreeExtBuffer();
    m_pExtBuf = pNew;
}

void CMsg::FreeExtBuffer()
{
    if (m_pExtBuf)
    {
        operator delete(m_pExtBuf);
        m_pExtBuf = NULL;
    }
}

void CMsg::SetPayloadSize(WORD wSize)
{
#ifndef SRO_CLIENT
    // The client copy (0x4ACE50) has no size check.
    if (wSize > MSG_SIZE_MASK)
        BSAssertFail();
#endif
    *m_pSize = wSize | (*m_pSize & MSG_ENCRYPTED);
}

BYTE* CMsg::PtrAt(int nOffset)
{
    if (nOffset < 0 || nOffset >= m_nCapacity)
    {
        BSAssertFail();
        throw 0;  // BSAssertFail is a no-op in release builds; never hand out an OOB pointer.
    }
    return m_pData + nOffset;
}

void CMsg::WriteBytes(const void* pSrc, WORD wLen)
{
    if (wLen + m_wWritePos > m_nCapacity)
        throw 0;
    memcpy(m_pData + m_wWritePos, pSrc, wLen);
    m_wWritePos += wLen;
    SetPayloadSize((WORD)(m_wWritePos - MSG_HEADER_SIZE));
}

void CMsg::ReadBytes(void* pDst, WORD wLen)
{
    if (wLen + m_wReadPos > m_wWritePos)
        MSG_READ_FAILED();
    memcpy(pDst, m_pData + m_wReadPos, wLen);
    m_wReadPos += wLen;
}

void CMsg::CopyPayloadFrom(CMsg* pSrc, int nMode)
{
    const BYTE* pPayload;
    WORD wLen;
    if (nMode == 1)
    {
        wLen = (WORD)(pSrc->m_wWritePos - pSrc->m_wReadPos);
        pPayload = pSrc->m_pData + pSrc->m_wReadPos;
    }
    else
    {
        wLen = pSrc->GetPayloadSize();
        pPayload = pSrc->PtrAt(MSG_HEADER_SIZE);
    }
    pSrc->SkipRemaining();
    if (wLen + m_wWritePos > m_nCapacity)
        throw 0;
    WriteBytes(pPayload, wLen);
}

CMsg& CMsg::operator<<(const char* psz)
{
    WORD wLen = StringLength(psz ? lstrlenA(psz) : 0, 1);
    WriteBytes(&wLen, 2);
    if (wLen)
        WriteBytes(psz, wLen);
    return *this;
}

CMsg& CMsg::operator<<(const wchar_t* psz)
{
    WORD wLen = StringLength(psz ? lstrlenW(psz) : 0, 2);
    WriteBytes(&wLen, 2);
    if (wLen)
        WriteBytes(psz, 2 * wLen);
    return *this;
}

CMsg& CMsg::operator<<(const std::string& s)
{
    WORD wLen = StringLength(s.size(), 1);
    WriteBytes(&wLen, 2);
    if (wLen)
        WriteBytes(s.data(), wLen);
    return *this;
}

// The WORD prefix is at the front. Reject reverse string reads like a failed ReadBytes.
CMsg& CMsg::operator>>(std::string& s)
{
    WORD wLen = 0;
    if (!m_bReadForward)
        throw 0;
    ReadBytes(&wLen, 2);
    if (!wLen)
    {
        s.clear();
        return *this;
    }
    if (wLen >= GetUnreadSize())
        wLen = GetUnreadSize();
    s.resize(wLen);
    if (wLen)
        ReadBytes(&s[0], wLen);
    return *this;
}

CMsg& CMsg::operator>>(std::wstring& s)
{
    WORD wLen = 0;
    if (!m_bReadForward)
        throw 0;
    ReadBytes(&wLen, 2);
    if (!wLen)
    {
        s.clear();
        return *this;
    }
    WORD wMax = (WORD)(GetUnreadSize() >> 1);
    if (wLen >= wMax)
        wLen = wMax;
    s.resize(wLen);
    if (wLen)
        ReadBytes(&s[0], 2 * wLen);
    return *this;
}

char* CMsg::FormatDebugString(char* pszOut) const
{
    *pszOut = 0;
    WORD wOpcode = *m_pOpcode;
    const char* pszDir;
    if (wOpcode & MSG_OP_REQ)
        pszDir = "Req";
    else if (wOpcode & MSG_OP_ACK)
        pszDir = "Ack";
    else
        pszDir = "NoDir";

    int n = _snprintf_s(pszOut, 0xFF, 0xFE, "%s:0x%x (%d), %d - %d", pszDir, wOpcode & 0xFFF,
                        wOpcode >> 12, *m_pSize & MSG_SIZE_MASK,
                        (short)(m_wWritePos - m_wReadPos));
    if (n < 0)
    {
        pszOut[0xFE] = 0;
        BSAssertFail();
        return NULL;
    }
    return pszOut;
}

// AgentServer 0x43adf0 / 0x409450 / 0x42b960 / 0x408f60.
WORD CMsg::GetReadPos() const
{
    return m_wReadPos;
}

DWORD CMsg::GetSessionID() const
{
    return m_dwSessionID;
}

LONG CMsg::GetRefCount() const
{
    return m_lRefCount;
}

CMsg* CMsg::SetOwner(void* pOwner)
{
    m_pOwner = pOwner;
    return this;
}

// DownloadServer 0x403890.
CMsg* CMsg::RestoreSavedReadCursor()
{
    m_wReadPos = (WORD)m_dw4160;
    m_dw4160 = 0;
    return this;
}

// GatewayServer 0x40b830.
DWORD CMsg::GetIoType() const
{
    return m_dwIoType;
}
