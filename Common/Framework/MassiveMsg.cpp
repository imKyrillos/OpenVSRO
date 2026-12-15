#include "MassiveMsg.h"

#include <strsafe.h>

// The 2011 servers break through the DebugBreak import (CMassiveMsg::Read of AgentServer,
// GlobalManager, SR_ShardManager 0x6846a0).
#ifdef JMX_FRAMEWORK_2011
#define MASSIVE_ASSERT_BREAK() DebugBreak()
#else
#define MASSIVE_ASSERT_BREAK() __debugbreak()
#endif

// The file name of the asserts: the 2011 servers have the Source\Common path, the older ones
// (GatewayServer 0x41f6f9 / 0x41f77d, DownloadServer, MachineManager) the framework's own, the
// game client (sro_client 0x4D60F0) the relative name.
#if defined(SRO_CLIENT)
#define MASSIVE_ASSERT_FILE ".\\massivemsg.cpp"
#elif defined(JMX_FRAMEWORK_2011)
#define MASSIVE_ASSERT_FILE "D:\\WORK2005\\Source\\Common\\Framework\\MassiveMsg.cpp"
#else
#define MASSIVE_ASSERT_FILE "D:\\WORK2005\\JMX_ServerFramework\\ServerFramework\\MassiveMsg.cpp"
#endif

IBSNet* g_pBSNet = NULL;

namespace ServerFramework
{

CChunkAllocatorMT<CMassiveMsg> g_MassiveMsgPool MASSIVE_MSG_POOL_ARGS;

CMassiveMsg::CMassiveMsg()
{
    m_bFromPool = 0;
    m_nMode = 2;
    m_pCurMsg = NULL;
    m_nCurrentReadMsg = 0;
    m_wOpcode = 0;
}

// GatewayServer 0x422530.
WORD CMassiveMsg::GetOpcode() const
{
    return m_wOpcode;
}

DWORD CMassiveMsg::GetMode() const
{
    return m_nMode;
}

CMassiveMsg* CMassiveMsg::Alloc(int nMode)
{
    CMassiveMsg* p = g_MassiveMsgPool.Alloc();
    p->m_nMode = nMode;
    p->m_bFromPool = 1;
    p->m_bEncrypted = 0;
    p->m_pCurMsg = NULL;
    return p;
}

void CMassiveMsg::Free()
{
    ReleaseMsgs();
    if (m_bFromPool)
    {
        m_bFromPool = 0;
        g_MassiveMsgPool.Free(this);
    }
}

void CMassiveMsg::ReleaseMsgs()
{
    for (MsgList::iterator it = m_MsgList.begin(); it != m_MsgList.end(); ++it)
    {
        CMsg* pMsg = *it;
        pMsg->SkipRemaining();
        g_pBSNet->ReleaseMsg(pMsg);
    }
    m_MsgList.clear();
}

void CMassiveMsg::BeginNewPacket()
{
    CMsg* pMsg = g_pBSNet->AllocMsg(m_bEncrypted);
    pMsg->SetOpcode(MASSIVE_MSG_OPCODE);
    BYTE bPart = 0;
    pMsg->WriteBytes(&bPart, 1);
    m_MsgList.push_back(pMsg);
    m_pCurMsg = pMsg;
}

static int RemainingSpace(CMsg* pMsg)
{
    if (pMsg->m_wWritePos > pMsg->m_nCapacity)
        BSAssertFail();
    return pMsg->m_nCapacity - pMsg->m_wWritePos;
}

// A write that does not fit fills the current packet and goes on in new ones, as many as it
// takes (the original split over exactly one new packet; more made CMsg::WriteBytes throw).
void CMassiveMsg::Write(const void* pSrc, int nLen)
{
    if (m_nMode != MASSIVE_MODE_WRITE)
        BSAssertFail();

    if (!m_pCurMsg)
        BeginNewPacket();
    const BYTE* p = (const BYTE*)pSrc;
    for (;;)
    {
        CMsg* pCur = m_pCurMsg;
        if (pCur->m_wWritePos > pCur->m_nCapacity)
            BSAssertFail();
        if ((WORD)pCur->m_nCapacity == pCur->m_wWritePos)
        {
            BeginNewPacket();
            pCur = m_pCurMsg;
        }
        int nRoom = (WORD)(pCur->m_nCapacity - pCur->m_wWritePos);
        int nPart = nLen < nRoom ? nLen : nRoom;
        pCur->WriteBytes(p, (WORD)nPart);
        p += nPart;
        nLen -= nPart;
        if (nLen <= 0)
            return;
    }
}

void CMassiveMsg::WriteString(const char* psz)
{
    WORD wLen = (WORD)lstrlenA(psz);
    Write(&wLen, 2);
    if (wLen)
        Write(psz, wLen);
}

// SR_ShardManager 0x403B20 takes the low WORD of the stored length, even for embedded NULs.
CMassiveMsg* CMassiveMsg::WriteString(const std::string& str)
{
    WORD wLen = (WORD)str.size();
    Write(&wLen, 2);
    if (wLen)
        Write(str.data(), wLen);
    return this;
}

// Like Write, a read goes on over as many parts as it takes (the original crossed at most one
// part boundary). Past the last part it throws (int)0 like CMsg::ReadBytes (the original
// indexed past the list).
void CMassiveMsg::Read(void* pDst, int nLen)
{
    if (m_nMode != MASSIVE_MODE_READ)
        BSAssertFail();

    BYTE* p = (BYTE*)pDst;
    for (;;)
    {
        CMsg* pCur = m_pCurMsg;
        WORD wUnread = pCur->GetUnreadSize();
        if (nLen <= wUnread)
        {
            pCur->ReadBytes(p, (WORD)nLen);
            return;
        }
        if (wUnread)
        {
            pCur->ReadBytes(p, wUnread);
            p += wUnread;
            nLen -= wUnread;
        }
        ++m_nCurrentReadMsg;
        // The original file name and lines (0x9561BE: 89, 0x956247: 99).
        if (!((size_t)m_nCurrentReadMsg < m_MsgList.size())
            && !BSAssertDialog(wUnread ? 99 : 89, MASSIVE_ASSERT_FILE,
                               "(size_t)m_nCurrentReadMsg < m_MsgList.size()"))
            MASSIVE_ASSERT_BREAK();
        if ((size_t)m_nCurrentReadMsg >= m_MsgList.size())
            throw 0;
        m_pCurMsg = m_MsgList[m_nCurrentReadMsg];
    }
}

void CMassiveMsg::SendTo(DWORD dwSessionID, BOOL bKeep)
{
    if (m_MsgList.size())
    {
        CMsg* pHeader = g_pBSNet->AllocMsg(m_bEncrypted);
        pHeader->SetOpcode(MASSIVE_MSG_OPCODE);
        BYTE bHeader = 1;
        WORD wCount = (WORD)m_MsgList.size();
        pHeader->WriteBytes(&bHeader, 1);
        pHeader->WriteBytes(&wCount, 2);
        pHeader->WriteBytes(&m_wOpcode, 2);
        g_pBSNet->SendMsg(dwSessionID, pHeader);
        g_pBSNet->ReleaseMsg(pHeader);

        for (MsgList::iterator it = m_MsgList.begin(); it != m_MsgList.end(); ++it)
            g_pBSNet->SendMsg(dwSessionID, *it);
    }

    if (!bKeep)
    {
        ReleaseMsgs();
        Free();
    }
}

enum { MASSIVE_MAX_PARTS = 1024 };

// sro_client 0x4D6430 has no check.
void CMassiveMsg::SetRecvHeader(WORD wOpcode, WORD wPartCount)
{
    if (wPartCount == 0 || wPartCount > MASSIVE_MAX_PARTS)
        throw 0;  // Part count comes from the wire; cap it so a peer cannot exhaust memory.
    m_wPendingParts = wPartCount;
    m_wOpcode = wOpcode;
#ifndef SRO_CLIENT
    if (m_MsgList.size())
        BSAssertFail();
#endif
}

// Returns true once the last part arrived. sro_client 0x4D6440 has no check.
bool CMassiveMsg::AddRecvPart(CMsg* pMsg)
{
    if (!m_wPendingParts || m_MsgList.size() >= MASSIVE_MAX_PARTS)
        throw 0;
#ifndef SRO_CLIENT
    if (!m_wPendingParts)
        BSAssertFail();
#endif
    InterlockedIncrement(&pMsg->m_lRefCount);
    m_MsgList.push_back(pMsg);
    m_nCurrentReadMsg = 0;
    m_pCurMsg = *m_MsgList.begin();
    return --m_wPendingParts == 0;
}

// Switches a filled message to reading and skips the part byte of every packet.
void CMassiveMsg::BeginRead()
{
    if (m_nMode != MASSIVE_MODE_WRITE)
        BSAssertFail();
    if (m_MsgList.empty())
        throw 0;
    m_nCurrentReadMsg = 0;
    m_pCurMsg = m_MsgList[0];
    for (MsgList::iterator it = m_MsgList.begin(); it != m_MsgList.end(); ++it)
    {
        BYTE bPart;
        (*it)->Read(bPart);
    }
    m_nMode = MASSIVE_MODE_READ;
}

int CMassiveMsg::GetUnreadSize()
{
    int n = 0;
    for (MsgList::iterator it = m_MsgList.begin(); it != m_MsgList.end(); ++it)
        n += (*it)->GetUnreadSize();
    return n;
}

bool CMassiveMsg::AppendFrom(CMassiveMsg* pSrc, BOOL bUnreadOnly)
{
    if (!pSrc->m_MsgList.size())
        return false;

    for (MsgList::iterator it = pSrc->m_MsgList.begin(); it != pSrc->m_MsgList.end(); ++it)
    {
        CMsg* pMsg = *it;
        if (!pMsg->GetPayloadSize())
            return false;
        if (bUnreadOnly)
        {
            Write(pMsg->m_pData + pMsg->m_wReadPos, pMsg->GetUnreadSize());
        }
        else
        {
            WORD wPayload = pMsg->GetPayloadSize();
            if (pMsg->m_nCapacity <= MSG_HEADER_SIZE)
                BSAssertFail();
            Write(pMsg->m_pData + MSG_HEADER_SIZE + 1, wPayload - 1);
        }
    }
    return true;
}

char* CMassiveMsg::FormatDesc(char* pszOut)
{
    *pszOut = 0;
    const char* pszDir;
    if (m_wOpcode & MSG_OP_REQ)
        pszDir = "Req";
    else if (m_wOpcode & MSG_OP_ACK)
        pszDir = "Ack";
    else
        pszDir = "NoDir";

    if (StringCchPrintfA(pszOut, 0xFF, "(Massive)%s:0x%x (%d), %d", pszDir, m_wOpcode & 0xFFF,
                         m_wOpcode >> 12, GetUnreadSize()))
    {
        BSAssertFail();
        return NULL;
    }
    return pszOut;
}

// The read cursor is restored on every path after the type byte (the original left it
// advanced on two early returns).
WORD GetMassiveOpcode(CMsg* pMsg, CMassiveMsg* pMassive)
{
    if (!pMsg)
        return 0;

    WORD wSavedPos = pMsg->m_wReadPos;
    WORD wUnread = pMsg->GetUnreadSize();
    WORD wOpcode = 0;
    if (!wUnread)
        return 0;

    BYTE bType;
    pMsg->Read(bType);
    if (bType == 1)
    {
        if (pMassive)
        {
            pMsg->m_wReadPos = wSavedPos;
            return 0;
        }
        if (wUnread >= 5)
        {
            WORD wCount;
            pMsg->Read(wCount);
            pMsg->Read(wOpcode);
        }
    }
    else
    {
        if (!pMassive)
        {
            pMsg->m_wReadPos = wSavedPos;
            return 0;
        }
        wOpcode = pMassive->m_wOpcode;
    }

    if (wSavedPos >= MSG_HEADER_SIZE && wSavedPos <= pMsg->m_nCapacity)
        pMsg->m_wReadPos = wSavedPos;
    return wOpcode;
}

} // namespace ServerFramework
