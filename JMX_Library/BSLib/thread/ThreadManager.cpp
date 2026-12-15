#include "ThreadManager.h"

#include <stdlib.h>
#include <time.h>
#include <process.h>

#include "BSNet/NetEngineLog.h"
#include "BSLib/BSDebug.h"

#if defined(JMX_FRAMEWORK_2007_CLIENT) && !defined(JMX_FRAMEWORK_2007)
#error JMX_FRAMEWORK_2007_CLIENT needs JMX_FRAMEWORK_2007 (the launcher's framework)
#endif

// The 2007 framework of FarmManager logs integers; the copy in the launcher (silkroad.exe) logs
// doubles like the later framework and names its own source tree.
#if defined(JMX_FRAMEWORK_2007) && !defined(JMX_FRAMEWORK_2007_CLIENT)
#define THREADMANAGER_CLAMP_INT
#endif

#ifdef THREADMANAGER_CLAMP_INT
// FarmManager 0x47dbd0: the CLAMP() log with integers and the relative file name.
static void ClampLog(int nMin, int nMax, int nLine)
{
    NetEngineLog(0x2000001, "CLAMP() ==> min(%d) exceeded max(%d) value), File: %s, Line: %d",
                 nMin, nMax, ".\\thread\\threadmanager.cpp", nLine);
}
#else
// The CLAMP() log names the original source file.
#if defined(JMX_FRAMEWORK_2007_CLIENT)
// silkroad.exe 0x42bbb0: lines 92 / 93.
static const char s_szThreadManagerFile[] =
    "E:\\vss_2005(jmx_ljhoonlee2)\\JMX_Library\\BSLib\\thread\\threadmanager.cpp";
#define THREADMANAGER_CLAMP_LINE_MIN 92
#define THREADMANAGER_CLAMP_LINE_MAX 93
#elif defined(JMX_FRAMEWORK_2011)
// AgentServer 0x48a100: the 2011 source tree, lines 94 / 95.
static const char s_szThreadManagerFile[] =
    "D:\\WORK2005\\Source\\JMX_Library\\BSLib\\thread\\threadmanager.cpp";
#define THREADMANAGER_CLAMP_LINE_MIN 94
#define THREADMANAGER_CLAMP_LINE_MAX 95
#else
static const char s_szThreadManagerFile[] =
    "D:\\WORK2005\\JMX_Library\\BSLib\\thread\\threadmanager.cpp";
#define THREADMANAGER_CLAMP_LINE_MIN 92
#define THREADMANAGER_CLAMP_LINE_MAX 93
#endif

static void ClampLog(double dMin, double dMax, int nLine)
{
    NetEngineLog(0x2000001, "CLAMP() ==> min(%.3f) exceeded max(%.3f) value), File: %s, Line: %d",
                 dMin, dMax, s_szThreadManagerFile, nLine);
}
#endif

// ---------------------------------------------------------------------------------------------
// CThreadControl

CThreadControl::CThreadControl()
{
    m_pManager = NULL;
    m_bStop = FALSE;
    m_bSuspended = TRUE;
    m_hThread = NULL;
    m_dwThreadID = 0;
    m_dwExitCode = 0;
    m_dwKey = 0;
}

CThreadControl::~CThreadControl()
{
    Stop();
}

BOOL CThreadControl::Create(const THREAD_DESC* pDesc, CThreadManager* pManager, DWORD dwKey)
{
    m_pManager = pManager;
    m_desc = *pDesc;
    m_dwKey = dwKey;
    return CSimpleThread::Create(this, pDesc->dwStackSize, pDesc->nPriority) != FALSE;
}

void __stdcall CThreadControl::Run(void* pArg)
{
    if (!pArg)
        return;

    CServiceObject* pJob = m_desc.pJob;
    m_dwExitCode = (DWORD)-1;
    if (pJob)
    {
        srand(1);
        srand((unsigned)(time(NULL) ^ GetTickCount() ^ (GetCurrentProcessId() << 16) ^ GetCurrentThreadId()));
        m_dwExitCode = pJob->Run(&m_bStop, m_dwKey - 1);
        _endthreadex(m_dwExitCode);
    }
}

// Resumes the thread, raises the stop flag, signals the job and waits for the thread.
BOOL CThreadControl::Stop()
{
    CSingleLockBS lock(&m_cs, TRUE);
    if (!m_hThread)
        return FALSE;

    if (m_desc.pJob)
        BS_THREAD_TRACE(m_desc.pJob->GetRuntimeClass()->m_lpszClassName);
    Resume();
    m_bStop = TRUE;
    if (m_desc.pJob)
        m_desc.pJob->SignalStop();
    Close();
    if (m_desc.pJob)
        BS_THREAD_TRACE(m_desc.pJob->GetRuntimeClass()->m_lpszClassName);
    m_desc.pJob = NULL;
    return TRUE;
}

// ---------------------------------------------------------------------------------------------
// CThreadManager

BOOL OSIsWindowsNT()
{
    OSVERSIONINFOEXA vi;
    memset(&vi, 0, sizeof(vi));
    vi.dwOSVersionInfoSize = sizeof(OSVERSIONINFOEXA);
    if (!GetVersionExA((LPOSVERSIONINFOA)&vi))
    {
        vi.dwOSVersionInfoSize = sizeof(OSVERSIONINFOA);
        if (!GetVersionExA((LPOSVERSIONINFOA)&vi))
            return FALSE;
    }
    return vi.dwPlatformId == VER_PLATFORM_WIN32_NT;
}

CThreadManager::CThreadManager()
{
    m_dwLastKey = 0;
    m_pfnSetThreadIdealProcessor = NULL;
    if (OSIsWindowsNT() == TRUE)
    {
        HMODULE hKernel = LoadLibraryA("kernel32.dll");
        if (hKernel)
        {
            m_pfnSetThreadIdealProcessor =
                (PFN_SETTHREADIDEALPROCESSOR)GetProcAddress(hKernel, "SetThreadIdealProcessor");
            FreeLibrary(hKernel);
        }
    }
}

CThreadManager::~CThreadManager()
{
    DestroyAllThreads();
}

// Keys are never 0 or -1.
DWORD CThreadManager::NextThreadKey()
{
    if (++m_dwLastKey == (DWORD)-1)
        m_dwLastKey = 1;
    return m_dwLastKey;
}

// Stops and deletes every thread, last key first.
void CThreadManager::DestroyAllThreads()
{
    // Do not expose already deleted controls to workers finishing their last job.
    ThreadMap threads;
    {
        CSingleLockBS lock(&m_cs, TRUE);
        threads.swap(m_mapThreads);
    }
    for (ThreadMap::reverse_iterator it = threads.rbegin(); it != threads.rend(); ++it)
    {
        CThreadControl* pThread = it->second;
        pThread->Stop();
        delete pThread;
    }
}

// Called with m_cs held.
CThreadControl* CThreadManager::SpawnThread(DWORD* pdwThreadID, const THREAD_DESC* pDesc,
                                            DWORD dwCreateFlag)
{
    DWORD dwKey = NextThreadKey();
    CThreadControl* pThread = new CThreadControl;
    if (!pThread->Create(pDesc, this, dwKey))
    {
        if (pThread)
            delete pThread;
        return NULL;
    }

    if (pdwThreadID)
        *pdwThreadID = pThread->m_dwThreadID;
    m_mapThreads.insert(ThreadMap::value_type(dwKey, pThread));
    if (dwCreateFlag == CREATE_SUSPENDED)
        pThread->Suspend();
    else
        pThread->Resume();
    return pThread;
}

BOOL CThreadManager::CreateThreads(THREAD_AFFINITY* pAffinity, int nCount, DWORD* pdwThreadIDs,
                                   const THREAD_DESC* pDesc, DWORD dwCreateFlag)
{
    CSingleLockBS lock(&m_cs, TRUE);

    int nCPU = -1;
    if (pAffinity)
    {
        if (OSIsWindowsNT())
        {
            SYSTEM_INFO si;
            GetSystemInfo(&si);
            int nMax = (int)si.dwNumberOfProcessors - 1;

            if (nMax < 0)
            {
#ifdef THREADMANAGER_CLAMP_INT
                ClampLog(0, nMax, 92);
#else
                ClampLog(0.0, (double)(int)si.dwNumberOfProcessors - 1.0,
                         THREADMANAGER_CLAMP_LINE_MIN);
#endif
                pAffinity->nMinCPU = 0;
            }
            int n = pAffinity->nMinCPU;
            if (n < 0)
                n = 0;
            else if (n >= nMax)
                n = nMax;
            pAffinity->nMinCPU = n;

            if (nMax < 0)
            {
#ifdef THREADMANAGER_CLAMP_INT
                ClampLog(0, nMax, 93);
#else
                ClampLog(0.0, (double)(int)si.dwNumberOfProcessors - 1.0,
                         THREADMANAGER_CLAMP_LINE_MAX);
#endif
                pAffinity->nMaxCPU = 0;
            }
            n = pAffinity->nMaxCPU;
            if (n < 0)
                n = 0;
            else if (n >= nMax)
                n = nMax;
            nCPU = pAffinity->nMinCPU;
            pAffinity->nMaxCPU = n;
        }
        else
        {
            pAffinity = NULL;
        }
    }

    DWORD* pdwID = pdwThreadIDs;
    for (int i = 0; i < nCount; ++i, ++pdwID)
    {
        CThreadControl* pThread = SpawnThread(pdwThreadIDs ? pdwID : NULL, pDesc, dwCreateFlag);
        if (!pThread)
            return FALSE;

        if (pAffinity)
        {
            int nRange = pAffinity->nMaxCPU - pAffinity->nMinCPU + 1;
            int nIdeal;
            if (pAffinity->bRandom)
                // Reversed bounds (nRange 0 or below) take no ideal processor.
                nIdeal = nRange > 0 ? rand() % nRange + pAffinity->nMinCPU : -1;
            else if (nCPU < 0)
                nIdeal = 0;
            else
                nIdeal = nCPU >= 32 ? 31 : nCPU;

            if (nIdeal >= 0 && m_pfnSetThreadIdealProcessor)
            {
                m_pfnSetThreadIdealProcessor(pThread->m_hThread, nIdeal);
                nCPU = nIdeal;
            }
        }
    }
    return TRUE;
}

BOOL CThreadManager::ForEachThread(CTask* pOwner, PFN_THREADOP pfn)
{
    CSingleLockBS lock(&m_cs, TRUE);
    for (ThreadMap::iterator it = m_mapThreads.begin(); it != m_mapThreads.end(); ++it)
    {
        CThreadControl* pThread = it->second;
        if (pThread->m_desc.pOwner == pOwner && !(this->*pfn)(pThread))
            BS_THREAD_TRACE(pThread);
    }
    return TRUE;
}

BOOL CThreadManager::SuspendOne(CThreadControl* pThread)
{
    return pThread->Suspend() != FALSE;
}

BOOL CThreadManager::ResumeOne(CThreadControl* pThread)
{
    return pThread->Resume() != FALSE;
}

BOOL CThreadManager::StopOne(CThreadControl* pThread)
{
    return pThread->Stop() != FALSE;
}

BOOL CThreadManager::SuspendThreads(CTask* pOwner)
{
    return ForEachThread(pOwner, &CThreadManager::SuspendOne);
}

BOOL CThreadManager::ResumeThreads(CTask* pOwner)
{
    return ForEachThread(pOwner, &CThreadManager::ResumeOne);
}

// The stopped threads are deleted (the original kept them until the manager was destroyed).
BOOL CThreadManager::StopThreads(CTask* pOwner)
{
    CSingleLockBS lock(&m_cs, TRUE);
    for (ThreadMap::iterator it = m_mapThreads.begin(); it != m_mapThreads.end();)
    {
        CThreadControl* pThread = it->second;
        if (pThread->m_desc.pOwner != pOwner)
        {
            ++it;
            continue;
        }
        // Detach before joining. A worker may use the manager while leaving its job.
        const DWORD dwKey = it->first;
        m_mapThreads.erase(it);
        lock.Unlock();
        if (!StopOne(pThread))
            BS_THREAD_TRACE(pThread);
        delete pThread;
        lock.Lock();
        it = m_mapThreads.upper_bound(dwKey);
    }
    return TRUE;
}

// Entered from StartProc (the original: from the thunk) with (this, argument). The original
// jumps straight into Run, so the thread's return value is whatever Run left in eax; Run
// returns nothing here and the value is 0.
unsigned __stdcall CSimpleThread::ThunkProc(CSimpleThread* pThis, void* pArg)
{
    pThis->Run(pArg);
    return 0;
}

// Waits for the thread and closes the handle. After an assert dialog (or when the engine was
// told to shut down fast) the wait is limited to 100 ms.
BOOL CSimpleThread::Close()
{
    if (!m_hThread)
        return FALSE;

    WaitForSingleObject(m_hThread, g_bBSDebugAsserted ? 100 : INFINITE);
    CloseHandle(m_hThread);
    m_hThread = NULL;
    m_bSuspended = TRUE;
    return TRUE;
}
