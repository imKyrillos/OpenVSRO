#include "FileDialog.h"

#include <string.h>

#include "GFXFileManager/FileManager.h"
#include "CFMFile.h"
#include "FM_FIND_DATA.h"
#include "FM_FIND_HANDLE.h"
#include "SPackObj.h"
#include "resource.h"

// FileDialog.cpp: the procedure of the file dialog (IDD_FILE_DIALOG) and its list filling. All
// state is in g_FMFile (ShowFileDialog sets m_pFM / m_param before the dialog starts).

// 0x10039000: the day-of-week names of the date column (CP949: Sun, Mon, ... Sat).
static char s_aszDayOfWeek[7][4] =
{
    "\xC0\xCF", "\xBF\xF9", "\xC8\xAD", "\xBC\xF6", "\xB8\xF1", "\xB1\xDD", "\xC5\xE4",
};

// The date column text of a find record (its creation time, local time).
static void FormatFileDate(char* pszOut, const FM_FIND_DATA& findData)
{
    FILETIME ftCreate = findData.ftCreate;
    FILETIME ftLocal;
    SYSTEMTIME st;
    FileTimeToLocalFileTime(&ftCreate, &ftLocal);
    FileTimeToSystemTime(&ftLocal, &st);
    // Original format text (with its stray "%:").
    wsprintfA(pszOut, "%04d-%02d-%02d %s %02d:%02d%:%02d", st.wYear, st.wMonth, st.wDay,
              s_aszDayOfWeek[st.wDayOfWeek], st.wHour, st.wMinute, st.wSecond);
}

// 0x10001005: the filter edit, the directory edit and the list refilled from the current
// directory: the directories ("[name]", "[Folder] ", date) first, then the files matching the
// filter (name, size, date).
static void FillFileList()
{
    IFileManager* pManager = g_FMFile.m_pFM;

    HWND hType = GetDlgItem(g_FMFile.m_hDialog, IDC_FILE_TYPE);
    if (g_FMFile.m_param.pszFilter != NULL)
        SetWindowTextA(hType, g_FMFile.m_param.pszFilter);
    else
        SetWindowTextA(hType, "*.*");
    pManager->GetCurrentDirectory(255, g_FMFile.m_szDirPath);
    SetWindowTextA(GetDlgItem(g_FMFile.m_hDialog, IDC_DIR_PATH), g_FMFile.m_szDirPath);

    g_FMFile.DeleteAllItems();
    g_FMFile.m_nDirCount = 0;
    g_FMFile.m_nFileCount = 0;

    int nItem = 0;
    FM_FIND_HANDLE findHandle;
    FM_FIND_DATA findData;

    pManager->FindFirstFile(&findHandle, "*.*", &findData);
    if (findHandle.bFound)
    {
        char szText[256];
        do
        {
            if ((findData.byType & PACK_OBJ_DIRECTORY) && findData.szName[0] != '.')
            {
                strcpy_s(szText, sizeof(szText), "[");
                strcat_s(szText, sizeof(szText), findData.szName);
                strcat_s(szText, sizeof(szText), "]");
                g_FMFile.InsertItem(nItem, szText);
                g_FMFile.AddItem("[Folder] ");
                FormatFileDate(szText, findData);
                g_FMFile.AddItem(szText);
                // Original: a directory also counts as a file and takes two item indexes.
                ++g_FMFile.m_nFileCount;
                nItem += 2;
                ++g_FMFile.m_nDirCount;
            }
            pManager->FindNextFile(&findHandle, &findData);
        }
        while (findHandle.bFound);
        pManager->FindClose(&findHandle);
    }

    const char* pszFilter = g_FMFile.m_param.pszFilter != NULL ? g_FMFile.m_param.pszFilter
                                                               : "*.*";
    pManager->FindFirstFile(&findHandle, pszFilter, &findData);
    if (!findHandle.bFound)
        return;
    char szText[128];
    do
    {
        if (!(findData.byType & PACK_OBJ_DIRECTORY))
        {
            g_FMFile.InsertItem(nItem, findData.szName);
            // Below 1 KB the size is rounded up to whole KB.
            DWORD dwSize = findData.dwSize;
            if (dwSize < 0x400)
                wsprintfA(szText, "%d KB ", (dwSize + 1023) >> 10);
            else if (dwSize < 0x100000)
                wsprintfA(szText, "%d KB ", dwSize >> 10);
            else
                wsprintfA(szText, "%d,%03d KB ", dwSize >> 20, (dwSize >> 10) & 0x3FF);
            g_FMFile.AddItem(szText);
            FormatFileDate(szText, findData);
            g_FMFile.AddItem(szText);
            ++nItem;
            ++g_FMFile.m_nFileCount;
        }
        pManager->FindNextFile(&findHandle, &findData);
    }
    while (findHandle.bFound);
    pManager->FindClose(&findHandle);
}

// The double click on a row: a file ends the dialog with OK, a directory ("[name]") is entered
// when the caller allows it.
static void OnListDblClick()
{
    int nItem = g_FMFile.m_nClickedItem;
    if (nItem < 0 || g_FMFile.m_nDirCount + g_FMFile.m_nFileCount == 0)
        return;

    char szText[256];
    g_FMFile.GetItemText(nItem, 0, szText, 255);
    if (nItem >= g_FMFile.m_nDirCount)
    {
        EndDialog(g_FMFile.m_hDialog, IDOK);
        return;
    }
    if (!g_FMFile.m_bAllowSubDir)
        return;
    int nLength = (int)strlen(szText);
    if (nLength > 2)
    {
        szText[nLength - 1] = '\0';     // "[name]" -> "name"
        g_FMFile.m_pFM->SetCurrentDirectory(szText + 1);
        FillFileList();
    }
}

// The click on a row: a file's name goes to the name edit (and the directory path is refreshed),
// anything else clears it.
static void OnListClick()
{
    HWND hName = GetDlgItem(g_FMFile.m_hDialog, IDC_FILE_NAME);
    int nItem = g_FMFile.m_nClickedItem;
    g_FMFile.m_szFileName[0] = '\0';
    if (nItem < 0 || g_FMFile.m_nDirCount + g_FMFile.m_nFileCount == 0)
    {
        SetWindowTextA(hName, "");
        return;
    }

    char szText[256];
    g_FMFile.GetItemText(nItem, 0, szText, 255);
    if (nItem >= g_FMFile.m_nDirCount)
    {
        g_FMFile.m_pFM->GetCurrentDirectory(255, g_FMFile.m_szDirPath);
        strcpy_s(g_FMFile.m_szFileName, sizeof(g_FMFile.m_szFileName), szText);
        SetWindowTextA(hName, szText);
    }
    else
    {
        SetWindowTextA(hName, "");
    }
}

// 0x100013EA
INT_PTR CALLBACK DialogFunc(HWND hDlg, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    if (g_FMFile.m_hDialog != NULL)
        g_FMFile.OnMessage(uMsg, wParam, lParam);

    switch (uMsg)
    {
    case WM_DESTROY:
        g_FMFile.Reset();
        break;

    case WM_MEASUREITEM:
        g_FMFile.OnMeasureItem((MEASUREITEMSTRUCT*)lParam);
        break;

    case WM_NOTIFY:
        if (wParam == g_FMFile.m_wId)
        {
            UINT nCode = ((NMHDR*)lParam)->code;
            if (nCode == NM_DBLCLK)
                OnListDblClick();
            else if (nCode == NM_CLICK)
                OnListClick();
        }
        break;

    case WM_INITDIALOG:
        SetWindowTextA(hDlg, g_FMFile.m_bOpen ? "Open" : "Write");
        g_FMFile.m_pFM->SetHwnd(hDlg);
        g_FMFile.m_hDialog = hDlg;
        g_FMFile.Attach(hDlg, IDC_FILE_LIST);
        g_FMFile.InsertColumn(0, "Name", 170, LVCFMT_LEFT);
        g_FMFile.InsertColumn(1, "Size", 100, LVCFMT_RIGHT);
        g_FMFile.InsertColumn(2, "Date/Time", 170, LVCFMT_LEFT);
        FillFileList();
        return TRUE;

    case WM_COMMAND:
        switch (LOWORD(wParam))
        {
        case IDOK:
            GetWindowTextA(GetDlgItem(g_FMFile.m_hDialog, IDC_FILE_NAME), g_FMFile.m_szFileName,
                           255);
            if (g_FMFile.m_szFileName[0] != '\0')
                EndDialog(hDlg, IDOK);
            return TRUE;
        case IDCANCEL:
            EndDialog(hDlg, IDCANCEL);
            return TRUE;
        case IDC_DIR_UP:
            if (g_FMFile.m_bAllowSubDir)
            {
                g_FMFile.m_pFM->SetCurrentDirectory("..");
                FillFileList();
                SetWindowTextA(GetDlgItem(g_FMFile.m_hDialog, IDC_FILE_NAME), "");
                g_FMFile.m_szFileName[0] = '\0';
            }
            break;
        }
        break;
    }
    return FALSE;
}
