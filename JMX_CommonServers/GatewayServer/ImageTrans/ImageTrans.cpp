// ImageTrans.dll - clean-room reimplementation of the captcha image renderer
// GatewayServer loads (fnImageTransToMemW / fnImageTransSetCodePage) plus the
// JPEG variants and the ATL COM coclass ImageTransform the original exports.
// Rewritten from the decompilation of the original 0x86 build:
//   - glyphs are rendered from the embedded 65536-record bitmap font table
//     (res\glyphs.bin, extracted byte-exact from the original's .data; record i
//     is {code, width, advance, height, 1bpp bits at 5-byte row pitch}),
//   - the distortion pass is the original's: rotation by p8 degrees and scale
//     by p9 percent (inverse mapping), noise pixels at 100-p10 density, a
//     per-row right shift and a fixed-point shear by p11, then p12 random lines,
//   - ToMemW packs the result 1bpp LSB-first into the same buffer the text was
//     drawn into (not cleared first, as in the original), zlib-compresses it at
//     level 9 and writes the {packed, raw, width, height} header the client
//     inflates (raw is (height+1)*alignedWidth in the original, kept).
// The COM coclass is a minimal shell: factory + IUnknown/IDispatch with the
// original CLSID/ProgID and registration keys. Nothing in this codebase drives
// it through COM; the flat exports carry the work.
#include <windows.h>
#include <objbase.h>
#include <oaidl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>

#include "zlib.h"
extern "C" {
#define XMD_H   // libjpeg-6b must not typedef INT16/INT32 over the SDK's (jmorecfg.h)
#include "jpeglib.h"
#undef XMD_H
}
#include <setjmp.h>

namespace
{

struct GLYPH_RECORD
{
    DWORD code;
    int   width;
    int   advance;
    int   height;
    BYTE  bits[168];   // rows of 5 bytes (33 rows fit)
};
C_ASSERT(sizeof(GLYPH_RECORD) == 0xB8);

const GLYPH_RECORD* g_pGlyphs;
bool                g_bGlyphsTried;
DWORD               g_dwCodePage;      // fnImageTransSetCodePage storage (default 0)
HINSTANCE           g_hModule;

const GLYPH_RECORD* GetGlyphs()
{
    if (!g_bGlyphsTried)
    {
        g_bGlyphsTried = true;
        HRSRC res = FindResource(g_hModule, MAKEINTRESOURCE(1), RT_RCDATA);
        if (res != NULL)
        {
            HGLOBAL data = LoadResource(g_hModule, res);
            if (data != NULL)
                g_pGlyphs = (const GLYPH_RECORD*)LockResource(data);
        }
    }
    return g_pGlyphs;
}

const GLYPH_RECORD* GlyphOf(WCHAR ch)
{
    static const GLYPH_RECORD empty;
    const GLYPH_RECORD* glyphs = GetGlyphs();
    if (glyphs == NULL)
        return &empty;
    return &glyphs[ch];
}

// FUN_10003a90: total advance plus (minJit + maxJit) / 2 of spacing per character,
// with the spacing arguments clamped exactly as the original clamps them.
void MeasureText(const WCHAR* text, int minJit, int maxJit, int* widthOut)
{
    if (minJit < 1)
        minJit = 1;
    if (maxJit < minJit)
        maxJit = minJit;
    int width = 0;
    for (const WCHAR* p = text; *p != L'\0'; ++p)
        width += GlyphOf(*p)->advance + (minJit + maxJit) / 2;
    *widthOut = width;
}

// FUN_10003af0: blit the text byte-per-pixel at (x0, y0). Each character advances
// the cursor by its advance plus a jitter of rand()%minJit - minJit + maxJit; a
// character whose advance would pass maxX is not drawn and stops the text.
void DrawText(int x0, int y0, const WCHAR* text, BYTE* dst, int pitch, int maxX, int maxY,
              int minJit, int maxJit)
{
    if (x0 < 0)
        x0 = 0;
    if (y0 < 0)
        y0 = 0;
    if (minJit < 1)
        minJit = 1;
    if (maxJit < minJit)
        maxJit = minJit;
    int cursorX = x0;
    for (const WCHAR* p = text; *p != L'\0'; ++p)
    {
        const GLYPH_RECORD* glyph = GlyphOf(*p);
        BYTE* dstRow = dst + y0 * pitch + cursorX;
        int rnd = rand();
        cursorX += glyph->advance + (rnd % minJit - minJit) + maxJit;
        if (cursorX > maxX)
            return;
        for (int row = 0; row < glyph->height; ++row)
        {
            if (y0 + row >= maxY)
                break;
            for (int col = 0; col < glyph->width; ++col)
            {
                int bit = (glyph->bits[row * 5 + col / 8] >> (col & 7)) & 1;
                dstRow[col] = bit ? 1 : 0;
            }
            dstRow += pitch;
        }
    }
}

inline long long RoundLL(long double v)
{
    return (v >= 0) ? (long long)(v + 0.5L) : -(long long)(-v + 0.5L);
}

void DrawLine(BYTE* img, int w, int x1, int y1, int x2, int y2)
{
    long stepX = (long)(x2 - x1) * 0x10000;
    long stepY = (long)(y2 - y1) * 0x10000;
    long absX = (stepX < 0) ? -stepX : stepX;
    long absY = (stepY < 0) ? -stepY : stepY;
    if (absX < absY)
    {
        if (y2 < y1)
        {
            int t = x1; x1 = x2; x2 = t;
            t = y1; y1 = y2; y2 = t;
            stepX = -stepX;
        }
        int count = (y2 - y1) + 1;
        long step = stepX / count;
        if (y1 <= y2)
        {
            long fx = (long)x1 << 0x10;
            for (int y = y1; y <= y2; ++y)
            {
                img[y * w + (int)(fx >> 0x10)] = 1;
                fx += step;
            }
        }
    }
    else
    {
        if (x2 < x1)
        {
            int t = x1; x1 = x2; x2 = t;
            t = y1; y1 = y2; y2 = t;
            stepY = -stepY;
        }
        if (x1 <= x2)
        {
            long fy = (long)y1 << 0x10;
            long step = stepY / ((x2 - x1) + 1);
            for (int x = x1; x <= x2; ++x)
            {
                img[(int)(fy >> 0x10) * w + x] = 1;
                fy += step;
            }
        }
    }
}

void PickEdgePoint(int side, int w, int h, int* x, int* y)
{
    switch (side)
    {
    case 0: *x = rand() % w; *y = 0; break;
    case 1: *x = w - 1; *y = rand() % h; break;
    case 2: *x = rand() % w; *y = h - 1; break;
    default: *x = 0; *y = rand() % h; break;
    }
}

// FUN_10003c60: rotation/scale warp, noise, row shifts, shear, random lines.
// angleDeg = p8, scalePct = p9, noisePct = p10, shear = p11, lines = p12.
void Distort(BYTE* out, const BYTE* in, int w, int h, int angleDeg, int scalePct,
             int noisePct, int shear, int lines)
{
    int denom = noisePct;
    if (denom > 99)
        denom = 99;
    denom = 100 - denom;
    if (denom < 0)
        denom = 0;

    // The original computes these in extended FPU precision and stores float32;
    // keep the long double intermediates so the rounding matches.
    float angle = (float)((long double)angleDeg / 180.0L * (long double)3.141592025756836);
    float invScale = (float)(100.0L / (long double)scalePct);
    float sinI = (float)((long double)sinf(angle) * (long double)invScale);
    float cosI = (float)((long double)cosf(angle) * (long double)invScale);

    int w2 = w / 2;
    int h2 = h / 2;
    BYTE* dst = out;
    for (int y = -h2; y < -h2 + h; ++y)
    {
        for (int x = -w2; x < -w2 + w; ++x)
        {
            if ((denom >= 1) && ((rand() % denom) == 0))
            {
                *dst = 1;
            }
            else
            {
                float fx = (float)x;
                float fy = (float)y;
                long sx = (long)RoundLL((long double)(fx * cosI - fy * sinI) + w2);
                long sy = (long)RoundLL((long double)(fx * sinI + fy * cosI) + h2);
                if ((sx < 0) || (sy < 0) || (sx >= w) || (sy >= h))
                    *dst = 0;
                else
                    *dst = in[sy * w + sx];
            }
            ++dst;
        }
    }

    BYTE* rowPtr = out;
    for (int row = 0; row < h; ++row)
    {
        int shifts = 0;
        while (((rand() % 3) != 1) && (shifts < 2))
        {
            memmove(rowPtr + 1, rowPtr, w - 1);
            ++shifts;
        }
        rowPtr += w;
    }

    if (shear != 0)
    {
        long fixed = -((long)h * shear / 2);
        rowPtr = out;
        for (int row = 0; row < h; ++row)
        {
            int off = (int)(fixed >> 0x10);
            if (off < 0)
            {
                memmove(rowPtr, rowPtr - off, off + w);
                for (int i = 0; i < -off; ++i)
                    rowPtr[i + w + off] = ((denom < 1) || ((rand() % denom) != 0)) ? 0 : 1;
            }
            else if (off > 0)
            {
                memmove(rowPtr + off, rowPtr, w - off);
                for (int i = 0; i < off; ++i)
                    rowPtr[i] = ((denom < 1) || ((rand() % denom) != 0)) ? 0 : 1;
            }
            fixed += shear;
            rowPtr += w;
        }
    }

    for (int i = 0; i < lines; ++i)
    {
        int side1 = rand() % 4;
        int x1, y1, x2, y2;
        PickEdgePoint(side1, w, h, &x1, &y1);
        int side2;
        do
        {
            side2 = rand() % 4;
        } while (side2 == side1);
        PickEdgePoint(side2, w, h, &x2, &y2);
        DrawLine(out, w, x1, y1, x2, y2);
    }
}

// Render + distort into two byte-per-pixel buffers (the original's shared core of
// fnImageTransToMemW and fnImageTransToJpegW). Returns both buffers (caller frees).
bool RenderImage(const WCHAR* text, int w, int h, int n5, int n6, int n7, int n8, int n9,
                 int n10, int n11, BYTE** outDraw, BYTE** outDistorted, int* alignedWOut)
{
    srand((unsigned)(time(NULL) ^ GetTickCount() ^ (GetCurrentProcessId() << 16) ^ GetCurrentThreadId()));
    int alignedW = (w + 7) & ~7;
    size_t size = (size_t)alignedW * (size_t)h;
    BYTE* buf1 = (BYTE*)malloc(size != 0 ? size : 1);
    BYTE* buf2 = (BYTE*)malloc(size != 0 ? size : 1);
    if ((buf1 == NULL) || (buf2 == NULL))
    {
        free(buf1);
        free(buf2);
        return false;
    }
    memset(buf1, 0, size);
    memset(buf2, 0, size);
    int textW = 0;
    MeasureText(text, n5, n6, &textW);
    int textH = 33;   // FUN_10004120 returns the font height, 33
    DrawText((alignedW - textW) / 2, (h - textH) / 2, text, buf1, alignedW, alignedW, h, n5, n6);
    Distort(buf2, buf1, alignedW, h, n7, n8, n9, n10, n11);
    *outDraw = buf1;
    *outDistorted = buf2;
    *alignedWOut = alignedW;
    return true;
}

// ---- JPEG output through libjpeg (the original embeds its own encoder; the
// ---- output file is the second char* argument, param 1 is assigned to a
// ---- string and unused, exactly as FUN_1000cbf0 does) ----
jmp_buf g_jpegJmp;
void JpegErrorExit(j_common_ptr)
{
    longjmp(g_jpegJmp, 1);
}

bool WriteJpegGray(const char* path, const BYTE* gray, int w, int h, int quality)
{
    FILE* file = fopen(path, "wb");
    if (!file)
        return false;
    jpeg_compress_struct cinfo;
    jpeg_error_mgr jerr;
    cinfo.err = jpeg_std_error(&jerr);
    jerr.error_exit = JpegErrorExit;
    bool ok = true;
    if (setjmp(g_jpegJmp) != 0)
    {
        ok = false;
    }
    else
    {
        jpeg_CreateCompress(&cinfo, JPEG_LIB_VERSION, sizeof(cinfo));
        jpeg_stdio_dest(&cinfo, file);
        cinfo.image_width = (JDIMENSION)w;
        cinfo.image_height = (JDIMENSION)h;
        cinfo.input_components = 1;
        cinfo.in_color_space = JCS_GRAYSCALE;
        jpeg_set_defaults(&cinfo);
        jpeg_set_quality(&cinfo, quality, TRUE);
        jpeg_start_compress(&cinfo, TRUE);
        while (cinfo.next_scanline < cinfo.image_height)
        {
            JSAMPROW row = (JSAMPROW)(gray + (size_t)cinfo.next_scanline * w);
            jpeg_write_scanlines(&cinfo, &row, 1);
        }
        jpeg_finish_compress(&cinfo);
        jpeg_destroy_compress(&cinfo);
    }
    fclose(file);
    return ok;
}

} // namespace

// ---------------------------------------------------------------------------------------------
// Flat exports (mangled names pinned by ImageTrans.def).

int fnImageTransGetModuleVersion()
{
    return 1000;
}

int fnImageTransSetCodePage(unsigned long codePage)
{
    g_dwCodePage = codePage;
    return 0;
}

int fnImageTransToMemW(unsigned char* buffer, long cbBuffer, long width, long height,
                       wchar_t* text, long n5, long n6, long n7, long n8, long n9, long n10,
                       long n11)
{
    BYTE* buf1 = NULL;
    BYTE* buf2 = NULL;
    int alignedW = 0;
    if (!RenderImage(text, (int)width, (int)height, (int)n5, (int)n6, (int)n7, (int)n8,
                     (int)n9, (int)n10, (int)n11, &buf1, &buf2, &alignedW))
        return 0;
    // Pack the distorted pixels 1bpp LSB-first into the draw buffer (the original
    // ORs into it without clearing - kept).
    if (height > 0)
    {
        for (long y = 0; y < height; ++y)
        {
            for (long x = 0; x < alignedW; ++x)
            {
                long idx = y * alignedW + x;
                if (buf2[idx] != 0)
                    buf1[idx / 8] |= (BYTE)(1 << (x & 7));
            }
        }
    }
    uLongf destLen = (uLongf)cbBuffer;
    unsigned int rawLen = (unsigned int)((alignedW >> 3) * height);
    int zr = compress2(buffer + 8, &destLen, buf1, rawLen, 9);
    if (zr == 0)
    {
        *(unsigned short*)buffer = (unsigned short)destLen;
        *(short*)(buffer + 2) = (short)(((short)height + 1) * (short)alignedW);
        *(short*)(buffer + 4) = (short)alignedW;
        *(short*)(buffer + 6) = (short)height;
        free(buf1);
        free(buf2);
        return (int)destLen + 8;
    }
    free(buf1);
    free(buf2);
    return 0;
}

int fnImageTransToMem(unsigned char* buffer, long cbBuffer, long width, long height, char* text,
                      long n5, long n6, long n7, long n8, long n9, long n10, long n11)
{
    WCHAR wide[512];
    int len = MultiByteToWideChar(g_dwCodePage, 0, text, (int)strlen(text), wide, 512);
    if ((len < 0) || (len >= 512))
        len = 511;
    wide[len] = L'\0';
    return fnImageTransToMemW(buffer, cbBuffer, width, height, wide, n5, n6, n7, n8, n9, n10, n11);
}

int fnImageTransToJpegW(char* /*param1*/, char* path, long width, long height, long quality,
                        wchar_t* text, long n5, long n6, long n7, long n8, long n9, long n10,
                        long n11)
{
    BYTE* buf1 = NULL;
    BYTE* buf2 = NULL;
    int alignedW = 0;
    bool ok = RenderImage(text, (int)width, (int)height, (int)n5, (int)n6, (int)n7, (int)n8,
                          (int)n9, (int)n10, (int)n11, &buf1, &buf2, &alignedW);
    if (!ok)
        return 0;
    size_t pixels = (size_t)alignedW * (size_t)height;
    BYTE* rgb = (BYTE*)malloc(pixels * 3);
    if (rgb != NULL)
    {
        for (size_t i = 0; i < pixels; ++i)
        {
            BYTE v = (buf2[i] != 0) ? (BYTE)0xFF : (BYTE)0x00;
            rgb[i * 3 + 0] = v;
            rgb[i * 3 + 1] = v;
            rgb[i * 3 + 2] = v;
        }
        // The original's writer samples the third channel of each RGB triple for
        // its grayscale copy; the channels are equal here, so the gray plane is
        // the expanded buffer itself.
        ok = WriteJpegGray(path, rgb, alignedW, (int)height, (int)quality);
        free(rgb);
    }
    else
    {
        ok = false;
    }
    free(buf1);
    free(buf2);
    return ok ? 1 : 0;
}

int fnImageTransToJpeg(char* param1, char* path, long width, long height, long quality, char* text,
                       long n5, long n6, long n7, long n8, long n9, long n10, long n11)
{
    WCHAR wide[512];
    int len = MultiByteToWideChar(g_dwCodePage, 0, text, (int)strlen(text), wide, 512);
    if ((len < 0) || (len >= 512))
        len = 511;
    wide[len] = L'\0';
    return fnImageTransToJpegW(param1, path, width, height, quality, wide, n5, n6, n7, n8, n9,
                               n10, n11);
}

// ---------------------------------------------------------------------------------------------
// COM coclass ImageTransform ({AF924046-0BE7-4962-91C1-9C43FD2F1916},
// ProgID ImageTrans.ImageTransform). Minimal shell: class factory and an
// IUnknown/IDispatch object, registration matching the original's keys.

namespace
{

const CLSID CLSID_ImageTransform =
    {0xAF924046, 0x0BE7, 0x4962, {0x91, 0xC1, 0x9C, 0x43, 0xFD, 0x2F, 0x19, 0x16}};
const char* const CLSID_STRING = "{AF924046-0BE7-4962-91C1-9C43FD2F1916}";

long g_lObjects;
long g_lLockCount;

class CImageTransform : public IDispatch
{
public:
    CImageTransform() : m_ref(1) { InterlockedIncrement(&g_lObjects); }
    ~CImageTransform() { InterlockedDecrement(&g_lObjects); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv)
    {
        if ((riid == IID_IUnknown) || (riid == IID_IDispatch))
        {
            *ppv = static_cast<IDispatch*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = NULL;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() { return (ULONG)InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release()
    {
        ULONG ref = (ULONG)InterlockedDecrement(&m_ref);
        if (ref == 0)
            delete this;
        return ref;
    }
    HRESULT STDMETHODCALLTYPE GetTypeInfoCount(unsigned int* count)
    {
        *count = 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetTypeInfo(unsigned int, LCID, ITypeInfo**)
    {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID, OLECHAR**, unsigned int, LCID, DISPID*)
    {
        return DISP_E_UNKNOWNNAME;
    }
    HRESULT STDMETHODCALLTYPE Invoke(DISPID, REFIID, LCID, WORD, DISPPARAMS*, VARIANT*, EXCEPINFO*,
                                     unsigned int*)
    {
        return DISP_E_MEMBERNOTFOUND;
    }

private:
    long m_ref;
};

class CImageTransformFactory : public IClassFactory
{
public:
    CImageTransformFactory() : m_ref(1) { InterlockedIncrement(&g_lObjects); }
    ~CImageTransformFactory() { InterlockedDecrement(&g_lObjects); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv)
    {
        if ((riid == IID_IUnknown) || (riid == IID_IClassFactory))
        {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = NULL;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() { return (ULONG)InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release()
    {
        ULONG ref = (ULONG)InterlockedDecrement(&m_ref);
        if (ref == 0)
            delete this;
        return ref;
    }
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID riid, void** ppv)
    {
        *ppv = NULL;
        if (outer != NULL)
            return CLASS_E_NOAGGREGATION;
        CImageTransform* obj = new CImageTransform;
        if (obj == NULL)
            return E_OUTOFMEMORY;
        HRESULT hr = obj->QueryInterface(riid, ppv);
        obj->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock)
    {
        if (lock)
            InterlockedIncrement(&g_lLockCount);
        else
            InterlockedDecrement(&g_lLockCount);
        return S_OK;
    }

private:
    long m_ref;
};

bool SetRegString(HKEY root, const char* subKey, const char* valueName, const char* value)
{
    HKEY key = NULL;
    if (RegCreateKeyExA(root, subKey, 0, NULL, REG_OPTION_NON_VOLATILE, KEY_WRITE,
                        NULL, &key, NULL) != ERROR_SUCCESS)
        return false;
    LONG rc = RegSetValueExA(key, valueName, 0, REG_SZ, (const BYTE*)value,
                             (DWORD)strlen(value) + 1);
    RegCloseKey(key);
    return rc == ERROR_SUCCESS;
}

bool DeleteRegKey(HKEY root, const char* subKey)
{
    return RegDeleteKeyA(root, subKey) == ERROR_SUCCESS;
}

bool RegisterServerImpl(bool unregister)
{
    char modulePath[MAX_PATH] = {0};
    GetModuleFileNameA(g_hModule, modulePath, MAX_PATH);
    char clsidKey[128];
    _snprintf_s(clsidKey, sizeof(clsidKey), _TRUNCATE, "CLSID\\%s", CLSID_STRING);
    char sub[256];
    bool ok = true;
    if (!unregister)
    {
        ok = SetRegString(HKEY_CLASSES_ROOT, clsidKey, NULL, "CImageTransform Object") && ok;
        _snprintf_s(sub, sizeof(sub), _TRUNCATE, "%s\\InprocServer32", clsidKey);
        ok = SetRegString(HKEY_CLASSES_ROOT, sub, NULL, modulePath) && ok;
        ok = SetRegString(HKEY_CLASSES_ROOT, sub, "ThreadingModel", "Apartment") && ok;
        _snprintf_s(sub, sizeof(sub), _TRUNCATE, "%s\\ProgID", clsidKey);
        ok = SetRegString(HKEY_CLASSES_ROOT, sub, NULL, "ImageTrans.ImageTransform") && ok;
        _snprintf_s(sub, sizeof(sub), _TRUNCATE, "%s\\VersionIndependentProgID", clsidKey);
        ok = SetRegString(HKEY_CLASSES_ROOT, sub, NULL, "ImageTrans.ImageTransform") && ok;
        ok = SetRegString(HKEY_CLASSES_ROOT, "ImageTrans.ImageTransform", NULL,
                          "CImageTransform Object") && ok;
        ok = SetRegString(HKEY_CLASSES_ROOT, "ImageTrans.ImageTransform\\CLSID", NULL,
                          CLSID_STRING) && ok;
        ok = SetRegString(HKEY_CLASSES_ROOT, "ImageTrans.ImageTransform.1", NULL,
                          "CImageTransform Object") && ok;
        ok = SetRegString(HKEY_CLASSES_ROOT, "ImageTrans.ImageTransform.1\\CLSID", NULL,
                          CLSID_STRING) && ok;
    }
    else
    {
        _snprintf_s(sub, sizeof(sub), _TRUNCATE, "%s\\VersionIndependentProgID", clsidKey);
        ok = DeleteRegKey(HKEY_CLASSES_ROOT, sub) && ok;
        _snprintf_s(sub, sizeof(sub), _TRUNCATE, "%s\\ProgID", clsidKey);
        ok = DeleteRegKey(HKEY_CLASSES_ROOT, sub) && ok;
        _snprintf_s(sub, sizeof(sub), _TRUNCATE, "%s\\InprocServer32", clsidKey);
        ok = DeleteRegKey(HKEY_CLASSES_ROOT, sub) && ok;
        ok = DeleteRegKey(HKEY_CLASSES_ROOT, clsidKey) && ok;
        ok = DeleteRegKey(HKEY_CLASSES_ROOT, "ImageTrans.ImageTransform\\CLSID") && ok;
        ok = DeleteRegKey(HKEY_CLASSES_ROOT, "ImageTrans.ImageTransform") && ok;
        ok = DeleteRegKey(HKEY_CLASSES_ROOT, "ImageTrans.ImageTransform.1\\CLSID") && ok;
        ok = DeleteRegKey(HKEY_CLASSES_ROOT, "ImageTrans.ImageTransform.1") && ok;
    }
    return ok;
}

} // namespace

// DllCanUnloadNow / DllGetClassObject keep the objbase.h STDAPI declarations
// (C linkage); the register functions are declared extern "C" here.
STDAPI DllCanUnloadNow(void)
{
    return ((g_lObjects == 0) && (g_lLockCount == 0)) ? S_OK : S_FALSE;
}

STDAPI DllGetClassObject(const CLSID& rclsid, const IID& riid, void** ppv)
{
    *ppv = NULL;
    if (rclsid != CLSID_ImageTransform)
        return CLASS_E_CLASSNOTAVAILABLE;
    CImageTransformFactory* factory = new CImageTransformFactory;
    if (factory == NULL)
        return E_OUTOFMEMORY;
    HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}

extern "C" {

HRESULT __stdcall DllRegisterServer()
{
    return RegisterServerImpl(false) ? S_OK : E_FAIL;
}

HRESULT __stdcall DllUnregisterServer()
{
    return RegisterServerImpl(true) ? S_OK : E_FAIL;
}

} // extern "C"

extern "C" BOOL WINAPI DllMain(HINSTANCE hInstance, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_hModule = hInstance;
        DisableThreadLibraryCalls(hInstance);
    }
    return TRUE;
}
