#pragma once

#include <windows.h>
#include <commctrl.h>
#include <sqltypes.h>
#include <string>

// The _Schedule rows of a shard as SR_Scheduler.dll reads and writes them, and the helpers its
// two pages share: the texts of the schedule types and of a schedule, the weekday names, the
// check of a new schedule and the drawing of the list cells.
//
// The schedules live in the shard DB; the SR_ShardManager of the shard answers them
// (SR_ShardManager\AQScheduleJobs.h). The plugin reaches it through the division manager:
// 0x7203 {WORD body ID of the shard's manager (CERT_SHARD::wManagerID), WORD opcode, payload},
// which the division manager relays with the console user's ID and name in front.

// Opcodes of the SR_ShardManager (relayed with 0x7203) and of its massive answers.
enum
{
    // {}: every _RefScheduleDefine row.
    SH_OP_SCHEDULE_INIT         = 0x4019,
    // {DWORD define index}: the _Schedule rows of the define.
    SH_OP_SCHEDULE_DEFINE       = 0x401A,
    // {BYTE SH_CHANGE_*, DWORD define index, DWORD schedule index, SH_SCHEDULE_ROW}.
    SH_OP_SCHEDULE_CHANGE       = 0x401B,
    // {string from, string to}: the _LogSchedule rows of the time range.
    SH_OP_SCHEDULE_LOG          = 0x4020,

    // {BYTE, DWORD time_t of the shard, (BYTE 1, DWORD index, char[0x7C] name,
    // char[0x7D0] description)..., BYTE 0}.
    SH_OP_SCHEDULE_INIT_ACK     = 0x8019,
    // {BYTE, (BYTE 1, SH_SCHEDULE_ROW field by field)..., BYTE 0}.
    SH_OP_SCHEDULE_DEFINE_ACK   = 0x801A,
    // {BYTE, BYTE change, DWORD define index, DWORD schedule index, SH_SCHEDULE_ROW}.
    SH_OP_SCHEDULE_CHANGE_ACK   = 0x801B,
    // {BYTE result (1 OK), (BYTE 1, DWORD log index, string server type, DWORD body ID,
    // string define name, DWORD schedule index, string occurrence type,
    // TIMESTAMP_STRUCT time)..., BYTE 0}.
    SH_OP_SCHEDULE_LOG_ACK      = 0x8020,
};

// SH_OP_SCHEDULE_CHANGE types (AQ_ScheduleChange of the SR_ShardManager).
enum
{
    SH_CHANGE_INSERT    = 0,
    SH_CHANGE_DELETE    = 1,
    // Sent only by an "Add" in the modify mode that nothing turns on; the SR_ShardManager
    // neither inserts nor deletes for it (but answers).
    SH_CHANGE_MODIFY    = 2,
};

// _Schedule.ScheduleType (NewSchedule::SCHEDULE_TYPE_* of the server).
enum
{
    SH_TYPE_EVERYDAYS               = 1,
    SH_TYPE_SOMEDAYS                = 2,
    SH_TYPE_EVERYWEEKS_DAYOFWEEK    = 3,
    SH_TYPE_SOMEWEEKS_DAYOFWEEK     = 4,
    SH_TYPE_EVERYMONTHS_DAYOFWEEK   = 5,
    SH_TYPE_EVERYMONTHS_DATE        = 6,
    SH_TYPE_SOMEMONTHS_DAYOFWEEK    = 7,
    SH_TYPE_SOMEMONTHS_DATE         = 8,
    SH_TYPE_REPEAT_SOMETIME         = 9,
    SH_TYPE_ONCE_DATE               = 10,
    SH_TYPE_COUNT                   = 10,
};

#pragma pack(push, 1)

// A _Schedule row (0x913 bytes): NewSchedule::SCHEDULE_DATA of the server with the dates as the
// DB's TIMESTAMP_STRUCTs. The plugin writes the "Param" box into szName and the "Desc" box
// into szParam, and shows them back in the same columns.
struct SH_SCHEDULE_ROW
{
    DWORD               dwScheduleIdx;      // +000
    DWORD               dwDefineIdx;        // +004
    TIMESTAMP_STRUCT    tsBegin;            // +008 valid from
    TIMESTAMP_STRUCT    tsEnd;              // +018 and up to
    int                 nType;              // +028 SH_TYPE_*
    int                 nInterval;          // +02C "Type Data" (days, weeks or months)
    BYTE                byDayOfWeek;        // +030 1 = Sunday
    BYTE                byDay;              // +031
    BYTE                byWeek;             // +032
    BYTE                byMonth;            // +033
    BYTE                byHour;             // +034 daily start
    BYTE                byMinute;           // +035
    BYTE                bySecond;           // +036
    int                 nDuration;          // +037 seconds
    int                 nRepeatInterval;    // +03B minutes (SH_TYPE_REPEAT_SOMETIME)
    int                 nRepeatLength;      // +03F minutes
    char                szName[256];        // +043 the "Param" box
    char                szParam[2000];      // +143 the "Desc" box

    // 0x10001710: the text of the schedule (validity, rule, daily start and end, minutes) into
    // pszBuffer, also returned as a string. The end of the daily period is today's start time
    // plus the duration.
    std::string Describe(char* pszBuffer, size_t cbBuffer) const;
    // 0x10001FA0: clears the times of the validity dates (for SH_TYPE_ONCE_DATE sets them from
    // the start time and the duration) and checks the fields the type uses; logs the first
    // wrong one. 1 when the schedule can be sent.
    int Validate();
};

#pragma pack(pop)

C_ASSERT(FIELD_OFFSET(SH_SCHEDULE_ROW, nType) == 0x28);
C_ASSERT(FIELD_OFFSET(SH_SCHEDULE_ROW, byDayOfWeek) == 0x30);
C_ASSERT(FIELD_OFFSET(SH_SCHEDULE_ROW, nDuration) == 0x37);
C_ASSERT(FIELD_OFFSET(SH_SCHEDULE_ROW, szName) == 0x43);
C_ASSERT(FIELD_OFFSET(SH_SCHEDULE_ROW, szParam) == 0x143);
C_ASSERT(sizeof(SH_SCHEDULE_ROW) == 0x913);

// 0x100015E0: "%02d - %s" of the type and its description into pszOut (types 1..10; pszOut
// is left as it is for another type).
char* Schedule_FormatTypeName(int nType, char* pszOut, size_t cbOut);

// 0x10001CA0: "Sunday" .. "Saturday" for 1..7, an empty text for another value (the binary
// returns (const char*)(n - 1)).
const char* Schedule_GetDayOfWeekName(int nDayOfWeek);

// 0x10001D00: 1..7 for the weekday name (exactly as Schedule_GetDayOfWeekName writes it), 0
// for any other text.
BYTE Schedule_GetDayOfWeekFromName(std::string strName);

// 0x100031A0 / 0x10006DC0 (the same code in both pages): custom drawing of the cells of a
// list (white, light yellow when selected); every column but 1 may carry a colour code in the
// high byte of the row's item data. Sets the dialog's result and returns it.
LRESULT Schedule_OnListCustomDraw(HWND hDlg, NMLVCUSTOMDRAW* pDraw);
