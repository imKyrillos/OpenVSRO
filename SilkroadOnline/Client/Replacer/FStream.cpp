#include "FStream.h"

#include <string.h>

CFStream::CFStream()
{
    m_pFile = NULL;
    m_lStart = 0;
    m_lEnd = 0;
    m_lSize = 0;
    m_nReadPos = 0;
    m_nWritePos = 0;
}

CFStream::~CFStream()
{
    Close();
}

void CFStream::Close()
{
    if (m_pFile != NULL)
    {
        fclose(m_pFile);
        m_pFile = NULL;
    }
    m_lStart = 0;
    m_lEnd = 0;
    m_lSize = 0;
    m_nReadPos = 0;
    m_nWritePos = 0;
    memset(m_szFileName, 0, sizeof(m_szFileName));
}

int CFStream::Open(const char* pszFileName, int nMode)
{
    Close();

    if (pszFileName == NULL)
        return 0;
    m_pFile = fopen(pszFileName, nMode == 0 ? "rb" : "wb");
    if (m_pFile == NULL)
        return 0;
    strcpy_s(m_szFileName, sizeof(m_szFileName), pszFileName);

    m_lStart = ftell(m_pFile);
    if (nMode == 0)
    {
        fseek(m_pFile, 0, SEEK_END);
        m_lEnd = ftell(m_pFile);
        m_lSize = m_lEnd - m_lStart;
        if (m_lSize == 0)
        {
            // "Huh? The file size is 0, what do you want to open it for... read it anyway?"
            ::MessageBoxA(NULL,
                        "\xBF\xC0\xC0\xD7? \xC8\xAD\xC0\xCF \xBB\xE7\xC0\xCC\xC1\xEE\xB0\xA1 "
                        "0\xC0\xCE\xB5\xA5 \xBF\xAD\xBE\xEE\xBC\xAD \xB9\xB9\xC7\xD2\xB6\xF3"
                        "\xB0\xED... \xB9\xB9 \xB1\xD7\xB7\xA1\xB5\xB5 \xC0\xD0\xC0\xBB\xB6\xF3"
                        "\xB0\xED?",
                        "MathLib", 0);
            Close();
            return 0;
        }
    }
    fseek(m_pFile, 0, SEEK_SET);
    return 1;
}

void CFStream::Read(void* pBuffer, size_t cb)
{
    if (pBuffer == NULL || m_pFile == NULL)
        return;
    if (m_lSize < 0 || cb > (size_t)m_lSize || m_nReadPos > (size_t)m_lSize - cb)
    {
        // "File: reading data beyond the file size?"
        ::MessageBoxA(NULL,
                      "File \xBB\xE7\xC0\xCC\xC1\xEE \xC3\xCA\xB0\xFA\xC7\xD8\xBC\xAD "
                      "\xB5\xA5\xC0\xCC\xC5\xCD \xC0\xD0\xC0\xB8\xBD\xC7\xB6\xF3\xB1\xB8?",
                      "BSO", 0);
        return;
    }
    fread(pBuffer, cb, 1, m_pFile);
    m_nReadPos += cb;
}

size_t CFStream::Write(const void* pData, size_t cb)
{
    fwrite(pData, cb, 1, m_pFile);
    m_nWritePos += cb;
    m_lSize = (long)m_nWritePos;
    return m_nWritePos;
}

void CFStream::ReadString(std::string& strString)
{
    int nLength = 0;
    Read(&nLength, sizeof(nLength));
    strString.clear();
    if (0 < nLength)
    {
        const size_t cbRemaining = m_lSize > 0 && m_nReadPos <= (size_t)m_lSize
                                       ? (size_t)m_lSize - m_nReadPos
                                       : 0;
        if (nLength > 16 * 1024 * 1024 || (size_t)nLength + 1 > cbRemaining)
            return;
        char* pszBuffer = (char*)malloc((size_t)nLength + 1);
        if (pszBuffer == NULL)
            return;
        Read(pszBuffer, (size_t)nLength + 1);
        pszBuffer[nLength] = '\0';
        strString = pszBuffer;
        free(pszBuffer);
    }
}
