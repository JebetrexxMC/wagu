// 5.02.87: the ImGui renderer for GTA III 1.8 (War Drum RenderWare, libR1.so). Included by src/vc/vc_gui.inc inside
// namespace G3 (MP_G3 builds only).
//
// Why ImGui never showed on the War Drum Vice City / GTA III engine (4.13.54 - 4.13.56, 5.02.86):
// the shared renderer (imgui/backends/imgui_impl_renderware.cpp) fills RwIm2DVertex as the 28-byte D3D9 layout
// { x, y, z, rhw, color, u, v }. The vertex libR1.so's RwIm2DRenderIndexedPrimitive reads is RwOpenGLVertex,
// 36 bytes. Its layout, read from CSprite2d::SetVertices(CRect const&, CRGBA const& x4, unsigned int) in the real
// libR1.so of GTA III 1.8 (0x26a7cc), which fills CSprite2d::maVertices with a stride of 0x24:
//     +0x00 x   +0x04 y   +0x08 z (RwIm2DGetNearScreenZ)   +0x0C r, g, b, a (bytes)
//     +0x10 u   +0x14 v   +0x18 0.0f   +0x1C 1.0f   +0x20 rhw (CSprite2d::RecipNearClip)
// So every ImGui vertex landed in the wrong place: nothing (or garbage off screen) was drawn. This renderer writes
// that layout, passes 16-bit indices (the symbol is ...P14RwOpenGLVertexiPti), and clips on the CPU (exact
// Sutherland-Hodgman against each ImGui clip rectangle) because GTA III has no CWidget::SetScissor.
//
// It also draws the native top bar icons when the ImGui font texture can't be made (G3DrawList + G3RwDrawList).
#include <vector>

struct G3Vtx { float x, y, z; uint8_t r, g, b, a; float u, v; float k0, k1; float rhw; };
static_assert(sizeof(G3Vtx) == 36, "GTA III RwOpenGLVertex is 36 bytes");

enum { G3RS_TEXTURERASTER = 1, G3RS_TEXTUREADDRESS = 2, G3RS_ZTESTENABLE = 6, G3RS_ZWRITEENABLE = 8, G3RS_TEXTUREFILTER = 9,
       G3RS_SRCBLEND = 10, G3RS_DESTBLEND = 11, G3RS_VERTEXALPHAENABLE = 12, G3RS_FOGENABLE = 14, G3RS_CULLMODE = 20 };
enum { G3PRIM_TRILIST = 3 };

static int   (*G3RwIndexed)(int, G3Vtx*, int, uint16_t*, int) = nullptr;
static int   (*G3RwState)(int, void*) = nullptr;
static float (*G3RwNearZ)() = nullptr;
static float* G3RwRecipNear = nullptr;
static void* (*G3RasterLock)(void*, unsigned char, int) = nullptr;
static void* (*G3RasterUnlock)(void*) = nullptr;
static bool  s_bG3RwTried = false, s_bG3RwOk = false;
static void* s_pG3FontRaster = nullptr;

static bool G3RwInit()
{
    if(s_bG3RwTried) return s_bG3RwOk;
    s_bG3RwTried = true;
    *(void**)&G3RwIndexed   = (void*)aml->GetSym(s_hGame, "_Z28RwIm2DRenderIndexedPrimitive15RwPrimitiveTypeP14RwOpenGLVertexiPti");
    *(void**)&G3RwState     = (void*)aml->GetSym(s_hGame, "_Z16RwRenderStateSet13RwRenderStatePv");
    *(void**)&G3RwNearZ     = (void*)aml->GetSym(s_hGame, "_Z20RwIm2DGetNearScreenZv");
    G3RwRecipNear           = (float*)aml->GetSym(s_hGame, "_ZN9CSprite2d13RecipNearClipE");
    *(void**)&G3RasterLock  = (void*)aml->GetSym(s_hGame, "_Z12RwRasterLockP8RwRasterhi");
    *(void**)&G3RasterUnlock= (void*)aml->GetSym(s_hGame, "_Z14RwRasterUnlockP8RwRaster");
    s_bG3RwOk = G3RwIndexed && G3RwState;
    logger->Info(MP_LN ": RenderWare 2D renderer %s (indexed %s, state %s, near z %s, recip near %s)", s_bG3RwOk ? "on" : "OFF",
                 G3RwIndexed ? "yes" : "no", G3RwState ? "yes" : "no", G3RwNearZ ? "yes" : "no", G3RwRecipNear ? "yes" : "no");
    return s_bG3RwOk;
}

// the ImGui font atlas as a GTA III raster: RwImage -> RwImageFindRasterFormat -> RwRasterSetFromImage (the game
// converts RGBA into its own raster format), RwRasterLock + copy as the fallback
static void* G3MakeRaster(const unsigned char* rgba, int w, int h)
{
    if(RwImageCreate && RwImageAllocatePixels && RwImageDestroy && RwImageFindRasterFormat && RwRasterCreate && RwRasterSetFromImage)
    {
        RwImage* img = RwImageCreate(w, h, 32);
        if(img) RwImageAllocatePixels(img);
        if(img && img->cpPixels && img->stride >= w * 4)
        {
            for(int y = 0; y < h; ++y) memcpy(img->cpPixels + (size_t)y * img->stride, rgba + (size_t)y * w * 4, (size_t)w * 4);
            int rw = 0, rh = 0, rd = 0, rf = 0;
            RwImageFindRasterFormat(img, 4 /* rwRASTERTYPETEXTURE */, &rw, &rh, &rd, &rf);
            void* ras = (rw == w && rh == h) ? RwRasterCreate(rw, rh, rd, rf) : nullptr;
            if(ras) ras = RwRasterSetFromImage(ras, img);
            RwImageDestroy(img);
            if(ras) return ras;
            logger->Info(MP_LN ": RwImage raster %dx%d failed (format %dx%d) - trying RwRasterLock", w, h, rw, rh);
        }
        else if(img) RwImageDestroy(img);
    }
    if(RwRasterCreate && G3RasterLock && G3RasterUnlock)
    {
        void* r = RwRasterCreate(w, h, 32, 4);
        if(!r) return nullptr;
        unsigned char* dst = (unsigned char*)G3RasterLock(r, 0, 1);
        if(!dst) return nullptr;
        memcpy(dst, rgba, (size_t)w * h * 4);
        G3RasterUnlock(r);
        return r;
    }
    return nullptr;
}
static bool G3RwFontTexture()
{
    if(!G3RwInit()) return false;
    ImGuiIO& io = ImGui::GetIO();
    unsigned char* px = nullptr; int w = 0, h = 0, bpp = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h, &bpp);
    if(!px || w <= 0 || h <= 0) return false;
    s_pG3FontRaster = G3MakeRaster(px, w, h);
    if(!s_pG3FontRaster) { logger->Error(MP_LN ": ImGui font raster %dx%d failed", w, h); return false; }
    io.Fonts->TexID = (ImTextureID)s_pG3FontRaster;
    logger->Info(MP_LN ": ImGui font raster %dx%d", w, h);
    return true;
}

static void G3RwStates(void* raster)
{
    G3RwState(G3RS_ZTESTENABLE, (void*)0);
    G3RwState(G3RS_ZWRITEENABLE, (void*)0);
    G3RwState(G3RS_VERTEXALPHAENABLE, (void*)1);
    G3RwState(G3RS_SRCBLEND, (void*)5);    // SRCALPHA
    G3RwState(G3RS_DESTBLEND, (void*)6);   // INVSRCALPHA
    G3RwState(G3RS_FOGENABLE, (void*)0);
    G3RwState(G3RS_CULLMODE, (void*)1);    // none
    G3RwState(G3RS_TEXTUREFILTER, (void*)2);   // linear
    G3RwState(G3RS_TEXTUREADDRESS, (void*)3);  // clamp
    G3RwState(G3RS_TEXTURERASTER, raster);
}

// ---- CPU clipping -----------------------------------------------------------------------------------------------
struct G3CV { float x, y, u, v, r, g, b, a; };
static inline G3CV G3Lerp(const G3CV& p, const G3CV& q, float t)
{
    return { p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t, p.u + (q.u - p.u) * t, p.v + (q.v - p.v) * t,
             p.r + (q.r - p.r) * t, p.g + (q.g - p.g) * t, p.b + (q.b - p.b) * t, p.a + (q.a - p.a) * t };
}
// clips polygon `in` (n points) against one edge; side: 0 x>=v, 1 x<=v, 2 y>=v, 3 y<=v
static int G3ClipEdge(const G3CV* in, int n, G3CV* out, int side, float val)
{
    int m = 0;
    for(int i = 0; i < n; ++i)
    {
        const G3CV& p = in[i]; const G3CV& q = in[(i + 1) % n];
        const float dp = side == 0 ? p.x - val : side == 1 ? val - p.x : side == 2 ? p.y - val : val - p.y;
        const float dq = side == 0 ? q.x - val : side == 1 ? val - q.x : side == 2 ? q.y - val : val - q.y;
        if(dp >= 0) out[m++] = p;
        if((dp >= 0) != (dq >= 0)) out[m++] = G3Lerp(p, q, dp / (dp - dq));
    }
    return m;
}

static std::vector<G3Vtx>    s_G3Vb;     // this draw list's vertices (game layout)
static std::vector<uint16_t> s_G3Ib;     // this command's indices (visible / clipped)
static std::vector<G3Vtx>    s_G3Cv;     // clipped vertices of this command (appended after the list's vertices)

static inline void G3SetVtx(G3Vtx& o, float x, float y, uint32_t col, float u, float v, float z, float rhw)
{
    o.x = x; o.y = y; o.z = z;
    o.r = (uint8_t)(col); o.g = (uint8_t)(col >> 8); o.b = (uint8_t)(col >> 16); o.a = (uint8_t)(col >> 24);   // ImU32 = ABGR
    o.u = u; o.v = v; o.k0 = 0.0f; o.k1 = 1.0f; o.rhw = rhw;
}
static inline G3CV G3ToCV(const G3Vtx& v) { return { v.x, v.y, v.u, v.v, (float)v.r, (float)v.g, (float)v.b, (float)v.a }; }

// draws triangles (indices into `vb`) in batches of up to 1023 triangles, every batch re-based to its own range
static void G3DrawTris(G3Vtx* vb, int nVtx, const uint16_t* idx, int nIdx)
{
    static std::vector<uint16_t> tmp;
    const int kBatch = 3 * 1023;
    for(int at = 0; at < nIdx; at += kBatch)
    {
        int n = nIdx - at; if(n > kBatch) n = kBatch; n -= n % 3;
        if(n <= 0) break;
        unsigned lo = 0xFFFF, hi = 0;
        for(int i = 0; i < n; ++i) { const unsigned v = idx[at + i]; if(v < lo) lo = v; if(v > hi) hi = v; }
        if(hi >= (unsigned)nVtx) continue;
        tmp.resize(n);
        for(int i = 0; i < n; ++i) tmp[i] = (uint16_t)(idx[at + i] - lo);
        G3RwIndexed(G3PRIM_TRILIST, vb + lo, (int)(hi - lo + 1), tmp.data(), n);
    }
}

// one ImDrawList with one texture per command, clipped to each command's ClipRect (screen pixels)
static void G3RenderList(const ImDrawList* dl, float sw, float sh)
{
    const float z = G3RwNearZ ? G3RwNearZ() : 0.0f, rhw = G3RwRecipNear && *G3RwRecipNear > 0 ? *G3RwRecipNear : 1.0f;
    const int nv = dl->VtxBuffer.Size;
    if(nv <= 0) return;
    s_G3Vb.resize(nv);
    for(int i = 0; i < nv; ++i)
    {
        const ImDrawVert& s = dl->VtxBuffer.Data[i];
        G3SetVtx(s_G3Vb[i], s.pos.x, s.pos.y, s.col, s.uv.x, s.uv.y, z, rhw);
    }
    for(int ci = 0; ci < dl->CmdBuffer.Size; ++ci)
    {
        const ImDrawCmd& c = dl->CmdBuffer.Data[ci];
        if(c.UserCallback) { if(c.UserCallback != ImDrawCallback_ResetRenderState) c.UserCallback(dl, &c); continue; }
        if(!c.ElemCount) continue;
        const float cl = ImMax(c.ClipRect.x, 0.0f), ct = ImMax(c.ClipRect.y, 0.0f), cr = ImMin(c.ClipRect.z, sw), cb = ImMin(c.ClipRect.w, sh);
        if(cr <= cl || cb <= ct) continue;
        const ImDrawIdx* idx = dl->IdxBuffer.Data + c.IdxOffset;
        const unsigned base = c.VtxOffset;
        s_G3Ib.clear(); s_G3Cv.clear();
        for(unsigned i = 0; i + 2 < c.ElemCount; i += 3)
        {
            const unsigned a = base + idx[i], b = base + idx[i + 1], d = base + idx[i + 2];
            if(a >= (unsigned)nv || b >= (unsigned)nv || d >= (unsigned)nv) continue;
            const G3Vtx &A = s_G3Vb[a], &B = s_G3Vb[b], &D = s_G3Vb[d];
            const float x0 = ImMin(A.x, ImMin(B.x, D.x)), x1 = ImMax(A.x, ImMax(B.x, D.x));
            const float y0 = ImMin(A.y, ImMin(B.y, D.y)), y1 = ImMax(A.y, ImMax(B.y, D.y));
            if(x1 <= cl || x0 >= cr || y1 <= ct || y0 >= cb) continue;          // fully outside
            if(x0 >= cl && x1 <= cr && y0 >= ct && y1 <= cb)
            {   // fully inside
                s_G3Ib.push_back((uint16_t)a); s_G3Ib.push_back((uint16_t)b); s_G3Ib.push_back((uint16_t)d);
                continue;
            }
            G3CV p0[9] = { G3ToCV(A), G3ToCV(B), G3ToCV(D) }, p1[9];
            int n = 3;
            n = G3ClipEdge(p0, n, p1, 0, cl); if(n < 3) continue;
            n = G3ClipEdge(p1, n, p0, 1, cr); if(n < 3) continue;
            n = G3ClipEdge(p0, n, p1, 2, ct); if(n < 3) continue;
            n = G3ClipEdge(p1, n, p0, 3, cb); if(n < 3) continue;
            const size_t first = s_G3Cv.size();
            for(int k = 0; k < n; ++k)
            {
                G3Vtx o; const G3CV& q = p0[k];
                const uint32_t col = (uint32_t)(q.r + 0.5f) | ((uint32_t)(q.g + 0.5f) << 8) | ((uint32_t)(q.b + 0.5f) << 16) | ((uint32_t)(q.a + 0.5f) << 24);
                G3SetVtx(o, q.x, q.y, col, q.u, q.v, z, rhw);
                s_G3Cv.push_back(o);
            }
            for(int k = 1; k + 1 < n; ++k)
            {   // fan; the clipped vertices are put after the list's own ones below
                s_G3Ib.push_back((uint16_t)(0x8000 | (first)));
                s_G3Ib.push_back((uint16_t)(0x8000 | (first + k)));
                s_G3Ib.push_back((uint16_t)(0x8000 | (first + k + 1)));
            }
        }
        if(s_G3Ib.empty()) continue;
        G3RwStates((void*)c.GetTexID());
        if(s_G3Cv.empty()) G3DrawTris(s_G3Vb.data(), nv, s_G3Ib.data(), (int)s_G3Ib.size());
        else
        {   // keep the list's vertices that are used + the clipped ones in one small buffer
            static std::vector<G3Vtx> vb; static std::vector<uint16_t> ib; static std::vector<int> remap;
            vb.clear(); ib.clear(); remap.assign(nv, -1);
            for(uint16_t r : s_G3Ib)
            {
                int at;
                if(r & 0x8000) { const unsigned k = r & 0x7FFF; at = (int)vb.size(); vb.push_back(s_G3Cv[k]); }
                else { if(remap[r] < 0) { remap[r] = (int)vb.size(); vb.push_back(s_G3Vb[r]); } at = remap[r]; }
                if(vb.size() >= 0xFFFF) break;
                ib.push_back((uint16_t)at);
            }
            ib.resize(ib.size() - ib.size() % 3);
            G3DrawTris(vb.data(), (int)vb.size(), ib.data(), (int)ib.size());
        }
    }
    G3RwState(G3RS_TEXTURERASTER, nullptr);
}

static void G3RwRenderDrawData(ImDrawData* dd)
{
    if(!dd || !s_bG3RwOk) return;
    const float sw = dd->DisplaySize.x, sh = dd->DisplaySize.y;
    for(int n = 0; n < dd->CmdListsCount; ++n) G3RenderList(dd->CmdLists[n], sw, sh);
}

// ---- a standalone ImDrawList for the native bar's icons (no ImGui context needed) --------------------------------
static ImDrawListSharedData* s_pG3DlShared = nullptr;
static ImDrawList*           s_pG3Dl = nullptr;
static ImDrawList* G3DrawListBegin(float sw, float sh)
{
    if(!G3RwInit()) return nullptr;
    if(!s_pG3Dl)
    {
        s_pG3DlShared = new ImDrawListSharedData();
        s_pG3DlShared->SetCircleTessellationMaxError(0.30f);
        s_pG3DlShared->InitialFlags = ImDrawListFlags_AntiAliasedFill;
        s_pG3Dl = new ImDrawList(s_pG3DlShared);
    }
    s_pG3DlShared->ClipRectFullscreen = ImVec4(0, 0, sw, sh);
    s_pG3DlShared->TexUvWhitePixel = ImVec2(0, 0);
    s_pG3Dl->_ResetForNewFrame();
    s_pG3Dl->PushClipRectFullScreen();
    return s_pG3Dl;
}
static void G3DrawListEnd(float sw, float sh)
{
    if(!s_pG3Dl) return;
    s_pG3Dl->PopClipRect();
    G3RenderList(s_pG3Dl, sw, sh);   // texture id 0 = untextured (vertex colours only)
}

// ---- shared with g3_ui.inc (included after vc_gui.inc) -----------------------------------------------------------
static bool s_bG3TouchHooked = false;            // g3_ui.inc hooks AND_TouchEvent once for the native bar and ImGui
static void (*FontDrawFonts)() = nullptr;        // CFont::DrawFonts: the game buffers CFont text and draws it here
static void G3PageMonet(void* openPtr);          // the ML icon: MonetLoader status + the AML mods of GTA III
static void G3LoadBarPos();                      // files/TYFMC/MP/g3_bar.txt: where the bar was dragged to
static void G3SaveBarPos();
