// XTrap4Server.dll - clean-room reimplementation of the XTrap anti-cheat server module
// (the binary AgentServer loads at run time from XTrap4Server.Dll). Rewritten from the
// decompilation of the original 0x86 build: the session state machine, the map-block
// lookups, the challenge builders and the detect log writer are ported function by
// function, including offsets and the quirks of the originals (documented at each site).
//
// Session: 320 bytes (80 DWORDs), owned by the caller.
//   [0]  state 0..5            [1]  mode (1 idle, 2 challenged, 3 answered, 4 detected)
//   [2]  detect/error code     [3]  challenge counter (also the packet sequence)
//   [4]  packed counters       [5]  answer type        [6]  answer subcode
//   [7]  source selector       [8]  source flags       [9]  feature flags
//   [10] timeout (seconds)     [11] last step time     [12] elapsed since last step
//   [13] accumulated elapsed   [14] successful answers
//   [15..24] challenge values by slot, [25] hash type (1), [26..35] map entry values,
//   [36] entry id, [37] entry flag, [38] block flags, [39..41] window values,
//   [42..46] expected map key, [47] packet flag, [48] packet state, [49] zero,
//   [50] sent count, [51] received count, [52..71] detect report block.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

namespace
{

const DWORD XTRAP_MAP_SIZE   = 13000;   // 0x32C8, one map block (map1.cs3/map2.cs3)
const DWORD XTRAP_SESSION_DWORDS = 80;  // 320 bytes

// XTrap_S_Start result when a map block header version is below the accepted floor.
const DWORD XTRAP_MAP_FLOOR  = 0xF0050000;

// Server-global buffer (the original DAT_10005018). XTrap_S_GetServerBuffer hands out
// its address; the field order is the original layout.
struct XTRAP_ENTRY
{
    DWORD id;        // +0x00
    DWORD k[5];      // +0x04 expected-key words the client must echo back
    DWORD v[5];      // +0x18 second word set for the entry
    DWORD pad[15];   // +0x2C..0x67 unused by the module
};

struct XTRAP_SERVER_BUFFER
{
    DWORD flags;            // +0x00 active-code bits (set by XTrap_S_SetActiveCode)
    DWORD running;          // +0x04 a newer-build candidate is being collected
    DWORD maxId;            // +0x08 highest accepted build id (init 0xA6002000)
    DWORD minId;            // +0x0C lowest accepted build id (init 0xA6002000)
    DWORD reserved10;       // +0x10
    DWORD lastChange;       // +0x14 time of the current candidate (0 = none)
    XTRAP_ENTRY entries[3];// +0x18 build-id entries, stride 0x68
    DWORD curId;            // +0x150 build id of the current candidate
    DWORD candK[3][5];      // +0x154 candidate key words
    DWORD candV[3][5];      // +0x190 candidate second word set
    DWORD candCnt[3];       // +0x1CC hit counts per candidate
    DWORD candOther[3];     // +0x1D8 miss counts per candidate
    DWORD mapCount;         // +0x1E4
    BYTE* maps;             // +0x1E8 (mapCount blocks of XTRAP_MAP_SIZE)
};
C_ASSERT(sizeof(XTRAP_ENTRY) == 0x68);
C_ASSERT(sizeof(XTRAP_SERVER_BUFFER) == 0x1EC);
C_ASSERT(FIELD_OFFSET(XTRAP_SERVER_BUFFER, curId) == 0x150);
C_ASSERT(FIELD_OFFSET(XTRAP_SERVER_BUFFER, candK) == 0x154);
C_ASSERT(FIELD_OFFSET(XTRAP_SERVER_BUFFER, candCnt) == 0x1CC);
C_ASSERT(FIELD_OFFSET(XTRAP_SERVER_BUFFER, candOther) == 0x1D8);
C_ASSERT(FIELD_OFFSET(XTRAP_SERVER_BUFFER, mapCount) == 0x1E4);

// The flags dword carries its .data initial value (0x0FFFFFFF in the original);
// XTrap_S_Start saves and restores it across its memset, as the asm does.
XTRAP_SERVER_BUFFER g_srvBuf = { 0x0FFFFFFF };
DWORD               g_dwModuleFlags;        // DAT_10005010: 0x100 copy line out, 0x200 queue it
int                 g_nOptionEnabled;       // DAT_10005470 (XTrap_S_SetOption(1, ...) sets it)
DWORD               g_dwOptionThreshold;    // DAT_10005474
DWORD               g_dwLogQueueHead;       // DAT_10005478
DWORD               g_dwLogQueueTail;       // DAT_1000547C
HANDLE              g_hLogThread;           // DAT_10005480
HANDLE              g_hLogEvent;            // DAT_10005484
volatile LONG       g_lLogRunning;          // DAT_10005488
DWORD               g_adwCrcTable[256];     // DAT_100055A0
char                g_szLogQueue[100][1024];// DAT_100059A0 ring buffer of log lines

typedef DWORD* Session;   // 80 DWORDs

inline DWORD RD32(const BYTE* p, DWORD off) { return *(const DWORD*)(p + off); }
inline void  WR32(BYTE* p, DWORD off, DWORD v) { *(DWORD*)(p + off) = v; }

// ---- CRC-32 (the original builds the table with bit reflections; the table is the
// ---- standard reflected CRC-32 table either way) ----
DWORD ReflectBits(DWORD value, int bits)
{
    DWORD result = 0;
    if (bits > 1)
    {
        for (int i = bits - 1; i >= 0; --i)
        {
            if (value & 1)
                result |= 1u << ((BYTE)i & 0x1F);
            value >>= 1;
        }
    }
    return result;
}

void BuildCrcTable()
{
    for (DWORD i = 0; i < 256; ++i)
    {
        DWORD v = ReflectBits(i, 8) << 0x18;
        for (int k = 8; k != 0; --k)
            v = ((v & 0x80000000) != 0) ? ((v << 1) ^ 0x4C11DB7) : (v << 1);
        g_adwCrcTable[i] = ReflectBits(v, 0x20);
    }
}

DWORD Crc32(const BYTE* data, DWORD len)
{
    DWORD crc = 0xFFFFFFFF;
    while (len != 0)
    {
        crc = (crc >> 8) ^ g_adwCrcTable[(crc & 0xFF) ^ *data];
        ++data;
        --len;
    }
    return ~crc;
}

// ---- challenge hash slots (FUN_10001d60 dispatch, FUN_10001e70..FUN_10001fd0) ----
DWORD HashSlot(DWORD value, DWORD type)
{
    switch (type)
    {
    case 1: return (value & 0xF) % 10;
    case 2: return value % 10;
    case 3: return (value >> 0x18) % 10;
    case 4: return (((value >> 0x18) & 3) + ((value >> 0x10) & 3) +
                    ((value >> 8) & 3) + (value & 3)) % 10;
    case 5:
    {
        DWORD sum = 0;
        for (int i = 8; i != 0; --i)
        {
            value >>= 4;
            sum += value & 0xF;
        }
        return sum % 10;
    }
    }
    return 0;
}

void PatchSlot(DWORD* value, DWORD slot, DWORD type)
{
    switch (type)
    {
    case 1:
        *value = (*value & 0xFFFFFFF0) | slot;
        break;
    case 2:
        *value = (*value - *value % 10) + slot;
        break;
    case 3:
    {
        DWORD top = *value >> 0x18;
        *value = (((top % 10) * 0xFF + top + slot) << 0x18) | (*value & 0xFFFFFF);
        break;
    }
    case 4:
    {
        DWORD q = slot / 3;
        *value = ((((slot % 3) << 8 | q) << 8 | q) << 8) | (*value & 0xFCFCFCFC) | q;
        break;
    }
    case 5:
    {
        DWORD sum = 0;
        DWORD v = *value;
        for (int i = 7; i != 0; --i)
        {
            v >>= 4;
            sum += v & 0xF;
        }
        sum %= 10;
        if (slot < sum)
            *value = ((slot - sum) + 10) * 0x10000000u | (*value & 0x0FFFFFFF);
        else
            *value = (slot - sum) * 0x10000000u | (*value & 0x0FFFFFFF);
        break;
    }
    }
}

// FUN_10001c60: fills values[0..count) with random DWORDs whose hash slots are all
// distinct (a duplicate slot is forced to the first free slot by patching the value),
// and slotsOut[slot] = value.
void GenerateChallenge(DWORD* values, DWORD* slotsOut, int count, DWORD type)
{
    DWORD used[10] = {0};
    DWORD hist[10] = {0};
    int   nHist = 0;
    if (count < 1)
        return;
    for (int i = 0; i < count; ++i)
    {
        DWORD value = ((DWORD)rand() << 0x10) | (DWORD)rand();
        values[i] = value;
        DWORD slot = HashSlot(value, type);
        bool dup = false;
        for (int j = nHist - 1; j >= 0; --j)
        {
            if (hist[j] == slot) { dup = true; break; }
        }
        if (dup)
        {
            for (DWORD f = 0; f <= 9; ++f)
            {
                if (used[f] == 0)
                {
                    PatchSlot(&values[i], f, type);
                    break;
                }
            }
        }
        slot = HashSlot(values[i], type);
        used[slot] = 1;
        hist[i] = slot;
        ++nHist;
        slotsOut[slot] = values[i];
    }
}

// FUN_10002690: build a 0x80-byte packet {type, flags, payload..., seq, crc32}.
// The header fields are written before the length check, as in the original.
DWORD BuildPacket(DWORD type, DWORD flags, const BYTE* payload, DWORD len, DWORD seq, BYTE* out)
{
    *(DWORD*)(out + 0x00) = type;
    *(DWORD*)(out + 0x04) = flags;
    *(DWORD*)(out + 0x78) = seq;
    if (len > 0x70)
        return 1;
    if (len != 0)
        memcpy(out + 8, payload, len);
    *(DWORD*)(out + 0x7C) = Crc32(out, 0x7C);
    return 0;
}

// FUN_100026f0: match the 5-DWORD key against the map block headers. On an exact
// header match *outBlock is the block and 0 is returned; otherwise the block whose
// range [block+0x3074, block+0x3080] contains key[1] with the smallest distance is
// picked, its header is copied into the session detect block (and the key into
// session+0xE4) and a detect code is returned.
DWORD MapLookup(const DWORD* key, BYTE** outBlock, DWORD* session)
{
    if ((g_srvBuf.flags & 3) == 0)
        return 0;
    if (g_srvBuf.mapCount != 0)
    {
        for (DWORD i = 0; i < g_srvBuf.mapCount; ++i)
        {
            BYTE* base = g_srvBuf.maps + i * XTRAP_MAP_SIZE + 0x3078;
            if ((*(DWORD*)(base - 4) == key[1]) && (*(DWORD*)base == key[2]) &&
                (*(DWORD*)(base + 8) == key[4]) && (*(DWORD*)(base + 4) == key[3]))
            {
                if (outBlock)
                    *outBlock = base - 0x3078;
                return 0;
            }
        }
    }
    DWORD bestDiff = 0;
    DWORD bestIdx = 0;
    if (g_srvBuf.mapCount != 0)
    {
        for (DWORD i = 0; i < g_srvBuf.mapCount; ++i)
        {
            BYTE* blk = g_srvBuf.maps + i * XTRAP_MAP_SIZE;
            DWORD lo = RD32(blk, 0x3074);
            if (bestDiff == 0)
                bestDiff = (key[1] < lo) ? 0 : (key[1] - lo);
            if ((key[1] <= RD32(blk, 0x3080)) && ((key[1] - lo) <= bestDiff))
            {
                bestDiff = key[1] - lo;
                bestIdx = i;
            }
        }
    }
    BYTE* blk = g_srvBuf.maps + bestIdx * XTRAP_MAP_SIZE;
    if (outBlock)
        *outBlock = blk;
    memcpy((BYTE*)session + 0xE4, key, 20);
    memcpy((BYTE*)session + 0xD0, blk + 0x3070, 20);
    if (RD32(blk, 0x3074) == key[1])
    {
        if ((RD32(blk, 0x3078) == key[2]) && (RD32(blk, 0x3080) == key[4]))
            return 0x220;
        return (RD32(blk, 0x3140) & 2) ? 0x200 : 0x204;
    }
    DWORD k3 = key[3];
    DWORD b307C = RD32(blk, 0x307C);
    if (((k3 * 9) / 10 < b307C) && (b307C < (k3 * 0xB) / 10))
        return 0x202;
    if ((b307C == k3) || (RD32(blk, 0x3078) == key[2]) || (RD32(blk, 0x3080) == key[4]))
        return 0x201;
    return 0x203;
}

// ---- packet counters (FUN_10001700 / FUN_10001740 / FUN_10001770) ----
DWORD PktResetSend(Session s)
{
    if (g_nOptionEnabled == 0)
        return 1;
    s[48] = 3;
    s[49] = 0;
    s[50] = 0;
    s[51] = 0;
    s[47] = 1;
    return 0;
}

DWORD PktResetAll(Session s)
{
    if (g_nOptionEnabled == 0)
        return 1;
    s[48] = 0;
    s[49] = 0;
    s[50] = 0;
    s[51] = 0;
    return 0;
}

DWORD PktCountCheck(Session s)
{
    if (g_nOptionEnabled == 0)
        return 1;
    if (s[48] != 0)
    {
        DWORD limit = s[50] < s[51] ? s[50] : s[51];
        if (g_dwOptionThreshold < limit)
            return 0xF;
    }
    return 0;
}

// ---- log queue (FUN_10001890 writer, FUN_100019f0 thread, FUN_10001a90/b10 ring) ----
DWORD WriteLogLine(const char* line)
{
    char szName[1024] = {0};
    SYSTEMTIME st;
    memset(&st, 0, sizeof(st));
    GetLocalTime(&st);
    _snprintf_s(szName, sizeof(szName), _TRUNCATE, "XTRAP_S_%02d%02d%02d.LOG", (int)st.wYear, (int)st.wMonth, (int)st.wDay);
    FILE* file = fopen(szName, "a+t");
    if (!file)
        return 1;
    size_t len = strlen(line);
    if ((len != 0) && (line[len - 1] == '\n'))
        fprintf(file, line);
    else
        fprintf(file, "%s\n", line);
    fclose(file);
    return 0;
}

DWORD EnqueueLog(const char* line)
{
    if (g_lLogRunning == 0)
        return 0;
    if (!line)
        return 1;
    DWORD next = (g_dwLogQueueTail + 1) % 100;
    if (next == g_dwLogQueueHead)
        return 1;
    strcpy_s(g_szLogQueue[g_dwLogQueueTail], sizeof(g_szLogQueue[g_dwLogQueueTail]), line);
    g_dwLogQueueTail = next;
    return 0;
}

DWORD DequeueLog(char* out)
{
    if (g_lLogRunning == 0)
        return 0;
    if (!out)
        return 1;
    if (g_dwLogQueueHead == g_dwLogQueueTail)
        return 1;
    strcpy_s(out, 1024, g_szLogQueue[g_dwLogQueueHead]);  // caller buffer contract: 1024 (LogThreadProc buf)
    g_dwLogQueueHead = (g_dwLogQueueHead + 1) % 100;
    return 0;
}

DWORD WINAPI LogThreadProc(void*)
{
    char buf[1024] = {0};
    for (;;)
    {
        if (WaitForSingleObject(g_hLogEvent, 10) != WAIT_TIMEOUT)
            break;
        if (DequeueLog(buf) == 1)
            continue;
        if (g_lLogRunning == 0)
            continue;
        WriteLogLine(buf);
    }
    return 0;
}

DWORD StartLogThread()
{
    if (g_hLogEvent == NULL)
    {
        if (g_hLogThread != NULL)
            return 1;
    }
    else if (g_hLogThread != NULL)
    {
        return 0;
    }
    g_hLogEvent = CreateEventA(NULL, 0, 0, NULL);
    if (g_hLogEvent == NULL)
        return 1;
    DWORD tid = 0;
    g_hLogThread = CreateThread(NULL, 0, LogThreadProc, NULL, 0, &tid);
    if (g_hLogThread == NULL)
        return 1;
    InterlockedExchange(&g_lLogRunning, 1);
    return 0;
}

DWORD StopLogThread()
{
    InterlockedExchange(&g_lLogRunning, 0);
    return 0;
}

// ---- map window/history helpers (FUN_10003210, FUN_10003350's append block) ----
// Append one history record at the block cursor (records at +0x1130 stride 0x14,
// with a parallel first field at (cursor+0xDC)*0x14 == +0x1130 - the original writes
// the same field through both expressions).
void AppendHistoryRecord(BYTE* blk, DWORD slotOff)
{
    if (RD32(blk, 0x3088) > 399)
        WR32(blk, 0x3088, 0);
    WR32(blk, (RD32(blk, 0x3088) + 0xDC) * 0x14, RD32(blk, 0x3090));
    WR32(blk, 0x1134 + RD32(blk, 0x3088) * 0x14, RD32(blk, 0x3094));
    WR32(blk, 0x1140 + RD32(blk, 0x3088) * 0x14, RD32(blk, 0x30CC + slotOff));
    WR32(blk, 0x1138 + RD32(blk, 0x3088) * 0x14, RD32(blk, 0x309C + slotOff));
    WR32(blk, 0x113C + RD32(blk, 0x3088) * 0x14, 0);
    DWORD cur = RD32(blk, 0x3088);
    WR32(blk, 0x3088, cur + 1);
    if (cur > 399)
        WR32(blk, 0x3088, 0);
}

// FUN_10003210: after the window went stale (120 s), flush the busiest slot into the
// history and clear the whole window state (+0x3084..+0x3137).
void FlushWindow(BYTE* blk)
{
    if (RD32(blk, 0x308C) == 0)
        return;
    if (!((DWORD)((int)time(NULL) - (int)RD32(blk, 0x308C)) > 0x78))
        return;
    WR32(blk, 0x3084, 0);
    DWORD bestOff = 0;
    DWORD bestIdx = 0;
    DWORD curOff = 0;
    for (int i = 0; i < 3; ++i)
    {
        if (RD32(blk, 0x309C + curOff) < RD32(blk, 0x309C + bestOff))
        {
            bestIdx = (DWORD)i;
            bestOff = curOff;
        }
        curOff += 0x34;
    }
    (void)bestIdx;
    if (RD32(blk, 0x309C + bestOff) > 0x32)
    {
        AppendHistoryRecord(blk, bestOff);
        for (int i = 0; i < 0x2D; ++i)
            WR32(blk, 0x3084 + i * 4, 0);
    }
}

// FUN_100035f0: promote candidate i into the entry slot with the smallest id, then
// refresh maxId/minId from the entries.
void PromoteCandidate(DWORD idx)
{
    int best = 0;
    for (int i = 1; i < 3; ++i)
    {
        if (g_srvBuf.entries[i].id < g_srvBuf.entries[best].id)
            best = i;
    }
    g_srvBuf.entries[best].id = g_srvBuf.curId;
    memcpy(g_srvBuf.entries[best].k, g_srvBuf.candK[idx], 20);
    memcpy(g_srvBuf.entries[best].v, g_srvBuf.candV[idx], 20);
    g_srvBuf.maxId = g_srvBuf.entries[best].id;
    int minIdx = 0;
    for (int i = 1; i < 3; ++i)
    {
        if ((g_srvBuf.entries[i].id != 0) &&
            (g_srvBuf.entries[i].id < g_srvBuf.entries[minIdx].id))
            minIdx = i;
    }
    g_srvBuf.lastChange = 0;
    g_srvBuf.minId = g_srvBuf.entries[minIdx].id;
}

// FUN_10003770: clear the candidates (keys fully, second word sets only their first
// DWORD - as in the original) and stamp the candidate start time.
void ResetCandidates()
{
    for (int i = 0; i < 3; ++i)
    {
        memset(g_srvBuf.candK[i], 0, 20);
        g_srvBuf.candV[i][0] = 0;
        g_srvBuf.candCnt[i] = 0;
        g_srvBuf.candOther[i] = 0;
    }
    g_srvBuf.lastChange = (DWORD)time(NULL);
}

// FUN_10003700: a candidate left unchanged for over 120 s is dropped; the least-hit
// candidate with more than 50 hits is promoted instead.
void PromoteStaleCandidate()
{
    if (g_srvBuf.lastChange != 0)
    {
        if ((DWORD)((int)time(NULL) - (int)g_srvBuf.lastChange) > 0x78)
        {
            g_srvBuf.running = 0;
            int best = 0;
            for (int i = 1; i < 3; ++i)
            {
                if (g_srvBuf.candCnt[i] < g_srvBuf.candCnt[best])
                    best = i;
            }
            if (g_srvBuf.candCnt[best] > 0x32)
                PromoteCandidate((DWORD)best);
        }
    }
}

// The client's answer as Step1 sees it (its type/subcode plus the 28-DWORD block
// Step3 copied into the session detect area).
struct XTRAP_ANSWER
{
    DWORD type;       // +0x00 (session[5])
    DWORD sub;        // +0x04 (session[6])
    DWORD detect[28]; // +0x08 (session detect block words)
};

// FUN_10002d70: emit the detect report packet; returns 1 when the packet was built,
// otherwise the branch's success code (0 or 0xF).
DWORD SendDetect(Session s, BYTE* out)
{
    DWORD buf[22];
    buf[0] = s[2];
    buf[1] = 0x515;
    memcpy(&buf[2], &s[52], 80);
    DWORD flags = s[9];
    DWORD type;
    DWORD result;
    if (((flags & 0xF00000) == 0) && (s[2] != 0x207) && (s[2] != 0x206))
    {
        type = (flags & 0xF0) ? s[21] : 7;
        result = 0;
        s[9] = (flags & 0xFF1FFFFF) | 0x100000;
    }
    else
    {
        type = (flags & 0xF0) ? s[21] : 6;
        result = 0xF;
    }
    DWORD cnt = s[4];
    s[4] = ((cnt + 1) ^ cnt) & 0xFF ^ cnt;
    if ((cnt & 0xFF) > 5)
        result = 0xF;
    DWORD built = BuildPacket(type, 0, (BYTE*)buf, 0x60, s[3], out);
    return (built == 1) ? 1 : result;
}

// FUN_10002e40: after a good builder result with flag bit0 set, rewrite the outgoing
// packet in place with the source-block fields selected by session[7].
DWORD ExtraFields(Session s, BYTE* out)
{
    if (*(DWORD*)out == s[16])
        return 0;
    DWORD sel = s[7];
    DWORD hi = s[8] >> 0x18;
    DWORD flags2 = 0;
    if (sel < 0x30001)
    {
        if (sel == 0x30000)
        {
            WR32(out, 100, g_srvBuf.running);
            WR32(out, 0x70, g_srvBuf.lastChange);
            WR32(out, 0x68, g_srvBuf.maxId);
            WR32(out, 0x6C, g_srvBuf.minId);
            WR32(out, 0x74, g_srvBuf.curId);
            flags2 = RD32(out, 4) | s[8] | 0x300000;
        }
        else if (sel == 0x10000)
        {
            if (hi <= g_srvBuf.mapCount)
            {
                BYTE* blk = g_srvBuf.maps + hi * XTRAP_MAP_SIZE;
                WR32(out, 0x58, RD32(blk, 0x3138));
                WR32(out, 0x60, RD32(blk, 0x3140));
                WR32(out, 0x5C, RD32(blk, 0x313C));
                memcpy(out + 100, blk + 0x3070, 20);
                flags2 = RD32(out, 4) | s[8] | 0x100000;
            }
        }
        else if ((sel == 0x20000) && (hi < 4))
        {
            WR32(out, 0x5C, g_srvBuf.entries[hi].id);
            WR32(out, 0x60, g_srvBuf.entries[hi].v[0]);
            memcpy(out + 100, g_srvBuf.entries[hi].k, 20);
            flags2 = RD32(out, 4) | s[8] | 0x200000;
        }
    }
    else if (sel == 0x40000)
    {
        if (hi <= g_srvBuf.mapCount)
        {
            BYTE* blk = g_srvBuf.maps + hi * XTRAP_MAP_SIZE;
            WR32(out, 100, RD32(blk, 0x3084));
            WR32(out, 0x68, RD32(blk, 0x308C));
            WR32(out, 0x6C, RD32(blk, 0x3090));
            WR32(out, 0x70, RD32(blk, 0x3094));
            WR32(out, 0x74, RD32(blk, 0x3098));
            flags2 = RD32(out, 4) | s[8] | 0x400000;
        }
    }
    else if (sel == 0x50000)
    {
        WR32(out, 0x5C, s[0]);
        WR32(out, 0x60, s[1]);
        WR32(out, 100, s[2]);
        WR32(out, 0x6C, s[10]);
        WR32(out, 0x74, 0);
        WR32(out, 0x70, s[13]);
        WR32(out, 0x68, s[9] & 0xF);
        flags2 = RD32(out, 4) | s[8] | 0x500000;
    }
    BuildPacket(RD32(out, 0), flags2, NULL, 0, RD32(out, 0x78), out);
    return 0;
}

// ---- answer validators (called from Step1 while mode == 3) ----
// Type 1 (FUN_10003030): the answer key must match a map block.
DWORD ValidateType1(Session s, const XTRAP_ANSWER* ans)
{
    memcpy(&s[42], &ans->detect[0], 20);
    if ((g_srvBuf.flags & 3) == 3)
    {
        DWORD rc = MapLookup(&s[42], NULL, s);
        if (rc != 0)
        {
            s[1] = 4;
            s[2] = rc;
            return 0xF;
        }
    }
    if (((g_srvBuf.flags & 0xC) != 0xC) ||
        ((ans->detect[5] != 0) && (ans->detect[6] != 0)))
    {
        s[9] = (s[9] & 0xFFFFFF1F) | 0x10;
        return 0;
    }
    s[1] = 4;
    s[2] = 0x211;
    s[52] = ans->detect[5];
    s[53] = ans->detect[6];
    return 0xF;
}

// Type 2 (FUN_100030f0): the answer's first 40 bytes must equal the entry values.
DWORD ValidateType2(Session s, const XTRAP_ANSWER* ans)
{
    if ((g_srvBuf.flags & 0x30) == 0)
    {
        s[9] = (s[9] & 0xFFFF0FF) | 0x100;
        return 0;
    }
    DWORD flags = s[9];
    if ((flags & 0xF0000000) == 0)
    {
        s[2] = 0x212;
        s[1] = 4;
        return 0xF;
    }
    DWORD v = ans->sub & 0xFFFF;
    if (v != 0x4FFF)
    {
        if (v == 0x3FFF)
            s[9] = (flags & 0xFFFFFFF) | 0x10000000;
        s[9] = (s[9] & 0xFFFFF1FF) | 0x100;
        return 0;
    }
    s[9] = flags & 0xFFFFFFF;
    const BYTE* aBytes = (const BYTE*)ans->detect;
    const BYTE* bBytes = (const BYTE*)&s[26];
    for (DWORD i = 0; i < 0x28; ++i)
    {
        if (aBytes[i] != bBytes[i])
        {
            s[2] = 0x205;
            s[1] = 4;
            memcpy(&s[52], &s[26], 40);
            s[62] = i;
            ((BYTE*)&s[63])[0] = aBytes[i];
            ((BYTE*)&s[63])[1] = bBytes[i];
            s[64] = s[36];
            s[65] = s[38];
            s[66] = s[37];
            return 0xF;
        }
    }
    s[9] = (s[9] & 0xFFFFF1FF) | 0x100;
    return 0;
}

// Type 3 (FUN_10003350): answers are recorded into the block's window slots; a
// repeated window id with a different flag value is a detect. On a lookup failure
// the original writes the detect code into the mode field (kept as-is).
DWORD ValidateType3(Session s, const XTRAP_ANSWER* ans)
{
    if ((g_srvBuf.flags & 0xC0) == 0)
    {
        s[1] = 1;
        return 0;
    }
    BYTE* blk = NULL;
    DWORD rc = MapLookup(&s[42], &blk, s);
    if (rc != 0)
    {
        s[1] = rc;
        return 0xF;
    }
    if (RD32(blk, 0x3084) == 1)
        FlushWindow(blk);
    if (s[41] != 0)
    {
        if (s[41] == ans->detect[2])
        {
            s[1] = 1;
            return 0;
        }
        s[1] = 4;
        s[2] = 0x214;
        s[52] = s[39];
        s[53] = s[40];
        s[54] = s[41];
        s[55] = ans->detect[0];
        s[56] = ans->detect[1];
        s[57] = ans->detect[2];
        memcpy(&s[58], &ans->detect[3], 40);
        return 0xF;
    }
    if (RD32(blk, 0x3098) == 0)
    {
        WR32(blk, 0x30CC, ans->detect[2]);
        memcpy(blk + 0x30A4, &ans->detect[3], 40);
        WR32(blk, 0x309C, RD32(blk, 0x309C) + 1);
    }
    else
    {
        for (DWORD off = 0; off < 0x9C; off += 0x34)
        {
            DWORD id = RD32(blk, 0x30CC + off);
            if (id == ans->detect[2])
            {
                DWORD old = RD32(blk, 0x309C + off);
                WR32(blk, 0x309C + off, old + 1);
                if ((old > 100) && (RD32(blk, 0x3084) == 1))
                {
                    AppendHistoryRecord(blk, off);
                    WR32(blk, 0x3084, 0);
                }
                break;
            }
            if (id == 0)
            {
                WR32(blk, 0x30CC + off, ans->detect[2]);
                memcpy(blk + 0x30A4 + off, &ans->detect[3], 40);
                WR32(blk, 0x309C + off, RD32(blk, 0x309C + off) + 1);
            }
            else
            {
                WR32(blk, 0x30A0 + off, RD32(blk, 0x30A0 + off) + 1);
            }
        }
    }
    WR32(blk, 0x3098, RD32(blk, 0x3098) + 1);
    return 0;
}

void FillDetect215(Session s, const XTRAP_ANSWER* ans)
{
    s[68] = ans->detect[22];
    s[52] = ans->detect[6];
    memcpy(&s[63], &ans->detect[17], 20);
    memcpy(&s[53], &ans->detect[7], 20);
    memcpy(&s[58], &ans->detect[12], 20);
}

// Type 4 (FUN_100037c0): build-id tracking against the server entries/candidates.
DWORD ValidateType4(Session s, const XTRAP_ANSWER* ans)
{
    if ((g_srvBuf.flags & 0x300) == 0)
    {
        s[1] = 1;
        return 0;
    }
    if ((ans->detect[0] < 0xA6002000) || (ans->detect[24] == 0))
    {
        s[1] = 4;
        s[2] = 0x217;
        s[52] = g_srvBuf.maxId;
        s[53] = ans->detect[0];
        s[54] = ans->detect[1];
        memcpy(&s[55], &ans->detect[23], 20);
        return 0xF;
    }
    if (g_srvBuf.running == 1)
        PromoteStaleCandidate();
    DWORD buildId = ans->detect[0];
    bool gotoTail = false;
    if (g_srvBuf.maxId < buildId)
    {
        if (g_srvBuf.running == 0)
        {
            g_srvBuf.running = 1;
            ResetCandidates();
            g_srvBuf.curId = buildId;
            memcpy(g_srvBuf.candK[0], &ans->detect[23], 20);
        }
        else if ((g_srvBuf.running == 1) && (g_srvBuf.curId == buildId))
        {
            bool found = false;
            for (DWORD i = 0; i < 3; ++i)
            {
                if ((g_srvBuf.candK[i][1] == ans->detect[24]) &&
                    (g_srvBuf.candK[i][2] == ans->detect[25]) &&
                    (g_srvBuf.candK[i][4] == ans->detect[27]) &&
                    (g_srvBuf.candK[i][3] == ans->detect[26]))
                {
                    DWORD n = g_srvBuf.candCnt[i];
                    found = true;
                    g_srvBuf.candCnt[i] = n + 1;
                    if (n > 100)
                    {
                        g_srvBuf.running = 0;
                        PromoteCandidate(i);
                        gotoTail = true;
                        break;
                    }
                }
                else if (g_srvBuf.candK[i][1] != 0)
                {
                    DWORD n = g_srvBuf.candOther[i];
                    g_srvBuf.candOther[i] = n + 1;
                    if (n > 100)
                    {
                        memset(g_srvBuf.candK[i], 0, 20);
                        g_srvBuf.candOther[i] = 0;
                        g_srvBuf.candCnt[i] = 0;
                    }
                }
            }
            if (!found && !gotoTail)
            {
                for (DWORD i = 0; i < 3; ++i)
                {
                    if (g_srvBuf.candK[i][1] == 0)
                    {
                        memcpy(g_srvBuf.candK[i], &ans->detect[23], 20);
                        memcpy(g_srvBuf.candV[i], &ans->detect[1], 20);
                        break;
                    }
                }
            }
        }
    }
    else if (buildId < g_srvBuf.minId)
    {
        int best = 0;
        for (int i = 1; i < 3; ++i)
        {
            if (g_srvBuf.entries[i].id < g_srvBuf.entries[best].id)
                best = i;
        }
        if (g_srvBuf.entries[best].id == 0)
        {
            g_srvBuf.entries[best].id = buildId;
            memcpy(g_srvBuf.entries[best].k, &ans->detect[23], 20);
            memcpy(g_srvBuf.entries[best].v, &ans->detect[1], 20);
            g_srvBuf.minId = buildId;
        }
        else if (buildId < g_srvBuf.minId)
        {
            s[1] = 4;
            s[2] = 0x222;
            s[52] = g_srvBuf.minId;
            s[53] = buildId;
            s[54] = ans->detect[1];
            memcpy(&s[55], &ans->detect[23], 20);
            if ((s[9] & 0xF0000) == 0)
                return 0xF;
            gotoTail = true;
        }
    }
    else
    {
        for (DWORD i = 0; i < 3; ++i)
        {
            if (g_srvBuf.entries[i].id == buildId)
            {
                if ((g_srvBuf.entries[i].k[2] == ans->detect[25]) &&
                    (g_srvBuf.entries[i].k[4] == ans->detect[27]) &&
                    (g_srvBuf.entries[i].k[3] == ans->detect[26]) &&
                    (g_srvBuf.entries[i].k[1] == ans->detect[24]))
                {
                    s[9] = (s[9] & 0xFFF1FFFF) | 0x10000;
                    break;
                }
                s[1] = 4;
                s[2] = 0x218;
                s[52] = buildId;
                s[53] = ans->detect[1];
                memcpy(&s[59], &ans->detect[23], 20);
                memcpy(&s[54], g_srvBuf.entries[i].k, 20);
                if ((s[9] & 0xF0000) == 0)
                    return 0xF;
                gotoTail = true;
                // the original falls through the loop here; a later slot may still
                // overwrite the mode/code (kept)
            }
            else if (i == 2)
            {
                s[1] = 4;
                s[2] = 0x219;
                s[53] = 3;
                s[52] = buildId;
                s[54] = g_srvBuf.entries[0].id;
                s[55] = g_srvBuf.entries[1].id;
                s[56] = g_srvBuf.entries[2].id;
                if ((s[9] & 0xF0000) == 0)
                    return 0xF;
                gotoTail = true;
            }
        }
    }
    (void)gotoTail;
    DWORD cnt = ans->detect[6];
    if (cnt == 0)
    {
        s[1] = 4;
        s[2] = 0x215;
        FillDetect215(s, ans);
        return 0xF;
    }
    bool bad = false;
    if (cnt > 4)
        cnt = 4;
    for (DWORD j = 0; j < cnt; ++j)
    {
        if (((ans->detect[12 + j] + 10 + ans->detect[17 + j]) < ans->detect[22]) &&
            (ans->detect[7 + j] != 0) && (ans->detect[17 + j] != 0))
            bad = true;
    }
    if (bad)
    {
        DWORD c = s[4];
        s[4] = ((c & 0xFFFFFF00) + 0x100 ^ c) & 0xFF00 ^ c;
        if ((c & 0xFF00) < 0x301)
            return 0;
        s[1] = 4;
        s[2] = 0x215;
        FillDetect215(s, ans);
        return 0xF;
    }
    s[4] = s[4] & 0xFFFF00FF;
    return 0;
}

// Type 5 (FUN_10003d20): timing-window ids must stay ahead of the reported values.
DWORD ValidateType5(Session s, const XTRAP_ANSWER* ans)
{
    if ((g_srvBuf.flags & 0xC00) == 0)
    {
        s[1] = 1;
        return 0;
    }
    DWORD cnt = ans->detect[3];
    if (cnt < 6)
    {
        if (cnt == 0)
        {
            s[1] = 4;
            s[2] = 0x216;
            s[68] = ans->detect[17];
            s[52] = ans->detect[3];
            memcpy(&s[63], &ans->detect[12], 20);
            memcpy(&s[53], &ans->detect[2], 20);
            memcpy(&s[58], &ans->detect[7], 20);
            return 0xF;
        }
        if (cnt > 4)
            cnt = 4;
        for (DWORD j = 0; j < cnt; ++j)
        {
            if (((ans->detect[7 + j] + 10 + ans->detect[12 + j]) < ans->detect[17]) &&
                (ans->detect[2 + j] != 0) && (ans->detect[12 + j] != 0))
                return 0xF;
        }
        s[4] &= 0xFF00FFFF;
    }
    return 0;
}

// ---- challenge builders (Step1 states 1..5) ----
// State 1 (FUN_100028c0): ten hash-slot challenge values.
DWORD GenState1(Session s, BYTE* out)
{
    DWORD values[28];
    memset(values, 0, sizeof(values));
    DWORD type = ((s[9] & 0xF0) == 0) ? 1 : s[16];
    s[25] = 1;   // FUN_10001d50() always returns 1
    if ((g_srvBuf.flags & 0x30000000) == 0x30000000)
    {
        for (DWORD i = 0; i < 10; ++i)
        {
            values[i] = i;
            s[15 + i] = i;
        }
    }
    else
    {
        GenerateChallenge(values, &s[15], 10, s[25]);
    }
    DWORD built = BuildPacket(type, 0, (BYTE*)values, 0x70, s[3], out);
    return (built == 1) ? 1 : 0;
}

// State 2 (FUN_10002990): one map entry's values (kept in the session; the packet
// carries only the entry id and the two flags - the nine zero DWORDs are the
// original's, its payload buffer is never filled with the entry values).
DWORD GenState2(Session s, BYTE* out)
{
    rand();
    DWORD payload[13];
    memset(payload, 0, sizeof(payload));
    if ((g_srvBuf.flags & 3) == 3)
    {
        BYTE* blk = NULL;
        DWORD rc = MapLookup(&s[42], &blk, s);
        if (rc != 0)
        {
            s[1] = 4;
            s[2] = rc;
            return 0xF;
        }
        if ((s[9] & 0xF000000) == 0)
        {
            BYTE* entry = blk + (DWORD)(rand() % 100) * 0x2C;
            s[36] = RD32(entry, 0);
            s[38] = RD32(blk, 0x3140);
            memcpy(&s[26], entry + 4, 40);
            s[37] = (s[9] & 0xF00) ? 80000 : 0;
        }
    }
    payload[0] = s[36];
    payload[10] = s[38];
    payload[11] = s[37];
    s[9] = (s[9] & 0xFFFFFFF) | 0x10000000;
    DWORD built = BuildPacket(s[17], 0, (BYTE*)payload, 0x34, s[3], out);
    return (built == 1) ? 1 : 0;
}

// State 3 (FUN_10002ac0): the timing-window pair from the matched map block.
DWORD GenState3(Session s, BYTE* out)
{
    DWORD payload[13];
    memset(payload, 0, sizeof(payload));
    bool useDefaults = true;
    if ((g_srvBuf.flags & 0xC0) == 0)
    {
        s[41] = 0;
    }
    else if ((g_srvBuf.flags & 3) == 3)
    {
        BYTE* blk = NULL;
        DWORD rc = MapLookup(&s[42], &blk, s);
        if (rc != 0)
        {
            s[1] = 4;
            s[2] = rc;
            return 1;   // the original returns true here, not 0xF
        }
        useDefaults = false;
        if ((s[9] & 0xF000000) == 0)
        {
            bool picked = false;
            if (RD32(blk, 0x3084) == 0)
            {
                if ((DWORD)((int)time(NULL) - 0x78) <= RD32(blk, 0x308C))
                {
                    picked = true;
                }
                else
                {
                    WR32(blk, 0x3084, 1);
                    WR32(blk, 0x308C, (DWORD)time(NULL));
                    DWORD base = s[45];
                    DWORD u3 = (DWORD)rand() % base;
                    if (u3 < 100)
                        u3 += 100;
                    else if ((base >> 2) < u3)
                        u3 = 4000;
                    DWORD u1 = s[45];
                    DWORD u4 = (DWORD)rand() % u1;
                    if (u1 - u3 < u4)
                        u4 -= u3;
                    WR32(blk, 0x3090, s[42] + u4);
                    WR32(blk, 0x3094, u3);
                    WR32(blk, 0x3098, 0);
                    WR32(blk, 0x30CC, 0);
                    WR32(blk, 0x3100, 0);
                    WR32(blk, 0x3134, 0);
                    WR32(blk, 0x309C, 0);
                    WR32(blk, 0x30D0, 0);
                    WR32(blk, 0x3104, 0);
                    WR32(blk, 0x30A0, 0);
                    WR32(blk, 0x30D4, 0);
                    WR32(blk, 0x3108, 0);
                }
            }
            else if ((RD32(blk, 0x3090) == s[39]) && (RD32(blk, 0x3094) == s[40]))
            {
                picked = true;
            }
            if (picked)
            {
                DWORD idx = (DWORD)rand() % 400;
                s[39] = RD32(blk, 0x1130 + idx * 0x14);
                s[40] = RD32(blk, 0x1134 + idx * 0x14);
                s[41] = RD32(blk, 0x1140 + idx * 0x14);
            }
            else
            {
                s[39] = RD32(blk, 0x3090);
                s[40] = RD32(blk, 0x3094);
                s[41] = 0;
            }
        }
    }
    if (useDefaults)
    {
        s[39] = 0x401000;
        s[40] = 0x400;
    }
    payload[0] = s[39];
    payload[1] = s[40];
    DWORD built = BuildPacket(s[18], 0, (BYTE*)payload, 0x34, s[3], out);
    return (built == 1) ? 1 : 0;
}

DWORD GenState4(Session s, BYTE* out)
{
    DWORD built = BuildPacket(s[19], 0, NULL, 0, s[3], out);
    return (built == 1) ? 1 : 0;
}

DWORD GenState5(Session s, BYTE* out)
{
    DWORD built = BuildPacket(s[20], 0, NULL, 0, s[3], out);
    return (built == 1) ? 1 : 0;
}

} // namespace

extern "C" {

// FUN_10002060
__declspec(dllexport) DWORD __cdecl XTrap_S_Start(DWORD /*timeout*/, DWORD mapCount, void* maps, void* /*reserved*/)
{
    DWORD oldFlags = g_srvBuf.flags;
    BuildCrcTable();
    memset(&g_srvBuf, 0, sizeof(g_srvBuf));
    g_srvBuf.mapCount = mapCount;
    g_srvBuf.maps = (BYTE*)maps;
    g_srvBuf.flags = oldFlags;
    g_srvBuf.maxId = 0xA6002000;
    g_srvBuf.minId = 0xA6002000;
    if (((oldFlags & 3) != 0) && (mapCount != 0))
    {
        BYTE* blk = (BYTE*)maps + 0x3088;
        for (DWORD i = 0; i < mapCount; ++i)
        {
            BYTE* head = blk - 4;
            for (int k = 0; k < 0x2D; ++k)
                WR32(head, k * 4, 0);
            if (RD32(blk, 0x2C * 4) < XTRAP_MAP_FLOOR)
                return 7;
            WR32(blk, 0, 0);
            WR32(blk, 4, 0);
            blk += XTRAP_MAP_SIZE;
            WR32(head, 0, 0);
        }
    }
    return 0;
}

// FUN_10002110
__declspec(dllexport) DWORD __cdecl XTrap_S_SessionInit(DWORD timeout, DWORD /*mapCount*/, void* /*maps*/, void* session)
{
    if (!session)
        return 3;
    DWORD* s = (DWORD*)session;
    memset(s, 0, XTRAP_SESSION_DWORDS * sizeof(DWORD));
    s[0] = 1;
    s[10] = timeout;
    s[1] = 1;
    s[12] = 0x14;
    s[3] = 100;
    return 0;
}

__declspec(dllexport) DWORD __cdecl XTrap_S_SetActiveCode(DWORD code)
{
    if (code < 0xFFFFFC4)
    {
        if (code == 0xFFFFFC3)
        {
            g_srvBuf.flags = (g_srvBuf.flags & 0xFFFFFF0F) | 0x3F0F;
            return 0;
        }
        if (code == 4)
        {
            g_srvBuf.flags |= 0x30000000;
            return 0;
        }
        if (code == 0xFFFFF0C)
        {
            g_srvBuf.flags = (g_srvBuf.flags & 0xFFFFFF0C) | 0x3F0C;
            return 0;
        }
    }
    else if (code == 0xFFFFFFF)
    {
        g_srvBuf.flags |= 0x3FFF;
    }
    return 0;
}

__declspec(dllexport) DWORD __cdecl XTrap_S_GetServerBuffer(void** out)
{
    *out = &g_srvBuf;
    return 0;
}

__declspec(dllexport) void __cdecl XTrap_S_SetModuleOn(DWORD flags)
{
    if ((flags & 0x200) != 0)
        StartLogThread();
    InterlockedExchange((LONG*)&g_dwModuleFlags, g_dwModuleFlags | flags);
}

__declspec(dllexport) void __cdecl XTrap_S_SetModuleOff(DWORD flags)
{
    if ((flags & 0x200) != 0)
        StopLogThread();
    InterlockedExchange((LONG*)&g_dwModuleFlags, g_dwModuleFlags & ~flags);
}

__declspec(dllexport) DWORD __cdecl XTrap_S_SetOption(int option, DWORD* value)
{
    if (option == 1)
    {
        g_nOptionEnabled = 1;
        g_dwOptionThreshold = *value;
    }
    return 0;
}

// XTrap_S_SaveLog: formats the detect report of the session into a log line, copies
// it to outBuf when module flag 0x100 is on, and queues it for the log file when
// flag 0x200 is on. Returns 0.
__declspec(dllexport) DWORD __cdecl XTrap_S_SaveLog(void* session, void* /*reserved*/, char* outBuf,
                                                     const char* s1, const char* s2, const char* s3,
                                                     const char* s4, int n1)
{
    char header[1024] = {0};
    char body[1024] = {0};
    SYSTEMTIME st;
    memset(&st, 0, sizeof(st));
    GetLocalTime(&st);
    _snprintf_s(header, sizeof(header), _TRUNCATE, "[%02d:%02d:%02d] [%s][%s][%s][%s][%d] ",
            (int)st.wHour, (int)st.wMinute, (int)st.wSecond, s1, s2, s3, s4, n1);
    DWORD* s = (DWORD*)session;
    DWORD* det = &s[52];
    DWORD code = s[2];
    switch (code)
    {
    case 0x201:
        _snprintf_s(body, sizeof(body), _TRUNCATE, "%08X_%08X %08X_%d_%d %08X_%d_%08X_%08X", 0x515, code,
                det[0], (int)det[1], (int)det[2], det[4], (int)det[3], (int)det[6], (int)det[5]);
        break;
    case 0x202:
    case 0x203:
    case 0x204:
    case 0x220:
    {
        const char* m6 = (det[6] != det[1]) ? "F" : "T";
        const char* m9 = (det[9] != det[4]) ? "F" : "T";
        const char* m8 = (det[8] != det[3]) ? "F" : "T";
        const char* m7 = (det[7] != det[2]) ? "F" : "T";
        _snprintf_s(body, sizeof(body), _TRUNCATE, "%08X_%08X %08X_%08X_%08X_%08X %08X_%08X_%08X_%08X %s.%s.%s.%s", 0x515, code,
                det[7], det[8], det[9], det[6], det[2], det[3], det[4], det[1],
                m7, m8, m9, m6);
        break;
    }
    case 0x205:
        _snprintf_s(body, sizeof(body), _TRUNCATE, "%08X_%08X %d", 0x515, code, (int)det[10]);
        break;
    case 0x206:
        _snprintf_s(body, sizeof(body), _TRUNCATE, "%08X_%08X %08X_%08X_%08X_%08X_%08X_%08X", 0x515, code,
                det[0], det[1], det[3], det[2], det[4], det[5]);
        break;
    case 0x207:
        _snprintf_s(body, sizeof(body), _TRUNCATE, "%08X_%08X %d_%d_%d_%d_%d_%d", 0x515, code,
                (int)det[1], (int)det[2], (int)det[0], (int)det[3], (int)det[4], (int)det[5]);
        break;
    case 0x210:
        _snprintf_s(body, sizeof(body), _TRUNCATE, "%08X_%08X %08X_%08X_%08X_%08X_%08X", 0x515, code,
                det[1], det[0], det[2], det[4], det[3]);
        break;
    case 0x211:
        _snprintf_s(body, sizeof(body), _TRUNCATE, "%08X_%08X %08X_%08X", 0x515, code, det[0], det[1]);
        break;
    case 0x214:
        _snprintf_s(body, sizeof(body), _TRUNCATE, "%08X_%08X %08X_%d_%08X %08x_%d_%08X", 0x515, code,
                det[0], (int)det[1], det[2], det[3], (int)det[4], det[5]);
        break;
    case 0x215:
    case 0x216:
        _snprintf_s(body, sizeof(body), _TRUNCATE, "%08X_%08X %d_%08X %08X.%08X.%08X.%08X.%08X %08X.%08X.%08X.%08X.%08X %08X.%08X.%08X.%08X.%08X",
                0x515, code, (int)det[0], det[16], det[1], det[2], det[3], det[4], det[5],
                det[6], det[7], det[8], det[9], det[10], det[11], det[12], det[13], det[14], det[15]);
        break;
    case 0x217:
    case 0x221:
    case 0x222:
        _snprintf_s(body, sizeof(body), _TRUNCATE, "%08X_%08X %08X(%08X)_%08X %08X_%08X_%08X_%08X", 0x515, code,
                det[0], det[1], det[2], det[5], det[6], det[7], det[4]);
        break;
    case 0x218:
        _snprintf_s(body, sizeof(body), _TRUNCATE, "%08X_%08X %08X_%08X %08X.%08X.%08X.%08X %08X.%08X.%08X.%08X", 0x515, code,
                det[0], det[1], det[4], det[5], det[6], det[3], det[9], det[10], det[11], det[8]);
        break;
    case 0x219:
        _snprintf_s(body, sizeof(body), _TRUNCATE, "%08X_%08X %08X_%d %08X.%08X.%08X", 0x515, code,
                det[0], (int)det[1], det[2], det[3], det[4]);
        break;
    default:
        _snprintf_s(body, sizeof(body), _TRUNCATE, "%08X_%08X", 0x515, code);
        break;
    }
    strcat_s(header, sizeof(header), body);
    if (((g_dwModuleFlags & 0x100) != 0) && (outBuf != NULL))
        strcpy_s(outBuf, 1024, header);  // caller buffer contract: 1024
    if ((g_dwModuleFlags & 0x200) != 0)
        EnqueueLog(header);
    return 0;
}

__declspec(dllexport) DWORD __cdecl XTrap_S_SessionReset()
{
    return 0;
}

__declspec(dllexport) DWORD __cdecl XTrap_CS_Loading(void* session)
{
    if (g_nOptionEnabled == 0)
        return 1;
    DWORD* s = (DWORD*)session;
    s[48] = 4;
    s[49] = 1;
    s[50] = 0;
    s[51] = 0;
    return 0;
}

__declspec(dllexport) DWORD __cdecl XTrap_S_SendGamePacket(void* session)
{
    if (g_nOptionEnabled == 0)
        return 1;
    DWORD* s = (DWORD*)session;
    if ((s[48] == 3) || (s[48] == 4) || (s[48] == 1))
    {
        s[48] = 2;
        s[50]++;
    }
    return 0;
}

__declspec(dllexport) DWORD __cdecl XTrap_S_RecvGamePacket(void* session)
{
    if (g_nOptionEnabled == 0)
        return 1;
    DWORD* s = (DWORD*)session;
    if (s[48] == 2)
    {
        s[48] = 1;
        s[51]++;
    }
    return 0;
}

// FUN_100021c0
__declspec(dllexport) DWORD __cdecl XTrap_CS_Step1(void* session, void* buffer)
{
    DWORD* s = (DWORD*)session;
    BYTE* out = (BYTE*)buffer;
    if ((s == NULL) || (out == NULL))
        return 3;
    if (s[11] == 0)
        s[12] = 0x14;
    else
        s[12] = (DWORD)((int)time(NULL) - (int)s[11]);
    s[11] = (DWORD)time(NULL);
    if (s[1] == 3)
    {
        XTRAP_ANSWER ans;
        ans.type = s[5];
        ans.sub = s[6];
        memcpy(ans.detect, &s[52], 28 * sizeof(DWORD));
        switch (ans.type)
        {
        case 1: ValidateType1(s, &ans); break;
        case 2: ValidateType2(s, &ans); break;
        case 3: ValidateType3(s, &ans); break;
        case 4: ValidateType4(s, &ans); break;
        case 5: ValidateType5(s, &ans); break;
        case 7:
            SendDetect(s, out);
            return 0xF;
        }
        switch (s[0])
        {
        case 1: s[0] = 2; break;
        case 2: s[0] = 3; break;
        case 3: s[0] = 4; break;
        case 4: s[0] = 5; break;
        case 5: s[0] = ((s[9] & 0xF0000000) != 0) + 2; break;
        }
    }
    if (s[1] == 4)
        return SendDetect(s, out);
    DWORD result = PktCountCheck(s);
    if (result == 0xF)
    {
        s[2] = 0x210;
        s[53] = s[48];
        s[52] = s[47];
        s[54] = s[49];
        s[56] = s[51];
        s[55] = s[50];
        s[57] = g_dwOptionThreshold;
        return SendDetect(s, out);
    }
    switch (s[0])
    {
    case 0:
        s[1] = 1;
        result = 0;
        break;
    case 1: result = GenState1(s, out); break;
    case 2: result = GenState2(s, out); break;
    case 3: result = GenState3(s, out); break;
    case 4: result = GenState4(s, out); break;
    case 5: result = GenState5(s, out); break;
    default:
        return 1;
    }
    if (result != 1)
    {
        if (result == 0xF)
            return SendDetect(s, out);
        s[13] += s[12];
        if (s[10] < s[13])
        {
            s[2] = 0x207;
            s[53] = s[10];
            s[54] = s[13];
            s[52] = s[12];
            s[55] = 0;
            s[56] = s[14];
            s[57] = s[3];
            return SendDetect(s, out);
        }
        if ((s[9] & 0xF) == 1)
            ExtraFields(s, out);
        s[1] = 2;
        s[9] = (s[9] & 0xF1FFFFFF) | 0x1000000;
        PktResetSend(s);
        return result;
    }
    return 1;
}

// FUN_10002510
__declspec(dllexport) DWORD __cdecl XTrap_CS_Step3(void* session, void* buffer)
{
    rand();
    DWORD* s = (DWORD*)session;
    BYTE* ans = (BYTE*)buffer;
    if ((s == NULL) || (ans == NULL))
        return 3;
    DWORD* a = (DWORD*)ans;
    if (a[31] == 0)
    {
        s[1] = 4;
        s[2] = 0x223;
        s[52] = a[0];
        s[56] = a[31];
        s[57] = 0;
        s[54] = s[3];
        s[55] = a[30];
        s[53] = a[1];
        return 0xF;
    }
    DWORD crc = Crc32(ans, 0x7C);
    if (crc != a[31])
    {
        s[1] = 4;
        s[2] = 0x206;
        s[52] = a[0];
        s[56] = a[31];
        s[57] = crc;
        s[54] = s[3];
        s[55] = a[30];
        s[53] = a[1];
        return 0xF;
    }
    DWORD flags = s[9];
    if (((flags & 0xF0) == 0) && (a[0] != 1))
    {
        PktResetAll(s);
        return 0;
    }
    if (a[30] == s[3])
    {
        s[9] = flags & 0xF0FFFFFF;
        s[3]++;
        s[14]++;
        if ((a[1] & 0xF0000000) != 0)
        {
            s[9] = (flags & 0xF0FFFFF1) | 1;
            s[7] = a[1] & 0xF0000;
            s[8] = a[1] & 0xF000000;
        }
        s[5] = a[0];
        s[6] = a[1];
        s[1] = 3;
        if (a[0] != 7)
            memcpy(&s[52], &a[2], 28 * sizeof(DWORD));
        if ((s[9] & 0xF) != 1)
            s[13] = 0;
    }
    PktResetAll(s);
    return 0;
}

} // extern "C"

BOOL WINAPI DllMain(HINSTANCE hInstance, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
        DisableThreadLibraryCalls(hInstance);
    return TRUE;
}
