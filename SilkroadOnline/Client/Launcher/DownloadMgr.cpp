#include "Launcher/StdAfx.h"

#include "Launcher/DownloadMgr.h"

#include <stdlib.h>
#include <string.h>

#include "Launcher/ClientNet.h"
#include "Launcher/DownloadWindow.h"
#include "Launcher/FStream.h"
#include "Launcher/LauncherConfig.h"

namespace
{
    // Element of launcher\refresources.txt.
    const int REF_DOWNLOAD_WINDOW = 2;

    // A string field: its length, then length + 1 bytes (nothing for an empty string).
    void WriteInfoString(CFStream& stream, const char* pszText)
    {
        int nLength = lstrlenA(pszText);
        stream.Write(&nLength, 4);
        if (nLength >= 1)
            stream.Write(pszText, nLength + 1);
    }

    // 0x43c540
    void WriteFileInfo(CFStream& stream, const DOWNLOAD_FILE* pFile)
    {
        DWORD dwID = pFile->dwID;
        stream.Write(&dwID, 4);
        DWORD dwSize = pFile->dwSize;
        stream.Write(&dwSize, 4);
        BYTE bPacked = pFile->bPacked;
        stream.Write(&bPacked, 1);
        WriteInfoString(stream, pFile->szName);
        WriteInfoString(stream, pFile->szLocalPath);
        WriteInfoString(stream, pFile->szPath);
        FILETIME ftReceived = pFile->ftReceived;
        stream.Write(&ftReceived, 8);
    }

    // 0x43d050: a string field; str is left alone for a length <= 0 or one longer than the
    // rest of the file.
    void ReadInfoString(CFStream& stream, LString* pstr)
    {
        int nLength = 0;
        stream.Read(&nLength, 4);
        if (nLength > 0 && stream.m_nReadPos + (size_t)nLength + 1 <= (size_t)stream.m_lSize)
        {
            char* pszText = (char*)operator new(nLength + 1);
            stream.Read(pszText, nLength + 1);
            pszText[nLength] = 0;
            pstr->assign(pszText, strlen(pszText));
            operator delete(pszText);
        }
    }

    // 0x43d0c0
    // The strings are cut to the MAX_PATH fields.
    CFStream& ReadFileInfo(CFStream& stream, DOWNLOAD_FILE* pFile)
    {
        LString str;
        stream.Read(&pFile->dwID, 4);
        stream.Read(&pFile->dwSize, 4);
        stream.Read(&pFile->bPacked, 1);
        ReadInfoString(stream, &str);
        strncpy_s(pFile->szName, sizeof(pFile->szName), str.c_str(), _TRUNCATE);
        str.erase();
        ReadInfoString(stream, &str);
        strncpy_s(pFile->szLocalPath, sizeof(pFile->szLocalPath), str.c_str(), _TRUNCATE);
        str.erase();
        ReadInfoString(stream, &str);
        strncpy_s(pFile->szPath, sizeof(pFile->szPath), str.c_str(), _TRUNCATE);
        str.erase();
        stream.Read(&pFile->ftReceived, 8);
        return stream;
    }
}

void DOWNLOAD_FILE::CopyFrom(const CLIENT_PATCH_FILE& file)
{
    dwID = file.dwID;
    dwSize = file.dwSize;
    bPacked = file.bPacked;
    strcpy_s(szName, sizeof(szName), file.szName);
    strcpy_s(szLocalPath, sizeof(szLocalPath), file.szLocalPath);
    strcpy_s(szPath, sizeof(szPath), file.szPath);
    ftReceived = file.ftLastWrite;
}

CDownloadMgr::CDownloadMgr()
{
    Reset();
}

CDownloadMgr::~CDownloadMgr()
{
    Release();
}

void CDownloadMgr::Reset()
{
    m_pParent = NULL;
    m_pWindow = NULL;
    m_strClientPath = "";
    m_strInfoFile = "";
    m_dwVersion = 0;
    m_dwFileCount = 0;
    m_mapFiles.clear();
}

void CDownloadMgr::CreateDownloadWindow()
{
    REF_RECT ref = GetRefRect(REF_DOWNLOAD_WINDOW);
    int nRight = ref.nX + ref.nWidth;
    int nBottom = ref.nY + ref.nHeight;
    m_pWindow = new CDownloadWindow(NULL);
    m_pWindow->Create(CDownloadWindow::IDD, m_pParent);
    m_pWindow->MoveWindow(ref.nX, ref.nY, nRight - ref.nX, nBottom - ref.nY, TRUE);
    m_pWindow->Init();
}

BYTE CDownloadMgr::Start(CWnd* pParent, DWORD dwNewVersion, const char* pszClientPath,
                         BOOL bResume, ClientPatchFileList* pFiles)
{
    m_pParent = pParent;
    CreateDownloadWindow();
    if (!pszClientPath)
        return DOWNLOAD_START_NO_PATH;

    m_strClientPath = pszClientPath;
    char szTempDir[MAX_PATH];
    char szInfoFile[MAX_PATH];
    _makepath_s(szTempDir, sizeof(szTempDir), NULL, m_strClientPath.GetBuffer(0), "TempPath", NULL);
    _makepath_s(szInfoFile, sizeof(szInfoFile), NULL, szTempDir, "DNINF", "dat");
    m_strInfoFile = szInfoFile;
    DeleteFiles();

    if (bResume == 1)
    {
        DWORD dwVersion = 0;
        if (ReadInfoVersion(&dwVersion) == 1 && dwVersion == dwNewVersion)
        {
            LoadInfo();
            DeleteInfoFile();
        }
    }
    RemoveReceived(pFiles);
    if (!CheckDiskSpace(pFiles))
        return DOWNLOAD_START_NO_DISK;
    m_dwVersion = dwNewVersion;
    return DOWNLOAD_START_OK;
}

void CDownloadMgr::Release()
{
    if (m_pWindow)
    {
        ::SendMessageA(m_pWindow->m_hWnd, WM_CLOSE, 0, 0);
        if (m_pWindow)
        {
            delete m_pWindow;
            m_pWindow = NULL;
        }
    }
    SaveInfo();
    DeleteFiles();
    Reset();
}

void CDownloadMgr::ShowDownloadWindow()
{
    m_pWindow->ShowProgress();
}

BOOL CDownloadMgr::UpdateProgress(WPARAM, CLIENTNET_SHARED* pShared)
{
    if (m_pWindow)
        return m_pWindow->UpdateProgress(pShared);
    return FALSE;
}

int CDownloadMgr::AddReceivedFile(CLIENT_PATCH_FILE* pFile)
{
    DOWNLOAD_FILE* pKnown = Find(pFile->dwID);
    if (pKnown)
    {
        pKnown->ftReceived = pFile->ftLastWrite;
        return 1;
    }
    DOWNLOAD_FILE* pNew = new DOWNLOAD_FILE;
    pNew->CopyFrom(*pFile);
    m_mapFiles.insert(DownloadFileMap::value_type(pNew->dwID, pNew));
    return 1;
}

BOOL CDownloadMgr::FinishDownload()
{
    char szPath[MAX_PATH];
    _makepath_s(szPath, sizeof(szPath), NULL, m_strClientPath.GetBuffer(0), "TempPath", NULL);
    _makepath_s(szPath, sizeof(szPath), NULL, szPath, "Replace", "pk");
    DeleteFileA(szPath);

    CFStream stream;
    if (!stream.Open(szPath, 1))
        return FALSE;

    BYTE byRecord = DOWNLOAD_RECORD_BEGIN;
    stream.Write(&byRecord, 1);
    for (DownloadFileMap::iterator it = m_mapFiles.begin(); it != m_mapFiles.end(); ++it)
    {
        // Packed files went into their pack files already.
        DOWNLOAD_FILE* pFile = it->second;
        if (pFile && !pFile->bPacked)
        {
            byRecord = DOWNLOAD_RECORD_FILE;
            stream.Write(&byRecord, 1);
            WriteInfoString(stream, pFile->szPath);
            WriteInfoString(stream, pFile->szName);
        }
    }
    byRecord = DOWNLOAD_RECORD_END;
    stream.Write(&byRecord, 1);
    stream.Close();
    return TRUE;
}

int CDownloadMgr::ReadInfoVersion(DWORD* pdwVersion)
{
    CFStream stream;
    if (stream.Open(m_strInfoFile.GetBuffer(0), 0) == 1)
    {
        stream.Read(pdwVersion, 4);
        stream.Close();
        return 1;
    }
    *pdwVersion = 0;
    stream.Close();
    return 0;
}

BOOL CDownloadMgr::DeleteInfoFile()
{
    if (m_strInfoFile.GetLength() <= 0)
        return FALSE;
    return DeleteFileA(m_strInfoFile.GetBuffer(0));
}

// A record that reaches the end of the file (where the next record type should follow) is cut
// off: the reading ends there.
BOOL CDownloadMgr::LoadInfo()
{
    CFStream stream;
    if (stream.Open(m_strInfoFile.GetBuffer(0), 0) != 1)
        return FALSE;

    DWORD dwVersion;
    BYTE byRecord;
    stream.Read(&dwVersion, 4);
    stream.Read(&byRecord, 1);
    m_dwVersion = dwVersion;
    while (byRecord != DOWNLOAD_RECORD_END)
    {
        DOWNLOAD_FILE file;
        ReadFileInfo(stream, &file);
        if (stream.m_nReadPos >= (size_t)stream.m_lSize)
            break;
        stream.Read(&byRecord, 1);
        if (IsReceivedFileTime(&file, file.ftReceived.dwLowDateTime,
                               file.ftReceived.dwHighDateTime) == 1)
        {
            AddFile(&file, 0);
        }
    }
    stream.Close();
    return m_mapFiles.size() != 0;
}

void CDownloadMgr::SaveInfo()
{
    DeleteInfoFile();
    if (m_mapFiles.size() >= m_dwFileCount)
        return;

    char szDrive[_MAX_DRIVE];
    char szDir[_MAX_DIR];
    char szPath[MAX_PATH];
    _splitpath_s(m_strInfoFile.GetBuffer(0), szDrive, sizeof(szDrive), szDir, sizeof(szDir), NULL, 0, NULL, 0);
    _makepath_s(szPath, sizeof(szPath), szDrive, szDir, NULL, NULL);
    CreateDirectoryA(szPath, NULL);

    CFStream stream;
    if (stream.Open(m_strInfoFile.GetBuffer(0), 1) == 1)
    {
        DWORD dwVersion = m_dwVersion;
        stream.Write(&dwVersion, 4);
        BYTE byRecord;
        for (DownloadFileMap::iterator it = m_mapFiles.begin(); it != m_mapFiles.end(); ++it)
        {
            if (it->second)
            {
                byRecord = DOWNLOAD_RECORD_FILE;
                stream.Write(&byRecord, 1);
                WriteFileInfo(stream, it->second);
            }
        }
        byRecord = DOWNLOAD_RECORD_END;
        stream.Write(&byRecord, 1);
    }
}

int CDownloadMgr::GetReceivedFileTime(const DOWNLOAD_FILE* pFile, FILETIME* pft)
{
    if (pFile->bPacked == 1)
        return g_pClientNet->GetFileTime(pFile->szLocalPath, pft);

    CString strPath = m_strClientPath + "\\" + "TempPath" + "\\" + pFile->szName;
    HANDLE hFile = CreateFileA(strPath.GetBuffer(0), GENERIC_READ, FILE_SHARE_READ, NULL,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile != INVALID_HANDLE_VALUE)
    {
        FILETIME ftCreation;
        FILETIME ftLastAccess;
        FILETIME ftLastWrite;
        if (GetFileTime(hFile, &ftCreation, &ftLastAccess, &ftLastWrite) == 1)
        {
            CloseHandle(hFile);
            *pft = ftLastWrite;
            return 1;
        }
        CloseHandle(hFile);
    }
    return 0;
}

BOOL CDownloadMgr::IsReceivedFileTime(const DOWNLOAD_FILE* pFile, DWORD dwLow, DWORD dwHigh)
{
    FILETIME ft;
    if (GetReceivedFileTime(pFile, &ft) != 1)
        return FALSE;
    return dwHigh == ft.dwHighDateTime && dwLow == ft.dwLowDateTime;
}

DOWNLOAD_FILE* CDownloadMgr::Find(DWORD dwID)
{
    DownloadFileMap::iterator it = m_mapFiles.find(dwID);
    if (it == m_mapFiles.end())
        return NULL;
    return it->second;
}

BOOL CDownloadMgr::AddFile(const DOWNLOAD_FILE* pFile, int)
{
    if (Find(pFile->dwID))
        return FALSE;
    DOWNLOAD_FILE* pNew = new DOWNLOAD_FILE;
    memcpy(pNew, pFile, sizeof(DOWNLOAD_FILE));
    m_mapFiles.insert(DownloadFileMap::value_type(pNew->dwID, pNew));
    return TRUE;
}

BOOL CDownloadMgr::RemoveReceived(ClientPatchFileList* pFiles)
{
    if (!pFiles)
        return TRUE;

    m_dwFileCount = (DWORD)pFiles->size();
    ClientPatchFileList::iterator it = pFiles->begin();
    while (it != pFiles->end())
    {
        CLIENT_PATCH_FILE* pFile = *it;
        if (Find(pFile->dwID))
        {
            it = pFiles->erase(it);
            delete pFile;
        }
        else
        {
            ++it;
        }
    }
    return TRUE;
}

void CDownloadMgr::DeleteFiles()
{
    for (DownloadFileMap::iterator it = m_mapFiles.begin(); it != m_mapFiles.end(); ++it)
    {
        if (it->second)
            delete it->second;
    }
    m_mapFiles.clear();
}

// The size of the files still to download (the patch list after RemoveReceived).
void CDownloadMgr::GetTotalSize(const ClientPatchFileList* pFiles, ULONGLONG* pqwSize)
{
    *pqwSize = 0;
    if (!pFiles)
        return;
    for (ClientPatchFileList::const_iterator it = pFiles->begin(); it != pFiles->end(); ++it)
    {
        if (*it)
            *pqwSize += (*it)->dwSize;
    }
}

BOOL CDownloadMgr::CheckDiskSpace(const ClientPatchFileList* pFiles)
{
    char szDrive[64];
    memset(szDrive, 0, sizeof(szDrive));
    _splitpath_s(m_strClientPath.GetBuffer(0), szDrive, sizeof(szDrive), NULL, 0, NULL, 0, NULL, 0);
    strcat_s(szDrive, sizeof(szDrive), "\\");

    ULARGE_INTEGER qwFreeToCaller;
    ULARGE_INTEGER qwTotal;
    ULARGE_INTEGER qwTotalFree;
    if (!GetDiskFreeSpaceExA(szDrive, &qwFreeToCaller, &qwTotal, &qwTotalFree))
        return FALSE;
    ULONGLONG qwSize;
    GetTotalSize(pFiles, &qwSize);
    return qwFreeToCaller.QuadPart >= qwSize;
}
