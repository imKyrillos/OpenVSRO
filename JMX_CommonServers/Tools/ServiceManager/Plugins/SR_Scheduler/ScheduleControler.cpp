#include "ScheduleControler.h"

// The original calls sprintf and strcpy (without the buffer size): C4996 is off here.
#pragma warning(disable : 4996)

#include <commctrl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>

#include "BSLib/Util/DateTimeUtil.h"
#include "BSLib/Util/TimeSpan.h"
#include "BSNet/Msg.h"
#include "Common/Framework/MassiveMsg.h"
#include "ServerFramework/GdiUtil.h"
#include "Tools/ServiceManager/Plugins/Common/PluginUtil.h"
#include "SR_Scheduler.h"
#include "resource.h"

using namespace ServerFramework;

// Columns of the define list and of the schedule list.
enum
{
    SC_DEFINE_COLUMN_IDX        = 0,
    SC_DEFINE_COLUMN_NAME       = 1,
    SC_DEFINE_COLUMN_DESC       = 2,

    SC_SCHEDULE_COLUMN_IDX      = 0,
    SC_SCHEDULE_COLUMN_TYPE     = 1,
    SC_SCHEDULE_COLUMN_PARAM    = 2,
    SC_SCHEDULE_COLUMN_DESC     = 3,
};

// Sizes of the texts of a define row of 0x8019.
enum
{
    SC_DEFINE_NAME_SIZE = 0x7C,
    SC_DEFINE_DESC_SIZE = 0x7D0,
};

// The relay of the division manager to a body.
static const WORD SC_OP_RELAY_TO_BODY = 0x7203;

// The SYSTEMTIME as a TIMESTAMP_STRUCT (inlined in the original; fraction 0).
static void SystemTime_ToTimestamp(TIMESTAMP_STRUCT* pOut, const SYSTEMTIME* pTime)
{
    pOut->year = pTime->wYear;
    pOut->month = pTime->wMonth;
    pOut->day = pTime->wDay;
    pOut->hour = pTime->wHour;
    pOut->minute = pTime->wMinute;
    pOut->second = pTime->wSecond;
    pOut->fraction = 0;
}

// 0x100021E0
CScheduleControler::CScheduleControler()
{
    memset(m_aHandler, 0, sizeof(m_aHandler));
}

// 0x100022D0
CScheduleControler::~CScheduleControler()
{
}

// 0x10002340
bool CScheduleControler::Create(HINSTANCE hInstance, CWindowBase* pParent)
{
    if (!CWin32Dialog::Create(hInstance, IDD_SCHEDULE_CONTROLER, pParent) || !Init())
        return false;
    Show(SW_SHOW);
    Update();
    return true;
}

// 0x100023D0: LVM_SETEXTENDEDLISTVIEWSTYLE goes to the type combo box too (no effect).
bool CScheduleControler::Init()
{
    m_hShard = GetItem(IDC_SC_SHARD);
    AddAnchor(m_hShard, 5);
    ShowWindow(m_hShard, SW_SHOW);
    m_hDefineList = GetItem(IDC_SC_DEFINE_LIST);
    AddAnchor(m_hDefineList, 7);
    SendMessageA(m_hDefineList, LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
                 LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
    ShowWindow(m_hDefineList, SW_SHOW);
    m_hScheduleList = GetItem(IDC_SC_SCHEDULE_LIST);
    AddAnchor(m_hScheduleList, 0xF);
    SendMessageA(m_hScheduleList, LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
                 LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
    ShowWindow(m_hScheduleList, SW_SHOW);
    m_hAdd = GetItem(IDC_SC_ADD);
    ShowWindow(m_hAdd, SW_SHOW);
    m_hSettingGroup = GetItem(IDC_SC_SETTING_GROUP);
    AddAnchor(m_hSettingGroup, 7);
    ShowWindow(m_hSettingGroup, SW_SHOW);
    m_hCurrentDate = GetItem(IDC_SC_CURRENT_DATE);
    m_hCurrentTime = GetItem(IDC_SC_CURRENT_TIME);
    m_hRefresh = GetItem(IDC_SC_REFRESH);
    m_hType = GetItem(IDC_SC_TYPE);
    AddAnchor(m_hType, 5);
    SendMessageA(m_hType, LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
                 LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
    ShowWindow(m_hType, SW_SHOW);
    m_hTypeData = GetItem(IDC_SC_TYPE_DATA);
    m_hBeginDate = GetItem(IDC_SC_BEGIN_DATE);
    m_hEndDate = GetItem(IDC_SC_END_DATE);
    m_hMonth = GetItem(IDC_SC_MONTH);
    m_hWeek = GetItem(IDC_SC_WEEK);
    m_hDay = GetItem(IDC_SC_DAY);
    m_hDayOfWeek = GetItem(IDC_SC_DAYOFWEEK);
    m_hRepeatMin = GetItem(IDC_SC_REPEAT_MIN);
    m_hActiveMin = GetItem(IDC_SC_ACTIVE_MIN);
    m_hStartTime = GetItem(IDC_SC_START_TIME);
    m_hDurationDay = GetItem(IDC_SC_DURATION_DAY);
    m_hDurationHour = GetItem(IDC_SC_DURATION_HOUR);
    m_hDurationMin = GetItem(IDC_SC_DURATION_MIN);
    m_hDurationSec = GetItem(IDC_SC_DURATION_SEC);
    EnableItem(IDC_SC_CURRENT_DATE, false);
    EnableItem(IDC_SC_CURRENT_TIME, false);
    EnableItem(IDC_SC_SCHEDULE_LIST, false);

    SendMessageA(m_hDefineList, LVM_DELETEALLITEMS, 0, 0);
    ListView_InsertColumnA_2(m_hDefineList, SC_DEFINE_COLUMN_IDX, "Idx", 100, 0);
    ListView_InsertColumnA_2(m_hDefineList, SC_DEFINE_COLUMN_NAME, "Schedule Define Name", 350,
                             0);
    ListView_InsertColumnA_2(m_hDefineList, SC_DEFINE_COLUMN_DESC, "Desc", 500, 0);
    SendMessageA(m_hScheduleList, LVM_DELETEALLITEMS, 0, 0);
    ListView_InsertColumnA_2(m_hScheduleList, SC_SCHEDULE_COLUMN_IDX, "Idx", 100, 0);
    ListView_InsertColumnA_2(m_hScheduleList, SC_SCHEDULE_COLUMN_TYPE, "Schedule Type", 500, 0);
    ListView_InsertColumnA_2(m_hScheduleList, SC_SCHEDULE_COLUMN_PARAM, "Param", 100, 0);
    ListView_InsertColumnA_2(m_hScheduleList, SC_SCHEDULE_COLUMN_DESC, "Desc", 250, 0);

    InsertMsgHandler(WM_SIZE, &CScheduleControler::OnSize);
    InsertMsgHandler(WM_NOTIFY, &CScheduleControler::OnNotify);
    InsertCommandHandlerWithCode(this, IDC_SC_TYPE, CBN_SELCHANGE,
                                 &CScheduleControler::OnTypeChange);
    InsertCommandHandlerWithCode(this, IDC_SC_SHARD, CBN_SELCHANGE,
                                 &CScheduleControler::OnShardChange);
    InsertCommandHandler(IDC_SC_REFRESH, &CScheduleControler::OnShardChange);
    InsertCommandHandler(IDC_SC_ADD, &CScheduleControler::OnAdd);
    InsertCommandHandler(IDC_SC_DELETE, &CScheduleControler::OnDelete);
    m_aHandler[SH_OP_SCHEDULE_INIT_ACK] = &CScheduleControler::OnScheduleInitAck;
    m_aHandler[SH_OP_SCHEDULE_DEFINE_ACK] = &CScheduleControler::OnScheduleDefineAck;
    m_aHandler[SH_OP_SCHEDULE_CHANGE_ACK] = &CScheduleControler::OnScheduleChangeAck;
    FillShardCombo();
    FillTypeCombo();
    FillDurationCombos();
    return true;
}

// 0x10002390
bool CScheduleControler::OnMsg(CMsg* pMsg, CMassiveMsg* pMassive)
{
    if (pMsg)
    {
        PFN_SH_CONTROLER_MSG_HANDLER pfnHandler = m_aHandler[pMsg->GetOpcode()];
        if (!pfnHandler)
            return false;
        (this->*pfnHandler)(pMsg, NULL);
        return true;
    }
    if (pMassive)
    {
        PFN_SH_CONTROLER_MSG_HANDLER pfnHandler = m_aHandler[pMassive->m_wOpcode];
        if (!pfnHandler)
            return false;
        (this->*pfnHandler)(NULL, pMassive);
    }
    return true;
}

// 0x10002810: no shard is selected afterwards.
void CScheduleControler::FillShardCombo()
{
    CertShardList* pShardList = g_pSMArch->GetShardList();
    for (CertShardList::iterator it = pShardList->begin(); it != pShardList->end(); ++it)
    {
        CERT_SHARD* pShard = *it;
        // The name goes through "%s" (the binary passes it as the format).
        ComboBox_AddStringFmtWithData(m_hShard, pShard->wID, "%s", pShard->szName);
    }
    ShowWindow(m_hShard, SW_SHOW);
}

// 0x10002880
void CScheduleControler::FillTypeCombo()
{
    char szText[0x400];
    memset(szText, 0, sizeof(szText));
    for (int nType = 1; nType <= SH_TYPE_COUNT; ++nType)
    {
        Schedule_FormatTypeName(nType, szText, sizeof(szText));
        ComboBox_AddStringFmtWithData(m_hType, nType, szText);
    }
    SendMessageA(m_hType, CB_SETCURSEL, 0, 0);
    EnableRuleFields(true, false, false, false, false, false, false, false);
    for (int nDay = 1; nDay < 8; ++nDay)
        ComboBox_AddStringFmtWithData(m_hDayOfWeek, nDay, Schedule_GetDayOfWeekName(nDay));
}

// 0x10002950
void CScheduleControler::FillDurationCombos()
{
    char szText[0x400];
    memset(szText, 0, sizeof(szText));
    for (int nHour = 0; nHour <= 24; ++nHour)
    {
        _snprintf_s(szText, sizeof(szText), _TRUNCATE, "%02d", nHour);
        ComboBox_AddStringFmtWithData(m_hDurationHour, nHour, szText);
    }
    for (int n = 0; n <= 60; ++n)
    {
        _snprintf_s(szText, sizeof(szText), _TRUNCATE, "%02d", n);
        ComboBox_AddStringFmtWithData(m_hDurationMin, n, szText);
        ComboBox_AddStringFmtWithData(m_hDurationSec, n, szText);
    }
    // The day box of the duration (the original sets the text of control 10, which does not exist).
    SetItemText(IDC_SC_DURATION_DAY, "0");
    SendMessageA(m_hDurationHour, CB_SETCURSEL, 0, 0);
    SendMessageA(m_hDurationMin, CB_SETCURSEL, 0, 0);
    SendMessageA(m_hDurationSec, CB_SETCURSEL, 0, 0);
}

// 0x10002A40
void CScheduleControler::EnableRuleFields(bool bEndDate, bool bMonth, bool bWeek, bool bDay,
                                          bool bDayOfWeek, bool bRepeatMin, bool bActiveMin,
                                          bool bTypeData)
{
    EnableItem(IDC_SC_BEGIN_DATE, true);
    EnableItem(IDC_SC_END_DATE, bEndDate);
    EnableItem(IDC_SC_MONTH, bMonth);
    EnableItem(IDC_SC_WEEK, bWeek);
    EnableItem(IDC_SC_DAY, bDay);
    EnableItem(IDC_SC_DAYOFWEEK, bDayOfWeek);
    EnableItem(IDC_SC_REPEAT_MIN, bRepeatMin);
    EnableItem(IDC_SC_ACTIVE_MIN, bActiveMin);
    EnableItem(IDC_SC_TYPE_DATA, bTypeData);
    if (!bTypeData)
        SetItemText(IDC_SC_TYPE_DATA, "1");
    else
        SetItemText(IDC_SC_TYPE_DATA, "");
}

// 0x10002B10
void CScheduleControler::ShowTypeFields(WORD wType)
{
    switch (wType)
    {
    case SH_TYPE_EVERYDAYS:
        SetItemText(IDC_SC_TYPE_DATA_LABEL, "Day Term");
        EnableRuleFields(true, false, false, false, false, false, false, false);
        break;
    case SH_TYPE_SOMEDAYS:
        SetItemText(IDC_SC_TYPE_DATA_LABEL, "Day Term");
        EnableRuleFields(true, false, false, true, false, false, false, true);
        break;
    case SH_TYPE_EVERYWEEKS_DAYOFWEEK:
        SetItemText(IDC_SC_TYPE_DATA_LABEL, "Week Term");
        EnableRuleFields(true, false, false, false, true, false, false, false);
        break;
    case SH_TYPE_SOMEWEEKS_DAYOFWEEK:
        SetItemText(IDC_SC_TYPE_DATA_LABEL, "Week Term");
        EnableRuleFields(true, false, true, false, true, false, false, true);
        break;
    case SH_TYPE_EVERYMONTHS_DAYOFWEEK:
        SetItemText(IDC_SC_TYPE_DATA_LABEL, "Month Term");
        EnableRuleFields(true, false, true, false, true, false, false, false);
        break;
    case SH_TYPE_EVERYMONTHS_DATE:
        SetItemText(IDC_SC_TYPE_DATA_LABEL, "Month Term");
        EnableRuleFields(true, false, false, true, false, false, false, false);
        break;
    case SH_TYPE_SOMEMONTHS_DAYOFWEEK:
        SetItemText(IDC_SC_TYPE_DATA_LABEL, "Month Term");
        EnableRuleFields(true, true, true, false, true, false, false, true);
        break;
    case SH_TYPE_SOMEMONTHS_DATE:
        SetItemText(IDC_SC_TYPE_DATA_LABEL, "Month Term");
        EnableRuleFields(true, true, false, true, false, false, false, true);
        break;
    case SH_TYPE_REPEAT_SOMETIME:
        SetItemText(IDC_SC_TYPE_DATA_LABEL, "Day Term");
        EnableRuleFields(true, false, false, false, false, true, true, false);
        break;
    case SH_TYPE_ONCE_DATE:
        SetItemText(IDC_SC_TYPE_DATA_LABEL, "Day Term");
        EnableRuleFields(false, false, false, false, false, false, false, false);
        break;
    }
}

// 0x10002CF0
void CScheduleControler::ClearRuleFields()
{
    SetItemText(IDC_SC_MONTH, "");
    SetItemText(IDC_SC_WEEK, "");
    SetItemText(IDC_SC_DAY, "");
    SetItemText(IDC_SC_DAYOFWEEK, "");
    SetItemText(IDC_SC_REPEAT_MIN, "");
    SetItemText(IDC_SC_ACTIVE_MIN, "");
    SetItemText(IDC_SC_DESC, "");
    SetItemText(IDC_SC_PARAM, "");
}

// 0x10002D90
DWORD CScheduleControler::GetSelectedDefineIdx()
{
    WORD wShardID = (WORD)ComboBox_GetCurSelData(m_hShard);
    if (!g_pSMArch->FindShard(wShardID))
        return 0;
    std::string strIdx = ListView_GetItemTextString(
        m_hDefineList, (int)ListView_GetFirstSelectedItem(m_hDefineList), SC_DEFINE_COLUMN_IDX);
    return (DWORD)atol(strIdx.c_str());
}

// 0x10002E90
DWORD CScheduleControler::GetSelectedScheduleIdx()
{
    std::string strIdx = ListView_GetItemTextString(
        m_hScheduleList, (int)ListView_GetFirstSelectedItem(m_hScheduleList),
        SC_SCHEDULE_COLUMN_IDX);
    return (DWORD)atol(strIdx.c_str());
}

// 0x10002F60
WORD CScheduleControler::GetShardManagerID()
{
    WORD wShardID = (WORD)ComboBox_GetCurSelData(m_hShard);
    CERT_SHARD* pShard = g_pSMArch->FindShard(wShardID);
    if (!pShard)
        return 0;
    return pShard->wManagerID;
}

// 0x10002FA0
void CScheduleControler::SendInsertSchedule(const SH_SCHEDULE_ROW* pRow)
{
    CMsg* pMsg = g_pSMNet->AllocMsg(SC_OP_RELAY_TO_BODY);
    WORD wManagerID = GetShardManagerID();
    *pMsg << wManagerID;
    *pMsg << (WORD)SH_OP_SCHEDULE_CHANGE;
    *pMsg << (BYTE)SH_CHANGE_INSERT;
    *pMsg << GetSelectedDefineIdx();
    *pMsg << (DWORD)0;
    pMsg->WriteBytes(pRow, sizeof(*pRow));
    g_pSMNet->SendMsg(pMsg);
}

// 0x10003060
void CScheduleControler::SendModifySchedule(const SH_SCHEDULE_ROW* pRow)
{
    if (ListView_GetFirstSelectedItem(m_hScheduleList) < 0)
    {
        MessageBoxA(NULL, "Please, Choose the Schedule", "error", MB_ICONHAND);
        return;
    }
    CMsg* pMsg = g_pSMNet->AllocMsg(SC_OP_RELAY_TO_BODY);
    WORD wManagerID = GetShardManagerID();
    *pMsg << wManagerID;
    *pMsg << (WORD)SH_OP_SCHEDULE_CHANGE;
    *pMsg << (BYTE)SH_CHANGE_MODIFY;
    *pMsg << (DWORD)0;
    *pMsg << GetSelectedScheduleIdx();
    pMsg->WriteBytes(pRow, sizeof(*pRow));
    g_pSMNet->SendMsg(pMsg);
}

// 0x10003440
void CScheduleControler::QuerySchedules()
{
    DWORD dwDefineIdx = GetSelectedDefineIdx();
    CMsg* pMsg = g_pSMNet->AllocMsg(SC_OP_RELAY_TO_BODY);
    WORD wManagerID = GetShardManagerID();
    *pMsg << wManagerID;
    *pMsg << (WORD)SH_OP_SCHEDULE_DEFINE;
    *pMsg << dwDefineIdx;
    g_pSMNet->SendMsg(pMsg);
    EnableItem(IDC_SC_SCHEDULE_LIST, false);
}

// 0x10003150
LRESULT CScheduleControler::OnSize(WPARAM /*wParam*/, LPARAM /*lParam*/)
{
    LayoutAnchors();
    return 0;
}

// 0x10003160: a click in the define list asks its schedules.
LRESULT CScheduleControler::OnNotify(WPARAM wParam, LPARAM lParam)
{
    if (wParam != IDC_SC_DEFINE_LIST)
        return 0;
    NMHDR* pHeader = (NMHDR*)lParam;
    if (pHeader->code == NM_CLICK)
        QuerySchedules();
    if (pHeader->code == NM_CUSTOMDRAW)
        return Schedule_OnListCustomDraw(m_hWnd, (NMLVCUSTOMDRAW*)lParam);
    return 0;
}

// 0x10003390
LRESULT CScheduleControler::OnTypeChange(WPARAM /*wParam*/, LPARAM /*lParam*/)
{
    WORD wType = (WORD)ComboBox_GetCurSelData(m_hType);
    ShowTypeFields(wType);
    ClearRuleFields();
    return 0;
}

// 0x100033C0: 0x4019 to the selected shard's manager (to body 0 without a shard).
LRESULT CScheduleControler::OnShardChange(WPARAM /*wParam*/, LPARAM /*lParam*/)
{
    CMsg* pMsg = g_pSMNet->AllocMsg(SC_OP_RELAY_TO_BODY);
    WORD wManagerID = GetShardManagerID();
    *pMsg << wManagerID;
    *pMsg << (WORD)SH_OP_SCHEDULE_INIT;
    g_pSMNet->SendMsg(pMsg);
    SendMessageA(m_hDefineList, LVM_DELETEALLITEMS, 0, 0);
    SendMessageA(m_hScheduleList, LVM_DELETEALLITEMS, 0, 0);
    return 0;
}

// 0x100034E0: the fields as a row. Begin and end take the date of their pickers (the time comes
// from no control and is cleared by SH_SCHEDULE_ROW::Validate); the start time takes the time of its
// picker.
LRESULT CScheduleControler::OnAdd(WPARAM /*wParam*/, LPARAM /*lParam*/)
{
    if (ListView_GetFirstSelectedItem(m_hDefineList) < 0)
    {
        MessageBoxA(NULL, "Please, Choose the Shard or Schedule Define !!", "error",
                    MB_ICONHAND);
        return 0;
    }
    SH_SCHEDULE_ROW row;
    memset(&row, 0, sizeof(row));
    row.dwDefineIdx = GetSelectedDefineIdx();
    row.nType = (int)ComboBox_GetCurSelData(m_hType);
    row.nInterval = atol(GetItemText(IDC_SC_TYPE_DATA).c_str());
    SYSTEMTIME st;
    SystemTime_ToTimestamp(&row.tsBegin,
                           Dlg_GetDateTimeFromPickers(m_hWnd, IDC_SC_BEGIN_DATE, 0, &st));
    SystemTime_ToTimestamp(&row.tsEnd,
                           Dlg_GetDateTimeFromPickers(m_hWnd, IDC_SC_END_DATE, 0, &st));
    row.byMonth = (BYTE)atol(GetItemText(IDC_SC_MONTH).c_str());
    row.byWeek = (BYTE)atol(GetItemText(IDC_SC_WEEK).c_str());
    row.byDay = (BYTE)atol(GetItemText(IDC_SC_DAY).c_str());
    row.byDayOfWeek = Schedule_GetDayOfWeekFromName(GetItemText(IDC_SC_DAYOFWEEK));
    row.nRepeatInterval = atol(GetItemText(IDC_SC_REPEAT_MIN).c_str());
    row.nRepeatLength = atol(GetItemText(IDC_SC_ACTIVE_MIN).c_str());
    Dlg_GetDateTimeFromPickers(m_hWnd, 0, IDC_SC_START_TIME, &st);
    row.byHour = (BYTE)st.wHour;
    row.byMinute = (BYTE)st.wMinute;
    row.bySecond = (BYTE)st.wSecond;
    int nDays = atol(GetItemText(IDC_SC_DURATION_DAY).c_str());
    int nHours = atol(GetItemText(IDC_SC_DURATION_HOUR).c_str());
    int nMinutes = atol(GetItemText(IDC_SC_DURATION_MIN).c_str());
    int nSeconds = atol(GetItemText(IDC_SC_DURATION_SEC).c_str());
    row.nDuration = ((nDays * 24 + nHours) * 60 + nMinutes) * 60 + nSeconds;
    // The texts are cut to their fields (the binary copies them without a limit).
    strncpy_s(row.szName, sizeof(row.szName), GetItemText(IDC_SC_PARAM).c_str(), _TRUNCATE);
    strncpy_s(row.szParam, sizeof(row.szParam), GetItemText(IDC_SC_DESC).c_str(), _TRUNCATE);
    if (!m_bModify)
    {
        if (row.Validate() == 1)
            SendInsertSchedule(&row);
    }
    else
    {
        SendModifySchedule(&row);
    }
    return 0;
}

// 0x10003C60: the selected schedule of the selected define, with an empty row.
LRESULT CScheduleControler::OnDelete(WPARAM /*wParam*/, LPARAM /*lParam*/)
{
    if (MessageBoxA(NULL, "This Schedule Data will be delete, Are you sure?", "warnnig",
                    MB_YESNO | MB_ICONQUESTION) != IDYES)
        return 0;
    SH_SCHEDULE_ROW row;
    memset(&row, 0, sizeof(row));
    CMsg* pMsg = g_pSMNet->AllocMsg(SC_OP_RELAY_TO_BODY);
    WORD wManagerID = GetShardManagerID();
    *pMsg << wManagerID;
    *pMsg << (WORD)SH_OP_SCHEDULE_CHANGE;
    *pMsg << (BYTE)SH_CHANGE_DELETE;
    *pMsg << GetSelectedDefineIdx();
    *pMsg << GetSelectedScheduleIdx();
    pMsg->WriteBytes(&row, sizeof(row));
    g_pSMNet->SendMsg(pMsg);
    return 0;
}

// 0x10003D80: the shard's time goes to the "Current Time" pickers.
void CScheduleControler::OnScheduleInitAck(CMsg* /*pMsg*/, CMassiveMsg* pMassive)
{
    SendMessageA(m_hDefineList, LVM_DELETEALLITEMS, 0, 0);
    char szIdx[0x400];
    char szName[SC_DEFINE_NAME_SIZE];
    char szDesc[SC_DEFINE_DESC_SIZE];
    BYTE byMore = 0;
    DWORD dwTime = 0;
    BYTE byResult = 0;
    DWORD dwDefineIdx = 0;
    memset(szIdx, 0, sizeof(szIdx));
    memset(szName, 0, sizeof(szName));
    memset(szDesc, 0, sizeof(szDesc));
    pMassive->Read(&byResult, 1);
    pMassive->Read(&dwTime, 4);
    pMassive->Read(&byMore, 1);
    while (byMore)
    {
        pMassive->Read(&dwDefineIdx, 4);
        pMassive->Read(szName, sizeof(szName));
        pMassive->Read(szDesc, sizeof(szDesc));
        _snprintf_s(szIdx, sizeof(szIdx), _TRUNCATE, "%d", dwDefineIdx);
        int nItem = (int)ListView_AppendItemText(m_hDefineList, "", 0);
        // The texts go through "%s" (the binary passes them as the format).
        ListView_SetItemTextF(m_hDefineList, nItem, SC_DEFINE_COLUMN_IDX, "%s", szIdx);
        ListView_SetItemTextF(m_hDefineList, nItem, SC_DEFINE_COLUMN_NAME, "%s", szName);
        ListView_SetItemTextF(m_hDefineList, nItem, SC_DEFINE_COLUMN_DESC, "%s", szDesc);
        pMassive->Read(&byMore, 1);
    }
    CDateTime dtShard((__time32_t)dwTime);
    SYSTEMTIME st;
    dtShard.GetAsSystemTime(st);
    Dlg_SetDateTimePickers(m_hWnd, IDC_SC_CURRENT_DATE, IDC_SC_CURRENT_TIME, &st);
}

// 0x10003F50
void CScheduleControler::OnScheduleDefineAck(CMsg* /*pMsg*/, CMassiveMsg* pMassive)
{
    EnableItem(IDC_SC_SCHEDULE_LIST, true);
    SendMessageA(m_hScheduleList, LVM_DELETEALLITEMS, 0, 0);
    m_mapSchedule.clear();
    char szIdx[0x400];
    char szType[0x400];
    BYTE byResult = 0;
    BYTE byMore = 0;
    memset(szIdx, 0, sizeof(szIdx));
    memset(szType, 0, sizeof(szType));
    pMassive->Read(&byResult, 1);
    pMassive->Read(&byMore, 1);
    while (byMore)
    {
        SH_SCHEDULE_ROW row;
        memset(&row, 0, sizeof(row));
        pMassive->Read(&row.dwScheduleIdx, 4);
        pMassive->Read(&row.dwDefineIdx, 4);
        pMassive->Read(&row.tsBegin, sizeof(row.tsBegin));
        pMassive->Read(&row.tsEnd, sizeof(row.tsEnd));
        pMassive->Read(&row.nType, 4);
        pMassive->Read(&row.nInterval, 4);
        pMassive->Read(&row.byDayOfWeek, 1);
        pMassive->Read(&row.byDay, 1);
        pMassive->Read(&row.byWeek, 1);
        pMassive->Read(&row.byMonth, 1);
        pMassive->Read(&row.byHour, 1);
        pMassive->Read(&row.byMinute, 1);
        pMassive->Read(&row.bySecond, 1);
        pMassive->Read(&row.nDuration, 4);
        pMassive->Read(&row.nRepeatInterval, 4);
        pMassive->Read(&row.nRepeatLength, 4);
        pMassive->Read(row.szName, sizeof(row.szName));
        pMassive->Read(row.szParam, sizeof(row.szParam));
        _snprintf_s(szIdx, sizeof(szIdx), _TRUNCATE, "%d", row.dwScheduleIdx);
        row.Describe(szType, sizeof(szType));
        int nItem = (int)ListView_AppendItemText(m_hScheduleList, "", 0);
        // The texts go through "%s" (the binary passes them as the format).
        ListView_SetItemTextF(m_hScheduleList, nItem, SC_SCHEDULE_COLUMN_IDX, "%s", szIdx);
        ListView_SetItemTextF(m_hScheduleList, nItem, SC_SCHEDULE_COLUMN_TYPE, "%s", szType);
        ListView_SetItemTextF(m_hScheduleList, nItem, SC_SCHEDULE_COLUMN_PARAM, "%s", row.szName);
        ListView_SetItemTextF(m_hScheduleList, nItem, SC_SCHEDULE_COLUMN_DESC, "%s", row.szParam);
        m_mapSchedule.insert(ShScheduleRowMap::value_type(row.dwScheduleIdx, row));
        pMassive->Read(&byMore, 1);
    }
}

// 0x100042F0: the answer is read and dropped.
void CScheduleControler::OnScheduleChangeAck(CMsg* /*pMsg*/, CMassiveMsg* pMassive)
{
    BYTE byResult = 0;
    BYTE byChange = 0;
    DWORD dwDefineIdx = 0;
    DWORD dwScheduleIdx = 0;
    SH_SCHEDULE_ROW row;
    memset(&row, 0, sizeof(row));
    pMassive->Read(&byResult, 1);
    pMassive->Read(&byChange, 1);
    pMassive->Read(&dwDefineIdx, 4);
    pMassive->Read(&dwScheduleIdx, 4);
    pMassive->Read(&row, sizeof(row));
    QuerySchedules();
}
