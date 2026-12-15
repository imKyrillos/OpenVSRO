#include "CEFSystem.h"

#include <stdlib.h>             // rand
#include <windows.h>            // GetTickCount

#include "CEFEffect.h"          // g_EFEffectList and the pools of the runtime objects
#include "CEFGroup.h"
#include "CEFStoredEffect.h"
#include "CEFStoredObject.h"
#include "CEFUpdater.h"
#include "EasyFx.h"             // g_pEFFileManager
#include "EFGlobal.h"
#include "CVertexShader.h"

float g_afEFRandom[5000];       // 0x01114FF0
int   g_nEFRandomCursor = 0;    // 0x01119E10

namespace
{
    // 0xC94730: a pooled stored effect loaded from the file (it stays cached even when the file is not
    // an effect file).
    BOOL LoadStoredEffect(void* /*pOwner*/, const LString& path, CEFStoredEffect** ppStored)
    {
        *ppStored = CEFChunkObj<CEFStoredEffect, 256>::Allocate();
        (*ppStored)->LoadFromFile(path);
        return TRUE;
    }

    // 0xC8F920: a stored effect the cache drops goes back into its pool.
    void ReleaseStoredEffect(void* /*pOwner*/, CEFStoredEffect* pStored)
    {
        pStored->DetachAndRelease();
    }
}

SRefCache<LString, CEFStoredEffect*> g_EFStoredEffectCache(128);   // 0x01119E7C (constructor 0xC9CC20)
LMap<CEFStoredEffect*, LString>::Type g_EFStoredEffectNames;      // 0x01119E70

namespace
{
    // The callbacks of the cache (static initializers 0xD7B570 / 0xD7B7B0; the cache is its own owner).
    struct SStoredEffectCacheInit
    {
        SStoredEffectCacheInit()
        {
            g_EFStoredEffectCache.m_pfnLoad    = &LoadStoredEffect;
            g_EFStoredEffectCache.m_pfnRelease = &ReleaseStoredEffect;
            g_EFStoredEffectCache.m_pOwner     = &g_EFStoredEffectCache;
        }
    } s_storedEffectCacheInit;
}

// 0x01119E14 (static initializer 0xD7B480; its static destructor 0xD7EEC0 runs Shutdown a second time).
// Defined after the stored-effect cache so that it is destroyed before it (the original constructs it
// first; its second Shutdown then runs on the already destroyed, emptied containers).
CEFSystem g_EFSystem;

// 0xC906A0
CEFSystem::CEFSystem()
{
    g_pEFFileManager = NULL;
    g_nEFRandomCursor = 0;
    // A [0, 1) table that differs from run to run (the original divides by 32767, so 1.0 is possible,
    // and fills it before anything seeds the generator).
    srand((unsigned int)(GetTickCount() ^ (GetCurrentProcessId() << 16) ^ GetCurrentThreadId()));
    for (int i = 0; i < 5000; ++i)
        g_afEFRandom[i] = (float)((double)rand() / 32768.0);
}

// 0xC9BB00
CEFSystem::~CEFSystem()
{
    Shutdown();
}

// 0xC8E800
void CEFSystem::RestoreDeviceObjects()
{
    CreateEFDeviceObjects();
}

// 0xC8E810
void CEFSystem::InvalidateDeviceObjects()
{
    ReleaseEFDeviceObjects();
}

// 0xC9F5D0
bool CEFSystem::CreateEffect(const LString* pPath, IEasyFxEffect** ppEffect)
{
    if (!ppEffect)
        return false;
    CEFStoredEffect* pStored = g_EFStoredEffectCache.Acquire(*pPath);
    g_EFStoredEffectNames[pStored] = *pPath;
    CEFEffect* pEffect = pStored->CreateEffect();
    *ppEffect = pEffect ? static_cast<IEasyFxEffect*>(pEffect) : NULL;
    return true;
}

// 0xC908B0
void CEFSystem::SetViewMatrix(const D3DXMATRIX* pView)
{
    g_matEFView = *pView;
    UpdateEFViewMatrices();
}

// 0xC908D0
void CEFSystem::SetProjectionMatrix(const D3DXMATRIX* pProjection)
{
    g_matEFProjection = *pProjection;
    UpdateEFViewMatrices();
}

// 0xC9A900
void CEFSystem::Shutdown()
{
    // Every running effect releases itself (and leaves the list).
    while (CEFEffect* pEffect = g_EFEffectList.GetHead())
        static_cast<IEasyFxEffect*>(pEffect)->Release();

    g_EFStoredEffectCache.EvictRetired();

    CEFChunkObj<CEFElement, 8192>::ms_pool.DestroyFreeInstances();         // 0xC85350
    CEFChunkObj<CEFGroup, 8192>::ms_pool.DestroyFreeInstances();           // 0xC852C0
    CEFChunkObj<CEFUpdater, 1024>::ms_pool.DestroyFreeInstances();         // 0xC85470
    CEFChunkObj<CEFEffect, 128>::ms_pool.DestroyFreeInstances();           // 0xC853E0
    CEFChunkObj<CEFStoredObject, 512>::ms_pool.DestroyFreeInstances();     // 0xC851A0
    CEFChunkObj<CEFStoredEffect, 256>::ms_pool.DestroyFreeInstances();     // 0xC85230

    g_EFResourceCaches.m_textures.EvictRetired();      // 0xCB52A0
    g_EFResourceCaches.m_meshes.EvictRetired();        // 0xCB5350
    g_EFResourceCaches.m_animations.EvictRetired();    // 0xCB5400

    if (g_pEFParticleShader)
    {
        g_pEFParticleShader->Release();
        delete g_pEFParticleShader;
        g_pEFParticleShader = NULL;
    }
}

// 0xCAD200
void ReleaseEFStoredEffect(CEFStoredEffect* pStored)
{
    LMap<CEFStoredEffect*, LString>::Type::iterator it = g_EFStoredEffectNames.find(pStored);
    if (it != g_EFStoredEffectNames.end() && !g_EFStoredEffectCache.Release(it->second))
        g_EFStoredEffectNames.erase(it);
}

// 0xC877C0
float EFRandomFloat01()
{
    if (++g_nEFRandomCursor >= 5000)
        g_nEFRandomCursor = 0;
    return g_afEFRandom[g_nEFRandomCursor];
}

// 0xC877F0
float EFRandomFloatSigned()
{
    if (++g_nEFRandomCursor >= 5000)
        g_nEFRandomCursor = 0;
    float fValue = g_afEFRandom[g_nEFRandomCursor] - 0.5f;
    return fValue + fValue;
}
