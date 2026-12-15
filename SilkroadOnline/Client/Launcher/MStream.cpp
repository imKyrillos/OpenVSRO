#include "Launcher/MStream.h"

#include <stdio.h>
#include <string.h>

CMStream::CMStream()
{
    m_dw8 = 0;
    m_dwSize = 0;
    m_dwLimit = 0;
    m_pCur = NULL;
    m_dw18 = 0;
    m_dwRead = 0;
}

CMStream::~CMStream()
{
    Clear();
}

void CMStream::Clear()
{
    if (m_pCur && m_dwLimit != m_dwRead)
    {
        char szMessage[1024];
        // "Read less than the allocated memory size? MSGSIZE[%d] READ[%d]"
        _snprintf_s(szMessage, sizeof(szMessage), _TRUNCATE,
                "\xC7\xD2\xB4\xE7\xB5\xC8 \xB8\xDE\xB8\xF0\xB8\xAE \xBB\xE7\xC0\xCC\xC1\xEE"
                "\xBA\xB8\xB4\xD9 \xB4\xFA \xC0\xD0\xBE\xEE\x9BX? MSGSIZE[%d] READ[%d]",
                m_dwLimit, m_dwRead);
        OutputDebugStringA(szMessage);
    }
    m_pCur = NULL;
    m_dw8 = 0;
    m_dwSize = 0;
    m_dwLimit = 0;
    m_dw18 = 0;
    m_dwRead = 0;
}

BOOL CMStream::SetBuffer(void* pData, DWORD dwSize)
{
    if (!pData)
        return FALSE;
    Clear();
    m_pCur = (BYTE*)pData;
    m_dwSize = dwSize;
    m_dwLimit = dwSize;
    m_dw8 = 0;
    return TRUE;
}

void CMStream::Read(void* pBuffer, size_t cb)
{
    if (cb + m_dwRead > m_dwLimit)
    {
        // "Memory: reading data beyond the size?"
        ::MessageBoxA(NULL,
                    "Memory \xBB\xE7\xC0\xCC\xC1\xEE \xC3\xCA\xB0\xFA\xC7\xD8\xBC\xAD "
                    "\xB5\xA5\xC0\xCC\xC5\xCD \xC0\xD0\xC0\xB8\xBD\xC7\xB6\xF3\xB1\xB8?",
                    "BSO", 0);
        return;
    }
    memcpy(pBuffer, m_pCur, cb);
    m_dwRead += cb;
    m_pCur += cb;
}
