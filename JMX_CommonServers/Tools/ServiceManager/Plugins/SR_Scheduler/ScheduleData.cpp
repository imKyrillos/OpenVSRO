#include "ScheduleData.h"

// The original calls sprintf and strcpy (without the buffer size): C4996 is off here.
#pragma warning(disable : 4996)

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "BSLib/Util/TimeSpan.h"
#include "ServerFramework/GdiUtil.h"
#include "Tools/ServiceManager/Framework/SMLog.h"

using namespace ServerFramework;

// Fill and outline colour of a list cell.
enum
{
    SH_CELL_SELECTED    = 0xC8FFFF,
    SH_CELL_NORMAL      = 0xFFFFFF,
};

// 0x1001C1E0 / 0x1001C130 (the 2010 CDateTime constructors from the parts; the second one checks
// day, month and year with an assert that does nothing in the release build): the local time
// of the parts as mktime normalises them (seconds beyond 59 step into the next minutes).
static CDateTime MakeLocalDateTime(int nYear, int nMonth, int nDay, int nHour, int nMin,
                                   int nSec)
{
    struct tm atm;
    atm.tm_sec = nSec;
    atm.tm_min = nMin;
    atm.tm_hour = nHour;
    atm.tm_mday = nDay;
    atm.tm_mon = nMonth - 1;
    atm.tm_year = nYear - 1900;
    atm.tm_isdst = -1;
    return CDateTime(_mktime32(&atm));
}

// 0x100015E0
char* Schedule_FormatTypeName(int nType, char* pszOut, size_t cbOut)
{
    switch (nType)
    {
    case SH_TYPE_EVERYDAYS:
        _snprintf_s(pszOut, cbOut, _TRUNCATE, "%02d - %s", nType, "Everyday, for (Duration) from (Start Time)");
        break;
    case SH_TYPE_SOMEDAYS:
        _snprintf_s(pszOut, cbOut, _TRUNCATE, "%02d - %s", nType,
                "Every (Day Term), (Day)th day for (Duration) from (Start Time)");
        break;
    case SH_TYPE_EVERYWEEKS_DAYOFWEEK:
        _snprintf_s(pszOut, cbOut, _TRUNCATE, "%02d - %s", nType,
                "Every week, specific (DayOfWeek) for (Duration) from (Start Time)");
        break;
    case SH_TYPE_SOMEWEEKS_DAYOFWEEK:
        _snprintf_s(pszOut, cbOut, _TRUNCATE, "%02d - %s", nType,
                "Every (Week Term) week, (DayOfWeek) of (Week)th week for (Duration) from "
                "(Start Time)");
        break;
    case SH_TYPE_EVERYMONTHS_DAYOFWEEK:
        _snprintf_s(pszOut, cbOut, _TRUNCATE, "%02d - %s", nType,
                "Every month, (DayOfWeek) of (Week)th week for (Duration) from (Start Time)");
        break;
    case SH_TYPE_EVERYMONTHS_DATE:
        _snprintf_s(pszOut, cbOut, _TRUNCATE, "%02d - %s", nType,
                "Every month, (Day)th day for (Duration) from (Start Time)");
        break;
    case SH_TYPE_SOMEMONTHS_DAYOFWEEK:
        _snprintf_s(pszOut, cbOut, _TRUNCATE, "%02d - %s", nType,
                "Every (Month) month, (Month Term)th month & (DayOfWeek) in (Week)th week for "
                "(Duration) from (Start Time)");
        break;
    case SH_TYPE_SOMEMONTHS_DATE:
        _snprintf_s(pszOut, cbOut, _TRUNCATE, "%02d - %s", nType,
                "Every (Month) month, (Month Term)th month, (Day)th day for (Duration) from "
                "(Start Time)");
        break;
    case SH_TYPE_REPEAT_SOMETIME:
        _snprintf_s(pszOut, cbOut, _TRUNCATE, "%02d - %s", nType,
                "Every (Repeat Min) minute, stay (Active Min) minutes for (Duration) from "
                "(Start Time)");
        break;
    case SH_TYPE_ONCE_DATE:
        _snprintf_s(pszOut, cbOut, _TRUNCATE, "%02d - %s", nType, "At Once for (Duration) from (Start Time)");
        break;
    }
    return pszOut;
}

// 0x10001CA0
const char* Schedule_GetDayOfWeekName(int nDayOfWeek)
{
    switch (nDayOfWeek)
    {
    case 1: return "Sunday";
    case 2: return "Monday";
    case 3: return "Tuesday";
    case 4: return "Wednesday";
    case 5: return "Thursday";
    case 6: return "Friday";
    case 7: return "Saturday";
    }
    // An empty text for another value (the binary returns the switch value itself).
    return "";
}

// 0x10001D00
BYTE Schedule_GetDayOfWeekFromName(std::string strName)
{
    if (strName == "Sunday")
        return 1;
    if (strName == "Monday")
        return 2;
    if (strName == "Tuesday")
        return 3;
    if (strName == "Wednesday")
        return 4;
    if (strName == "Thursday")
        return 5;
    if (strName == "Friday")
        return 6;
    if (strName == "Saturday")
        return 7;
    return 0;
}

// 0x10001710: the validity dates are printed with ':' between year, month and day.
std::string SH_SCHEDULE_ROW::Describe(char* pszBuffer, size_t cbBuffer) const
{
    CDateTime dtNow(_time32(NULL));
    CDateTime dtStart = MakeLocalDateTime(dtNow.GetYear(), dtNow.GetMonth(), dtNow.GetDay(),
                                          byHour, byMinute, bySecond);
    CDateTime dtEnd(dtStart.GetTime() + nDuration);
    const TIMESTAMP_STRUCT& b = tsBegin;
    const TIMESTAMP_STRUCT& e = tsEnd;
    switch (nType)
    {
    case SH_TYPE_EVERYDAYS:
        _snprintf_s(pszBuffer, cbBuffer, _TRUNCATE,
                "[ %02d:%02d:%02d - %02d:%02d:%02d ] Everydays, %02d:%02d:%02d ~ %02d:%02d:%02d "
                "( %d min )",
                b.year, b.month, b.day, e.year, e.month, e.day, byHour, byMinute,
                bySecond, dtEnd.GetHour(), dtEnd.GetMinute(), dtEnd.GetSecond(),
                nDuration / 60);
        break;
    case SH_TYPE_SOMEDAYS:
        // byDay has no place in the format and is not passed (the original passes it, every
        // value from the start time on lands one field to the right).
        _snprintf_s(pszBuffer, cbBuffer, _TRUNCATE,
                "[ %02d:%02d:%02d - %02d:%02d:%02d ] Every %d days, %02d:%02d:%02d ~ "
                "%02d:%02d:%02d ( %d min )",
                b.year, b.month, b.day, e.year, e.month, e.day, nInterval,
                byHour, byMinute, bySecond, dtEnd.GetHour(),
                dtEnd.GetMinute(), dtEnd.GetSecond(), nDuration / 60);
        break;
    case SH_TYPE_EVERYWEEKS_DAYOFWEEK:
        _snprintf_s(pszBuffer, cbBuffer, _TRUNCATE,
                "[ %02d:%02d:%02d - %02d:%02d:%02d ] Every Weeks, %s %02d:%02d:%02d ~ "
                "%02d:%02d:%02d ( %d min )",
                b.year, b.month, b.day, e.year, e.month, e.day,
                Schedule_GetDayOfWeekName(byDayOfWeek), byHour, byMinute,
                bySecond, dtEnd.GetHour(), dtEnd.GetMinute(), dtEnd.GetSecond(),
                nDuration / 60);
        break;
    case SH_TYPE_SOMEWEEKS_DAYOFWEEK:
        _snprintf_s(pszBuffer, cbBuffer, _TRUNCATE,
                "[ %02d:%02d:%02d - %02d:%02d:%02d ] Every %d weeks, %dth week %s "
                "%02d:%02d:%02d ~ %02d:%02d:%02d ( %d min )",
                b.year, b.month, b.day, e.year, e.month, e.day, nInterval, byWeek,
                Schedule_GetDayOfWeekName(byDayOfWeek), byHour, byMinute,
                bySecond, dtEnd.GetHour(), dtEnd.GetMinute(), dtEnd.GetSecond(),
                nDuration / 60);
        break;
    case SH_TYPE_EVERYMONTHS_DAYOFWEEK:
        _snprintf_s(pszBuffer, cbBuffer, _TRUNCATE,
                "[ %02d:%02d:%02d - %02d:%02d:%02d ] Every months, %dth week %s "
                "%02d:%02d:%02d ~ %02d:%02d:%02d ( %d min )",
                b.year, b.month, b.day, e.year, e.month, e.day, byWeek,
                Schedule_GetDayOfWeekName(byDayOfWeek), byHour, byMinute,
                bySecond, dtEnd.GetHour(), dtEnd.GetMinute(), dtEnd.GetSecond(),
                nDuration / 60);
        break;
    case SH_TYPE_EVERYMONTHS_DATE:
        _snprintf_s(pszBuffer, cbBuffer, _TRUNCATE,
                "[ %02d:%02d:%02d - %02d:%02d:%02d ] Every months, %d day %02d:%02d:%02d ~ "
                "%02d:%02d:%02d ( %d min )",
                b.year, b.month, b.day, e.year, e.month, e.day, byDay, byHour,
                byMinute, bySecond, dtEnd.GetHour(), dtEnd.GetMinute(),
                dtEnd.GetSecond(), nDuration / 60);
        break;
    case SH_TYPE_SOMEMONTHS_DAYOFWEEK:
        _snprintf_s(pszBuffer, cbBuffer, _TRUNCATE,
                "[ %02d:%02d:%02d - %02d:%02d:%02d ] Every %d months, %dth months %dth week %s "
                "%02d:%02d:%02d ~ %02d:%02d:%02d ( %d min )",
                b.year, b.month, b.day, e.year, e.month, e.day, nInterval, byMonth,
                byWeek, Schedule_GetDayOfWeekName(byDayOfWeek), byHour,
                byMinute, bySecond, dtEnd.GetHour(), dtEnd.GetMinute(),
                dtEnd.GetSecond(), nDuration / 60);
        break;
    case SH_TYPE_SOMEMONTHS_DATE:
        _snprintf_s(pszBuffer, cbBuffer, _TRUNCATE,
                "[ %02d:%02d:%02d - %02d:%02d:%02d ] Every %d months, %dth months %d day "
                "%02d:%02d:%02d ~ %02d:%02d:%02d ( %d min )",
                b.year, b.month, b.day, e.year, e.month, e.day, nInterval, byMonth,
                byDay, byHour, byMinute, bySecond, dtEnd.GetHour(),
                dtEnd.GetMinute(), dtEnd.GetSecond(), nDuration / 60);
        break;
    case SH_TYPE_REPEAT_SOMETIME:
        _snprintf_s(pszBuffer, cbBuffer, _TRUNCATE,
                "[ %02d:%02d:%02d - %02d:%02d:%02d ] for %02d:%02d:%02d ~ %02d:%02d:%02d, "
                "Every %d Minute Repeaticion, Each Maintain %d Minute",
                b.year, b.month, b.day, e.year, e.month, e.day, byHour, byMinute,
                bySecond, dtEnd.GetHour(), dtEnd.GetMinute(), dtEnd.GetSecond(),
                nRepeatInterval, nRepeatLength);
        break;
    case SH_TYPE_ONCE_DATE:
        _snprintf_s(pszBuffer, cbBuffer, _TRUNCATE,
                "[ %02d-%02d-%02d %02d:%02d:%02d ~ %02d-%02d-%02d %02d:%02d:%02d, at once",
                b.year, b.month, b.day, b.hour, b.minute, b.second, e.year, e.month, e.day,
                e.hour, e.minute, e.second);
        break;
    }
    return std::string(pszBuffer);
}

// 0x10001FA0
int SH_SCHEDULE_ROW::Validate()
{
    tsBegin.hour = 0;
    tsBegin.minute = 0;
    tsBegin.second = 0;
    tsEnd.hour = 0;
    tsEnd.minute = 0;
    tsEnd.second = 0;
    if (nDuration <= 0)
    {
        SMLog(SM_LOG_FATAL, "^2Duration( 0 ) is wrong !! ");
        return 0;
    }

    bool bCheckDay = false;
    bool bCheckWeek = false;
    bool bCheckDayOfWeek = false;
    switch (nType)
    {
    case SH_TYPE_SOMEDAYS:
        if (nInterval <= 0)
        {
            SMLog(SM_LOG_FATAL, "^2Type Term Value is wrong !! ");
            return 0;
        }
        bCheckDay = true;
        break;
    case SH_TYPE_EVERYWEEKS_DAYOFWEEK:
        bCheckDayOfWeek = true;
        break;
    case SH_TYPE_SOMEWEEKS_DAYOFWEEK:
        if (nInterval <= 0)
        {
            SMLog(SM_LOG_FATAL, "^2Type Term Value is wrong !! ");
            return 0;
        }
        bCheckWeek = true;
        break;
    case SH_TYPE_EVERYMONTHS_DAYOFWEEK:
        bCheckWeek = true;
        break;
    case SH_TYPE_EVERYMONTHS_DATE:
        bCheckDay = true;
        break;
    case SH_TYPE_SOMEMONTHS_DAYOFWEEK:
        if (nInterval <= 0)
        {
            SMLog(SM_LOG_FATAL, "^2Type Term Value is wrong !! ");
            return 0;
        }
        if (!byMonth)
        {
            SMLog(SM_LOG_FATAL, "^2Month Value is wrong !! ");
            return 0;
        }
        bCheckWeek = true;
        break;
    case SH_TYPE_SOMEMONTHS_DATE:
        if (nInterval <= 0)
        {
            SMLog(SM_LOG_FATAL, "^2Type Term Value is wrong !! ");
            return 0;
        }
        if (!byMonth)
        {
            SMLog(SM_LOG_FATAL, "^2Month Value is wrong !! ");
            return 0;
        }
        bCheckDay = true;
        break;
    case SH_TYPE_REPEAT_SOMETIME:
        if (nRepeatInterval <= 0)
        {
            SMLog(SM_LOG_FATAL, "^2Repeat Minute Value is wrong !! ");
            return 0;
        }
        if (nRepeatLength <= 0)
        {
            SMLog(SM_LOG_FATAL, "^2Active Minute Value is wrong !! ");
            return 0;
        }
        return 1;
    case SH_TYPE_ONCE_DATE:
    {
        // The period runs from the start time of the begin date for the duration and ten
        // seconds more.
        tsBegin.hour = byHour;
        tsBegin.minute = byMinute;
        tsBegin.second = bySecond;
        CDateTime dtBegin = MakeLocalDateTime(tsBegin.year, tsBegin.month,
                                              tsBegin.day, byHour, byMinute,
                                              bySecond);
        CDateTime dtEnd = MakeLocalDateTime(tsBegin.year, tsBegin.month,
                                            tsBegin.day, tsBegin.hour,
                                            tsBegin.minute,
                                            tsBegin.second + nDuration + 10);
        tsEnd.year = (SQLSMALLINT)dtEnd.GetYear();
        tsEnd.month = (SQLUSMALLINT)dtEnd.GetMonth();
        tsEnd.day = (SQLUSMALLINT)dtEnd.GetDay();
        tsEnd.hour = (SQLUSMALLINT)dtEnd.GetHour();
        tsEnd.minute = (SQLUSMALLINT)dtEnd.GetMinute();
        tsEnd.second = (SQLUSMALLINT)dtEnd.GetSecond();
        return 1;
    }
    default:
        return 1;
    }

    if (bCheckDay)
    {
        if (!byDay)
        {
            SMLog(SM_LOG_FATAL, "^2Day Value is wrong !! ");
            return 0;
        }
        return 1;
    }
    if (bCheckWeek)
    {
        if (!byWeek)
        {
            SMLog(SM_LOG_FATAL, "^2Week Value is wrong !! ");
            return 0;
        }
        bCheckDayOfWeek = true;
    }
    if (bCheckDayOfWeek && !byDayOfWeek)
    {
        SMLog(SM_LOG_FATAL, "^2DayOfWeek Value is wrong !! ");
        return 0;
    }
    return 1;
}

// 0x100031A0 / 0x10006DC0
LRESULT Schedule_OnListCustomDraw(HWND hDlg, NMLVCUSTOMDRAW* pDraw)
{
    DWORD dwStage = pDraw->nmcd.dwDrawStage;
    if (dwStage == CDDS_PREPAINT || dwStage == CDDS_ITEMPREPAINT)
    {
        SetWindowLongA(hDlg, DWL_MSGRESULT, CDRF_NOTIFYSUBITEMDRAW);
        return CDRF_NOTIFYSUBITEMDRAW;
    }
    if (dwStage != (CDDS_ITEMPREPAINT | CDDS_SUBITEM))
    {
        SetWindowLongA(hDlg, DWL_MSGRESULT, CDRF_DODEFAULT);
        return 0;
    }

    char szText[260];
    LVITEMA item;
    memset(&item, 0, sizeof(item));
    item.mask = LVIF_TEXT | LVIF_STATE | LVIF_PARAM;
    item.iItem = (int)pDraw->nmcd.dwItemSpec;
    item.iSubItem = pDraw->iSubItem;
    item.pszText = szText;
    item.cchTextMax = sizeof(szText);
    HWND hList = pDraw->nmcd.hdr.hwndFrom;
    SendMessageA(hList, LVM_GETITEMA, 0, (LPARAM)&item);

    RECT rc;
    rc.left = LVIR_BOUNDS;
    rc.top = item.iSubItem;
    SendMessageA(hList, LVM_GETSUBITEMRECT, item.iItem, (LPARAM)&rc);
    if (SendMessageA(hList, LVM_GETITEMSTATE, item.iItem, LVIS_SELECTED))
        Gdi_DrawRectFillOutline(pDraw->nmcd.hdc, &rc, SH_CELL_SELECTED, SH_CELL_SELECTED);
    else
        Gdi_DrawRectFillOutline(pDraw->nmcd.hdc, &rc, SH_CELL_NORMAL, SH_CELL_NORMAL);
    if (pDraw->iSubItem == 1)
        Gdi_TextOutColoredf(pDraw->nmcd.hdc, rc.left + 5, rc.top, 0, "%s", szText);
    else
        Gdi_TextOutColoredf(pDraw->nmcd.hdc, rc.left + 5, rc.top, 0, "^%d%s",
                            (int)item.lParam >> 24, szText);
    SetWindowLongA(hDlg, DWL_MSGRESULT, CDRF_SKIPDEFAULT);
    return CDRF_SKIPDEFAULT;
}
