#include <strings.h>
#include <ctype.h>
#include <dirent.h>
#include <mutex>
#include <thread>
#include <atomic>
#include <string>
#include <vector>
// In-game HUD for MP, drawn with Dear ImGui through the RenderWare backend.
#include <mod/amlmod.h>
#include <mod/logger.h>
#include <math.h>
#include <string.h>
#include <vector>
#include "hud.h"
#include "ui_common.h"
#include "floatmenu.h"
#include "vkeyboard.h"
#include "../mp.h"
#include "airicons.h"   // 5.00.04
#include "../net/server.h"
#include "../net/online.h"   // 5.02.99: the lobby region in the status line
#include "../../imgui/rw_glue.h"
#include "../../imgui/arial.h"
#include "../../imgui/fredoka.h"   // 3.55: the MP system font (GTA SA-like rounded labels)
#include "../../imgui/neonfonts.h" // 4.13.22: the neon main menu fonts (blackletter + wide caps)

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG   // 4.03: icon_N.jpg server backgrounds (512x256)
#define STBI_NO_STDIO_FAILURE_STRINGS
#include "../../imgui/stb_image.h"
#include "../../imgui/imgui_internal.h"   // 3.60: GImGui->ActiveIdIsJustActivated (global click sound)
#include "../audio/sound.h"
#include <unistd.h>
#include <signal.h>
#include <pthread.h>
#include <setjmp.h>
#include <dlfcn.h>
#include <stdarg.h>
#include <ucontext.h>
#include "emoji.h"
#include "gifs.h"
#include "i18n.h"

// ---- timings for the connected logo -------------------------------------------------
#define LOGO_TOTAL_MS     7000   // logo is gone at 7 s
#define LOGO_TICK_MS      50     // 1 tick = 50 ms (20 ticks per second)
#define LOGO_FADE_TICKS   20     // fade-off lasts 20 ticks (1 s): 6.0 s -> 7.0 s

void ImGui_ImplRenderWare_RenderDrawData(ImDrawData* draw_data);
bool ImGui_ImplRenderWare_Init();
void ImGui_ImplRenderWare_NewFrame();
void ImGui_ImplRenderWare_DestroyFontTexture();   // 3.52

static ImFont*   s_pFont = nullptr;
static ImFont*   s_pPricedown = nullptr;   // 3.00
static ImFont*   s_pGothic = nullptr; static ImFont* s_pCaps = nullptr;   // 4.13.22
static char      s_szPricedown[512] = "";
static RwRaster* s_pLogo = nullptr;
static ImVec2    s_LogoSize(0, 0);
static ImVec2    s_LogoUV(1, 1);
static bool      s_bLogoTried = false;
static bool      s_bInit = false;
static float     s_fScale = 1.0f;

// 3.34: Settings > Display > Font / effect / font scale / UI scale
static ImFont* s_pFonts[UI_FONT_COUNT] = {};
static int     s_nFont = 0, s_nFontFx = 1;
static float   s_fUiScale = 1.0f, s_fFontScale = 1.0f;
static const char* const kFontNames[UI_FONT_COUNT] = { "MP (GTA style)", "Pricedown (GTA)", "Roboto", "Roboto Condensed", "Noto Serif",
                                                       "Mono", "Coming Soon", "Dancing Script", "Carrois Gothic", "Arial (old MP font)" };
const char* UI::FontName(int i) { return i >= 0 && i < UI_FONT_COUNT ? kFontNames[i] : "?"; }
bool UI::FontAvailable(int i) { return i == 0 || (i > 0 && i < UI_FONT_COUNT && s_pFonts[i]); }
void UI::SetLook(int font, int effect, float fontScale, float uiScale)
{
    s_nFont = font >= 0 && font < UI_FONT_COUNT ? font : 0; s_nFontFx = effect < 0 ? 0 : (effect > 3 ? 3 : effect);
    s_fFontScale = fontScale < 0.6f ? 0.6f : (fontScale > 1.6f ? 1.6f : fontScale);
    s_fUiScale = uiScale < 0.6f ? 0.6f : (uiScale > 1.5f ? 1.5f : uiScale);
    if(s_bInit) { ImGuiIO& io = ImGui::GetIO(); io.FontDefault = UI::Font(); io.FontGlobalScale = s_fFontScale; }
}
float   UI::S(float px) { return px * s_fScale * s_fUiScale; }
void    UI::SetBaseScale(float s) { if(!s_bInit && s > 0.1f) s_fScale = s; }   // 4.13.54
ImFont* UI::Font()      { ImFont* f = s_nFont && s_pFonts[s_nFont] ? s_pFonts[s_nFont] : s_pFont; return f ? f : ImGui::GetFont(); }
ImFont* UI::PricedownFont() { return s_pPricedown; }
ImFont* UI::GothicFont() { return s_pGothic ? s_pGothic : s_pFont; }   // 4.13.22
ImFont* UI::CapsFont() { return s_pCaps ? s_pCaps : s_pFont; }         // 4.13.22
const char* UI::PricedownPath() { return s_szPricedown; }

// 3.00: Pricedown for the score bar. MP doesn't ship the font (its free licence doesn't cover games /
// apps); it uses a pricedown .ttf already on the phone: the MP folder first, then other mods' folders
// (SA-MP style HUD mods often bring one). TrueType only - a CFF .otf ("OTTO") can't be read by ImGui.
static bool IsPricedownName(const char* n)
{
    size_t l = strlen(n);
    if(l < 5 || strcasecmp(n + l - 4, ".ttf") != 0) return false;
    char low[256]; size_t i = 0; for(; n[i] && i < sizeof(low) - 1; ++i) low[i] = (char)tolower((unsigned char)n[i]); low[i] = 0;
    return strstr(low, "pricedow") != nullptr;
}
static bool FindPricedownIn(const char* dir, int depth, char* out, size_t cap)
{
    if(!dir || !*dir) return false;
    DIR* d = opendir(dir);
    if(!d) return false;
    char sub[16][512]; int nsub = 0; bool found = false;
    while(dirent* e = readdir(d))
    {
        if(e->d_name[0] == '.') continue;
        if(IsPricedownName(e->d_name)) { snprintf(out, cap, "%s/%s", dir, e->d_name); found = true; break; }
        if(depth > 0 && nsub < 16 && e->d_type == DT_DIR) snprintf(sub[nsub++], 512, "%s/%s", dir, e->d_name);
    }
    closedir(d);
    for(int i = 0; !found && i < nsub; ++i) found = FindPricedownIn(sub[i], depth - 1, out, cap);
    return found;
}
static ImFont* LoadPricedown(ImFontAtlas* atlas, float size)
{
    char path[512] = "";
    char dirs[6][512]; int n = 0;
    snprintf(dirs[n++], 512, "%s", MP::DataDir());
    if(aml)
    {
        snprintf(dirs[n++], 512, "%s/mods", aml->GetAndroidDataRootPath());
        snprintf(dirs[n++], 512, "%s", aml->GetAndroidDataPath());
        snprintf(dirs[n++], 512, "%s/files", aml->GetAndroidDataRootPath());
    }
    for(int i = 0; i < n && !path[0]; ++i) FindPricedownIn(dirs[i], i == 0 ? 0 : 2, path, sizeof(path));
    if(!path[0]) { logger->Info("3.00: no pricedown .ttf found (put pricedown.ttf in the MP folder) - score bar uses the game font / Arial"); return nullptr; }
    FILE* f = fopen(path, "rb");
    if(!f) return nullptr;
    fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
    if(len < 1024 || len > 8 * 1024 * 1024) { fclose(f); return nullptr; }
    unsigned char* buf = (unsigned char*)IM_ALLOC((size_t)len);
    bool ok = fread(buf, 1, (size_t)len, f) == (size_t)len; fclose(f);
    // TrueType outlines only: 00 01 00 00 or 'true' (a CFF 'OTTO' font would fail the atlas build)
    if(!ok || !((buf[0] == 0 && buf[1] == 1 && buf[2] == 0 && buf[3] == 0) || !memcmp(buf, "true", 4)))
    { logger->Info("3.00: %s is not a TrueType font - skipped", path); IM_FREE(buf); return nullptr; }
    static const ImWchar ranges[] = { 0x0020, 0x007E, 0 };
    ImFontConfig fc; fc.FontDataOwnedByAtlas = true; fc.OversampleH = 2; fc.OversampleV = 2;
    ImFont* font = atlas->AddFontFromMemoryTTF(buf, (int)len, size, &fc, ranges);
    if(font) { snprintf(s_szPricedown, sizeof(s_szPricedown), "%s", path); logger->Info("3.00: Pricedown loaded from %s", path); }
    return font;
}

void UI::OutlinedText(ImDrawList* dl, float size, ImVec2 p, ImU32 col, const char* text, float alphaMul)
{
    ImFont* f = Font();
    size *= s_fFontScale;
    ImU32 black = IM_COL32(0, 0, 0, (int)(255 * alphaMul));
    // 3.34 effects: 0 none, 1 outline, 2 bold outline, 3 drop shadow
    if(s_nFontFx == 3) { float o = fmaxf(1.0f, size * 0.07f); dl->AddText(f, size, ImVec2(p.x + o, p.y + o), black, text); }
    else if(s_nFontFx >= 1)
    {
        const float o = fmaxf(1.0f, size * (s_nFontFx == 2 ? 0.10f : 0.06f));
        dl->AddText(f, size, ImVec2(p.x - o, p.y), black, text);
        dl->AddText(f, size, ImVec2(p.x + o, p.y), black, text);
        dl->AddText(f, size, ImVec2(p.x, p.y - o), black, text);
        dl->AddText(f, size, ImVec2(p.x, p.y + o), black, text);
        if(s_nFontFx == 2)
        {
            dl->AddText(f, size, ImVec2(p.x - o, p.y - o), black, text); dl->AddText(f, size, ImVec2(p.x + o, p.y + o), black, text);
            dl->AddText(f, size, ImVec2(p.x + o, p.y - o), black, text); dl->AddText(f, size, ImVec2(p.x - o, p.y + o), black, text);
        }
    }
    dl->AddText(f, size, p, col, text);
}
// 3.34: the phone's own fonts (Android /system/fonts) for the font list; missing ones stay Arial
static ImFont* LoadSystemFont(ImFontAtlas* atlas, const char* const* names, float size)
{
    for(int i = 0; names[i]; ++i)
    {
        char path[256]; snprintf(path, sizeof(path), "/system/fonts/%s", names[i]);
        FILE* f = fopen(path, "rb"); if(!f) continue;
        fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
        if(len < 1024 || len > 12 * 1024 * 1024) { fclose(f); continue; }
        unsigned char* buf = (unsigned char*)IM_ALLOC((size_t)len);
        bool ok = fread(buf, 1, (size_t)len, f) == (size_t)len; fclose(f);
        if(!ok || !((buf[0] == 0 && buf[1] == 1 && buf[2] == 0 && buf[3] == 0) || !memcmp(buf, "true", 4))) { IM_FREE(buf); continue; }
        static const ImWchar ranges[] = { 0x0020, 0x00FF, 0 };
        ImFontConfig fc; fc.FontDataOwnedByAtlas = true; fc.OversampleH = 1; fc.OversampleV = 1;
        ImFont* font = atlas->AddFontFromMemoryTTF(buf, (int)len, size, &fc, ranges);
        if(font) { logger->Info("3.34: font %s", path); return font; }
    }
    return nullptr;
}

// 5.02.31: symbols in chat / welcome messages / names (✓ ✔ ✗ ★ ♥ ❤ ☠ ▄ █ ≈ √ π ∞ ≤ ≥ ± ÷ × € £ ¢ ¥ • → ♪ ...):
// Greek, currency, letterlike, arrows, math, box drawing / blocks, shapes, misc symbols, dingbats. Fredoka / Arial
// draw the ones they have; the phone's symbol fonts are merged under them for the rest (first font wins).
static const ImWchar kSymbolRanges[] = { 0x0370, 0x03FF, 0x2010, 0x205E, 0x20A0, 0x20BF, 0x2100, 0x215F, 0x2190, 0x21FF, 0x2200, 0x22FF,
                                         0x2300, 0x23FF, 0x2460, 0x24FF, 0x2500, 0x259F, 0x25A0, 0x25FF, 0x2600, 0x26FF, 0x2700, 0x27BF, 0 };
static void MergeSymbolFonts(ImFontAtlas* atlas, float size)
{
    static const char* const k[] = { "NotoSansSymbols-Regular-Subsetted.ttf", "NotoSansSymbols-Regular-Subsetted2.ttf", "NotoSansSymbols-Regular.ttf",
                                     "DejaVuSans.ttf", "DroidSansFallback.ttf", "DroidSansFallbackFull.ttf", nullptr };
    int merged = 0;
    for(int i = 0; k[i] && merged < 3; ++i)
    {
        char path[256]; snprintf(path, sizeof(path), "/system/fonts/%s", k[i]);
        FILE* f = fopen(path, "rb"); if(!f) continue;
        fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
        if(len < 1024 || len > 16 * 1024 * 1024) { fclose(f); continue; }
        unsigned char* buf = (unsigned char*)IM_ALLOC((size_t)len);
        bool ok = fread(buf, 1, (size_t)len, f) == (size_t)len; fclose(f);
        if(!ok || !((buf[0] == 0 && buf[1] == 1 && buf[2] == 0 && buf[3] == 0) || !memcmp(buf, "true", 4) || !memcmp(buf, "OTTO", 4))) { IM_FREE(buf); continue; }
        ImFontConfig fc; fc.FontDataOwnedByAtlas = true; fc.OversampleH = 1; fc.OversampleV = 1; fc.MergeMode = true;
        if(atlas->AddFontFromMemoryTTF(buf, (int)len, size, &fc, kSymbolRanges)) { ++merged; logger->Info("5.02.31: symbol font %s", path); }
    }
}

// 2.37: UI::IsAdminName / UI::NameText (RGB admin rank + flowing name) are in nametext.cpp

bool HUD::IsInitialised() { return s_bInit; }

// 3.53.1: the phone font that has the chosen language's script (CJK / Thai), merged into the font before it.
// 3.52 only tried 5 fixed file names in /system/fonts (max 40 MB): on many phones (Samsung, Xiaomi, Android 12+
// updatable fonts in /data/fonts, fonts in /product/fonts) none matched, so Chinese / Japanese / Korean stayed
// English. Now every font folder is searched and a font is only used if it really has the language's characters.
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "../../imgui/imstb_truetype.h"
static std::string s_szLangFontStatus;   // shown on the language page (render thread reads it after the swap)
static std::mutex  s_LangFontMx;
static void SetLangFontStatus(const std::string& t) { std::lock_guard<std::mutex> lk(s_LangFontMx); s_szLangFontStatus = t; }
std::string UI::LangFontStatus() { std::lock_guard<std::mutex> lk(s_LangFontMx); return s_szLangFontStatus; }

static bool FontNameFits(const char* kind, const char* name)
{
    char l[160]; size_t i = 0; for(; name[i] && i < sizeof(l) - 1; ++i) l[i] = (char)tolower((unsigned char)name[i]); l[i] = 0;
    const char* ext = strrchr(l, '.');
    if(!ext || (strcmp(ext, ".ttf") && strcmp(ext, ".otf") && strcmp(ext, ".ttc"))) return false;
    if(!strcmp(kind, "thai")) return strstr(l, "thai") != nullptr;
    static const char* const k[] = { "cjk", "han", "hans", "hant", "chinese", "japan", "korea", "fallback", "droidsans",
                                     "sc-", "tc-", "jp-", "kr-", "sc.", "tc.", "jp.", "kr.", "gothic", "mincho", "gulim", "malgun",
                                     "miui", "mi lan", "milan", "sec", "samsung", "oneplus", "oppo", "hwfont", "honor", "source", nullptr };
    for(int j = 0; k[j]; ++j) if(strstr(l, k[j])) return true;
    return false;
}
static void ListFontFiles(const char* kind, const char* dir, std::vector<std::string>& out, int depth)
{
    DIR* d = opendir(dir); if(!d) return;
    while(dirent* e = readdir(d))
    {
        if(e->d_name[0] == '.') continue;
        std::string p = std::string(dir) + "/" + e->d_name;
        if(e->d_type == DT_DIR) { if(depth > 0) ListFontFiles(kind, p.c_str(), out, depth - 1); continue; }
        if(FontNameFits(kind, e->d_name)) out.push_back(p);
    }
    closedir(d);
}
static bool MergePhoneFont(ImFontAtlas* atlas, const char* kind, float size, const ImWchar* ranges)
{
    // the characters this language needs (ranges = pairs, 0 terminated) - a font must have nearly all of them
    std::vector<unsigned int> need;
    for(const ImWchar* r = ranges; r[0]; r += 2) for(unsigned int c = r[0]; c <= r[1] && need.size() < 4000; ++c) if(c > 0x7F) need.push_back(c);
    if(need.empty()) return false;
    const int ttcNo = !strcmp(kind, "cjk-jp") ? 0 : !strcmp(kind, "cjk-kr") ? 1 : !strcmp(kind, "cjk-sc") ? 2 : 3;   // NotoSansCJK.ttc order

    static std::mutex cacheMx; static std::string cacheKind, cachePath;   // the 2nd merge (list font) finds it at once
    std::vector<std::string> files;
    { std::lock_guard<std::mutex> lk(cacheMx); if(cacheKind == kind && !cachePath.empty()) files.push_back(cachePath); }
    {   // the well known names first, then everything that looks like one
        static const char* const cjk[] = { "NotoSansCJK-Regular.ttc", "NotoSansCJKsc-Regular.otf", "NotoSansSC-Regular.otf", "NotoSansJP-Regular.otf",
                                           "NotoSansKR-Regular.otf", "NotoSansTC-Regular.otf", "NotoSerifCJK-Regular.ttc", "DroidSansFallbackFull.ttf",
                                           "DroidSansFallback.ttf", "MiSansVF.ttf", "SECCJK-Regular.ttc", nullptr };
        static const char* const thai[] = { "NotoSansThai-Regular.ttf", "NotoSansThaiUI-Regular.ttf", "DroidSansThai.ttf", nullptr };
        const char* const* l = !strcmp(kind, "thai") ? thai : cjk;
        for(int i = 0; l[i]; ++i) files.push_back(std::string("/system/fonts/") + l[i]);
        static const char* const dirs[] = { "/system/fonts", "/product/fonts", "/system/product/fonts", "/system_ext/fonts", "/vendor/fonts", "/data/fonts/files", "/system/etc/fonts", nullptr };
        for(int i = 0; dirs[i]; ++i) ListFontFiles(kind, dirs[i], files, !strcmp(dirs[i], "/data/fonts/files") ? 2 : 0);
    }
    std::vector<std::string> seen;
    std::string best; size_t bestHave = 0; int bestNo = 0;
    for(const std::string& path : files)
    {
        bool dup = false; for(auto& x : seen) if(x == path) { dup = true; break; }
        if(dup) continue; seen.push_back(path);
        FILE* f = fopen(path.c_str(), "rb"); if(!f) continue;
        fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
        if(len < 1024 || len > 96L * 1024 * 1024) { fclose(f); continue; }
        unsigned char* buf = (unsigned char*)IM_ALLOC((size_t)len);
        bool ok = buf && fread(buf, 1, (size_t)len, f) == (size_t)len; fclose(f);
        if(!ok) { if(buf) IM_FREE(buf); continue; }
        int count = stbtt_GetNumberOfFonts(buf); if(count <= 0) count = 1;
        int order[16]; int n = 0;
        if(ttcNo < count) order[n++] = ttcNo;
        for(int i = 0; i < count && n < 16; ++i) if(i != ttcNo) order[n++] = i;
        int useNo = -1; size_t useHave = 0;
        for(int k = 0; k < n; ++k)
        {
            int off = stbtt_GetFontOffsetForIndex(buf, order[k]); if(off < 0) continue;
            stbtt_fontinfo fi; if(!stbtt_InitFont(&fi, buf, off)) continue;
            size_t have = 0; for(unsigned int c : need) if(stbtt_FindGlyphIndex(&fi, (int)c)) ++have;
            if(have > useHave) { useHave = have; useNo = order[k]; }
            if(have * 100 >= need.size() * 97) break;   // good enough: the preferred face
        }
        if(useNo >= 0 && useHave * 100 >= need.size() * 90)
        {
            ImFontConfig fc; fc.FontDataOwnedByAtlas = true; fc.OversampleH = 1; fc.OversampleV = 1; fc.MergeMode = true; fc.FontNo = useNo;
            if(atlas->AddFontFromMemoryTTF(buf, (int)len, size, &fc, ranges))
            {
                logger->Info("3.53.1: language font %s #%d (%d/%d characters)", path.c_str(), useNo, (int)useHave, (int)need.size());
                SetLangFontStatus("");
                { std::lock_guard<std::mutex> lk(cacheMx); cacheKind = kind; cachePath = path; }
                return true;
            }
            continue;   // the atlas freed buf
        }
        if(useHave > bestHave) { bestHave = useHave; best = path; bestNo = useNo; }
        IM_FREE(buf);
    }
    if(!best.empty() && bestHave * 100 >= need.size() * 40)
    {   // nothing complete: the best one (most texts are shown, the rest stays English)
        FILE* f = fopen(best.c_str(), "rb");
        if(f)
        {
            fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
            unsigned char* buf = (unsigned char*)IM_ALLOC((size_t)len);
            bool ok = buf && fread(buf, 1, (size_t)len, f) == (size_t)len; fclose(f);
            if(ok)
            {
                ImFontConfig fc; fc.FontDataOwnedByAtlas = true; fc.OversampleH = 1; fc.OversampleV = 1; fc.MergeMode = true; fc.FontNo = bestNo;
                if(atlas->AddFontFromMemoryTTF(buf, (int)len, size, &fc, ranges))
                {
                    logger->Info("3.53.1: partial language font %s #%d (%d/%d)", best.c_str(), bestNo, (int)bestHave, (int)need.size());
                    SetLangFontStatus("Your phone's font has only part of this language: some texts stay English.");
                    return true;
                }
            }
            else if(buf) IM_FREE(buf);
        }
    }
    logger->Info("3.53.1: no phone font for %s (%d files checked) - those texts stay English", kind, (int)seen.size());
    SetLangFontStatus("Your phone has no font for this language, so the texts stay English. Install a Chinese / Japanese / Korean / Thai system font (or Google's Noto CJK) and pick it again.");
    return false;
}

// 3.53: the font atlas is built on a worker thread. Before, picking Chinese / Japanese / Korean rebuilt it
// right inside the frame: reading the phone's 20-40 MB CJK font and drawing ~1,400 CJK glyphs (twice: Arial +
// the chosen list font) froze the screen for seconds (or for good on weaker phones). Now the game keeps
// running with the old atlas (texts stay English a moment) and the new one is swapped in when it is ready.
struct FontBuild
{
    ImFontAtlas* atlas = nullptr;
    ImVector<ImWchar> ranges, script;   // must live as long as the atlas
    ImFont* font = nullptr; ImFont* pricedown = nullptr; ImFont* fonts[UI_FONT_COUNT] = {}; ImFont* gothic = nullptr; ImFont* caps = nullptr;
    std::string glyphs, kind; int fontIdx = 0; uint32_t gen = 0;
    std::atomic<bool> done{false};
};
static FontBuild* s_pCurFonts = nullptr;    // the atlas in use (io.Fonts)
static FontBuild* s_pNextFonts = nullptr;   // being built on the worker
static uint32_t s_nFontGen = 0;
static int s_nFontMerged = -1;   // the font list entry that also got the phone font (the one picked in Settings > Display)
static void BuildFontsInto(FontBuild& fb)
{
    ImFontAtlas* at = fb.atlas;
    // the base set + every character the chosen language uses (Arial has Latin, Vietnamese, Cyrillic, Greek, Arabic forms)
    fb.ranges.clear(); fb.script.clear();
    {
        static const ImWchar base[] = { 0x0020, 0x00FF, 0x0400, 0x045F, 0x2010, 0x2040, 0 };
        // 5.02.34: the symbol ranges are NOT in the base set any more. 5.02.31 put them here, so Fredoka, Arial and
        // the Arial list font drew ~1,700 symbols each at 2x sharpness: the atlas grew to 1024x4096 (16 MB, plus
        // 2 copies while it goes to the game) and the 32-bit game with many mods crashed right after
        // "Font atlas width: 1024, height: 4096" (Scudo CHECK failed list.h:330). The symbols still show: the
        // phone's symbol fonts are merged in at 1x (MergeSymbolFonts).
        ImFontGlyphRangesBuilder b; b.AddRanges(base);
        ImFontGlyphRangesBuilder sc;
        const std::string& g = fb.glyphs;
        const char* p = g.c_str(); const char* e = p + g.size();
        while(p < e)
        {
            unsigned int c = 0; int k = ImTextCharFromUtf8(&c, p, e); if(k <= 0) break; p += k;
            if(c >= 0xE000 && c < 0xF900) continue;   // the emoji area
            if((c >= 0x0E00 && c <= 0x0E7F) || (c >= 0x1100 && c <= 0x11FF) || (c >= 0x2E80 && c <= 0xD7FF) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFF00 && c <= 0xFFEF)) sc.AddChar((ImWchar)c);
            else b.AddChar((ImWchar)c);
        }
        b.BuildRanges(&fb.ranges);
        if(fb.kind[0]) { sc.AddText("0123456789"); sc.BuildRanges(&fb.script); }
    }
    at->TexDesiredWidth = 2048;   // 5.02.34: wide, not tall (2048 high at most on 720p / 1080p) - a 4096-high texture is too big for some phones
    ImFontConfig fc; fc.FontDataOwnedByAtlas = false; fc.OversampleH = 2; fc.OversampleV = 2;
    // 3.55: the system font is Fredoka (rounded, condensed - like the GTA SA / SA-MP HUD labels); Arial is merged
    // under it for every character Fredoka doesn't have (Cyrillic, Greek, Vietnamese ...). x1.08: same cap height as Arial.
    fb.font = at->AddFontFromMemoryTTF((void*)fredokaData, sizeof(fredokaData), UI::S(34.0f * 1.08f), &fc, fb.ranges.Data);
    { ImFontConfig mc = fc; mc.MergeMode = true; at->AddFontFromMemoryTTF((void*)arialData, sizeof(arialData), UI::S(34.0f), &mc, fb.ranges.Data); }
    if(fb.script.Size > 1) MergePhoneFont(at, fb.kind.c_str(), UI::S(34.0f), fb.script.Data);
    MergeSymbolFonts(at, UI::S(34.0f));   // 5.02.31: ✓ ☠ ❤ √ π ... for the ones Fredoka / Arial don't have
    // 2.19: coloured emoji glyphs (chat / keyboard)
    UI::EmojiAddGlyphs(at, fb.font, UI::S(34.0f));
    fb.pricedown = LoadPricedown(at, UI::S(40.0f));   // 3.00: score bar
    {   // 4.13.22: the neon main menu (Latin only)
        static const ImWchar lat[] = { 0x0020, 0x017F, 0x2010, 0x2040, 0x2190, 0x2193, 0x25B6, 0x25B6, 0 };
        fb.gothic = at->AddFontFromMemoryTTF((void*)neonGothicData, sizeof(neonGothicData), UI::S(64.0f), &fc, lat);
        fb.caps   = at->AddFontFromMemoryTTF((void*)neonCapsData, sizeof(neonCapsData), UI::S(36.0f), &fc, lat);
    }
    {   // 3.34: the font list (Settings > Display)
        fb.fonts[0] = fb.font; fb.fonts[1] = fb.pricedown;
        static const char* const k2[] = { "Roboto-Regular.ttf", "Roboto-Medium.ttf", nullptr };
        static const char* const k3[] = { "RobotoCondensed-Regular.ttf", "RobotoCondensed-Bold.ttf", nullptr };
        static const char* const k4[] = { "NotoSerif-Regular.ttf", "DroidSerif-Regular.ttf", nullptr };
        static const char* const k5[] = { "DroidSansMono.ttf", "CutiveMono.ttf", "RobotoMono-Regular.ttf", nullptr };
        static const char* const k6[] = { "ComingSoon.ttf", nullptr };
        static const char* const k7[] = { "DancingScript-Regular.ttf", "DancingScript-Bold.ttf", nullptr };
        static const char* const k8[] = { "CarroisGothicSC-Regular.ttf", nullptr };
        const char* const* lists[] = { k2, k3, k4, k5, k6, k7, k8 };
        for(int i = 0; i < 7; ++i)
        {
            fb.fonts[2 + i] = LoadSystemFont(at, lists[i], UI::S(34.0f));
            if(fb.fonts[2 + i] && 2 + i == fb.fontIdx && fb.script.Size > 1) MergePhoneFont(at, fb.kind.c_str(), UI::S(34.0f), fb.script.Data);   // 3.52
        }
        // 3.55: the old Arial system font stays in the list
        { ImFontConfig ac = fc; ac.OversampleH = 1; ac.OversampleV = 1;   // 5.02.34: a list font, 1x like the other list fonts
          fb.fonts[9] = at->AddFontFromMemoryTTF((void*)arialData, sizeof(arialData), UI::S(34.0f), &ac, fb.ranges.Data); }
        if(fb.fonts[9] && fb.fontIdx == 9 && fb.script.Size > 1) MergePhoneFont(at, fb.kind.c_str(), UI::S(34.0f), fb.script.Data);
    }
    at->Build();
    logger->Info("5.02.34: font atlas %dx%d (%d KB)", at->TexWidth, at->TexHeight, at->TexWidth * at->TexHeight * 4 / 1024);
    UI::EmojiBake(at, fb.font);
}
static FontBuild* NewFontBuild()
{
    FontBuild* fb = new FontBuild();
    fb->atlas = IM_NEW(ImFontAtlas)();
    fb->glyphs = I18n::Glyphs(); fb->kind = I18n::FontKind(); fb->fontIdx = s_nFont; fb->gen = I18n::Generation();
    return fb;
}
static void UseFontBuild(FontBuild* fb)
{
    ImGuiIO& io = ImGui::GetIO();
    s_pFont = fb->font; s_pPricedown = fb->pricedown; s_pGothic = fb->gothic; s_pCaps = fb->caps;
    for(int i = 0; i < UI_FONT_COUNT; ++i) s_pFonts[i] = fb->fonts[i];
    io.FontDefault = s_pFont;
    s_nFontGen = fb->gen; s_nFontMerged = fb->fontIdx;
}
bool UI::FontsLoading() { return s_pNextFonts != nullptr; }
static void BuildFonts()   // the first atlas (HUD::Init): built right here
{
    ImGuiIO& io = ImGui::GetIO();
    FontBuild* fb = new FontBuild();
    fb->atlas = io.Fonts;   // the context's own atlas
    fb->glyphs = I18n::Glyphs(); fb->kind = I18n::FontKind(); fb->fontIdx = s_nFont; fb->gen = I18n::Generation();
    BuildFontsInto(*fb);
    fb->done = true;
    s_pCurFonts = fb;
    UseFontBuild(fb);
}
// render thread, between frames: start a background build / swap a finished one in
static void FontsUpdate()
{
    ImGuiIO& io = ImGui::GetIO();
    if(s_pNextFonts)
    {
        if(!s_pNextFonts->done.load()) return;   // still building - the old atlas keeps drawing
        FontBuild* nf = s_pNextFonts; s_pNextFonts = nullptr;
        if(!nf->atlas->IsBuilt() || !nf->font)
        {   // failed (out of memory?): keep the old one, don't try again for this generation
            logger->Info("3.53: font atlas build failed - keeping the old one");
            s_nFontGen = nf->gen; s_nFontMerged = nf->fontIdx;
            IM_DELETE(nf->atlas); delete nf; return;
        }
        ImGui_ImplRenderWare_DestroyFontTexture();   // the old raster (NewFrame makes the new one)
        FontBuild* old = s_pCurFonts;
        io.Fonts = nf->atlas;
        s_pCurFonts = nf;
        UseFontBuild(nf);
        I18n::ResetFontCache();   // new ImFont pointers: "can this font show it" again
        UI::SetLook(s_nFont, s_nFontFx, s_fFontScale, s_fUiScale);
        if(old) { if(old->atlas) IM_DELETE(old->atlas); delete old; }
        logger->Info("3.53: new font atlas in use (%s)", nf->kind.empty() ? "latin" : nf->kind.c_str());
    }
    if(s_nFontGen != I18n::Generation() || (I18n::FontKind()[0] && s_nFontMerged != s_nFont))
    {
        FontBuild* fb = NewFontBuild();
        s_nFontGen = fb->gen; s_nFontMerged = fb->fontIdx;   // no new build every frame meanwhile
        s_pNextFonts = fb;
        std::thread([fb]() { BuildFontsInto(*fb); fb->done = true; }).detach();
    }
}

bool HUD::Init()
{
    if(s_bInit) return true;
    if(!RsGlobal || RsGlobal->maximumHeight <= 0) return false;

    s_fScale = RsGlobal->maximumHeight / 1080.0f;
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_IsTouchScreen;
    ImGui_ImplRenderWare_Init();

    BuildFonts();

    FloatMenu::ApplyStyle();
    s_bInit = true;
    UI::SetLook(s_nFont, s_nFontFx, s_fFontScale, s_fUiScale);   // 3.34
    logger->Info("ImGui initialised (%dx%d)", RsGlobal->maximumWidth, RsGlobal->maximumHeight);
    return true;
}

// ---- PNG -> RwRaster -----------------------------------------------------------------
static int NextPow2(int v) { int p = 1; while(p < v) p <<= 1; return p; }

// The game's GL raster upload expects power-of-two images: a 896x531 PNG made it read past
// the end of the pixel buffer (crash in _rwOpenGLRasterSetImage on Connect, v1.2).
// So the PNG is copied into the top-left of a transparent power-of-two canvas and drawn
// with matching UVs.
static RwRaster* RasterFromPixels(unsigned char* px, int w, int h, int* outW, int* outH);
static RwRaster* LoadPNGRaster(const char* path, int* outW, int* outH)
{
    int w, h, n;
    unsigned char* px = stbi_load(path, &w, &h, &n, 4);
    if(!px) return nullptr;
    return RasterFromPixels(px, w, h, outW, outH);
}
// 3.36: the same from a PNG in memory (an entry of Icons.jar / Vehicles.jar)
static RwRaster* LoadPNGRasterMem(const unsigned char* data, int len, int* outW, int* outH)
{
    int w, h, n;
    unsigned char* px = stbi_load_from_memory(data, len, &w, &h, &n, 4);
    if(!px) return nullptr;
    return RasterFromPixels(px, w, h, outW, outH);
}
static RwRaster* RasterFromPixels(unsigned char* px, int w, int h, int* outW, int* outH)
{
    if(w <= 0 || h <= 0 || w > 2048 || h > 2048) { logger->Error("Logo size %dx%d not supported (max 2048)", w, h); stbi_image_free(px); return nullptr; }
    const int pw = NextPow2(w), ph = NextPow2(h);
    const int side = pw > ph ? pw : ph; // square canvas, like the font atlas
    RwImage* img = RwImageCreate(side, side, 32);
    if(!img) { stbi_image_free(px); return nullptr; }
    RwImageAllocatePixels(img);
    if(!img->cpPixels || img->stride < side * 4) { RwImageDestroy(img); stbi_image_free(px); return nullptr; }
    for(int y = 0; y < side; ++y)
    {
        RwUInt8* row = img->cpPixels + (size_t)y * img->stride;
        memset(row, 0, (size_t)img->stride);
        if(y < h) memcpy(row, px + (size_t)y * w * 4, (size_t)w * 4);
    }
    stbi_image_free(px);
    RwInt32 rw = 0, rh = 0, rd = 0, rf = 0;
    RwImageFindRasterFormat(img, 4 /* rwRASTERTYPETEXTURE */, &rw, &rh, &rd, &rf);
    if(rw != side || rh != side)
    {
        logger->Error("Logo raster format %dx%d != image %dx%d, skipping logo", rw, rh, side, side);
        RwImageDestroy(img);
        return nullptr;
    }
    RwRaster* r = RwRasterCreate(rw, rh, rd, rf);
    if(r) r = RwRasterSetFromImage(r, img);
    RwImageDestroy(img);
    *outW = w; *outH = h;
    s_LogoUV = ImVec2((float)w / side, (float)h / side);
    return r;
}

// ---- 3.36: .jar (= zip) packs in files/TYFMC/MP: Icons.jar (icon_1.png .. icon_250.png), Vehicles.jar ----
// Only the central directory is read once (names + offsets); an entry is read on demand.
// Entries may be stored or deflated (zlib raw inflate, -lz).
#include <zlib.h>
#include <string>
#include <vector>
#include <unordered_map>
struct JarEntry { uint32_t off, csize, usize; uint16_t method; };
struct Jar { bool tried = false, ok = false; std::string path; std::unordered_map<std::string, JarEntry> e; };
static uint16_t JarU16(const unsigned char* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t JarU32(const unsigned char* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static void JarOpen(Jar& j, const char* file)
{
    if(j.tried) return;
    j.tried = true;
    char path[512]; snprintf(path, sizeof(path), "%s/%s", MP::DataDir(), file);
    j.path = path;
    FILE* f = fopen(path, "rb");
    if(!f) return;
    fseek(f, 0, SEEK_END); long n = ftell(f);
    long tail = n < 65558 ? n : 65558;
    std::vector<unsigned char> t((size_t)tail);
    fseek(f, n - tail, SEEK_SET);
    if(tail <= 22 || fread(t.data(), 1, (size_t)tail, f) != (size_t)tail) { fclose(f); return; }
    long eocd = -1;
    for(long i = tail - 22; i >= 0; --i) if(JarU32(&t[(size_t)i]) == 0x06054b50) { eocd = i; break; }
    if(eocd < 0) { fclose(f); logger->Error("%s: not a zip / jar", path); return; }
    uint32_t cnt = JarU16(&t[(size_t)eocd + 10]), cdSize = JarU32(&t[(size_t)eocd + 12]), cdOff = JarU32(&t[(size_t)eocd + 16]);
    std::vector<unsigned char> cd(cdSize);
    fseek(f, (long)cdOff, SEEK_SET);
    if(cdSize == 0 || fread(cd.data(), 1, cdSize, f) != cdSize) { fclose(f); return; }
    fclose(f);
    size_t p = 0;
    for(uint32_t i = 0; i < cnt && p + 46 <= cd.size(); ++i)
    {
        const unsigned char* h = &cd[p];
        if(JarU32(h) != 0x02014b50) break;
        uint16_t nl = JarU16(h + 28), xl = JarU16(h + 30), cl = JarU16(h + 32);
        if(p + 46 + nl > cd.size()) break;
        std::string name((const char*)h + 46, nl);
        size_t sl = name.find_last_of('/'); if(sl != std::string::npos) name = name.substr(sl + 1);   // folders inside the jar are fine
        JarEntry e{ JarU32(h + 42), JarU32(h + 20), JarU32(h + 24), JarU16(h + 10) };
        if(!name.empty()) j.e[name] = e;
        p += 46 + nl + xl + cl;
    }
    j.ok = !j.e.empty();
    logger->Info("3.36: %s - %d entries", path, (int)j.e.size());
}
static bool JarRead(Jar& j, const char* name, std::vector<unsigned char>& out)
{
    if(!j.ok) return false;
    auto it = j.e.find(name);
    if(it == j.e.end()) return false;
    const JarEntry& e = it->second;
    if(e.usize > 8u * 1024 * 1024 || e.csize > 8u * 1024 * 1024) return false;
    FILE* f = fopen(j.path.c_str(), "rb");
    if(!f) return false;
    unsigned char lh[30];
    bool ok = fseek(f, (long)e.off, SEEK_SET) == 0 && fread(lh, 1, 30, f) == 30 && JarU32(lh) == 0x04034b50;
    std::vector<unsigned char> c;
    if(ok)
    {
        fseek(f, (long)e.off + 30 + JarU16(lh + 26) + JarU16(lh + 28), SEEK_SET);
        c.resize(e.csize);
        ok = e.csize == 0 || fread(c.data(), 1, e.csize, f) == e.csize;
    }
    fclose(f);
    if(!ok) return false;
    if(e.method == 0) { out.swap(c); return true; }
    if(e.method != 8) return false;
    out.resize(e.usize);
    z_stream zs{}; zs.next_in = c.data(); zs.avail_in = (uInt)c.size(); zs.next_out = out.data(); zs.avail_out = (uInt)out.size();
    if(inflateInit2(&zs, -MAX_WBITS) != Z_OK) return false;
    int r = inflate(&zs, Z_FINISH); inflateEnd(&zs);
    return r == Z_STREAM_END;
}
static Jar s_IconsJar, s_VehJar, s_BgJar;   // 4.04: s_BgJar = files/TYFMC/MP/bg_server.jar (bg_1.jpg .. bg_250.jpg)

// 2.24: server icons. files/TYFMC/MP/main_df_icon.png = default icon, files/TYFMC/MP/icon_1.png .. icon_250.png =
// the icon a host picks in Server > Host. Loaded on first use (one new file per frame, max 256x256).
struct IconSlot { RwRaster* r = nullptr; ImVec2 uv{1, 1}; bool tried = false; };
static IconSlot s_Icons[MP_ICON_MAX + 1];
static uint32_t s_nIconLoadFrame = 0;
// 5.02.80: the neon title menu (no ImGui frame running there: GImGui may still be null) loads pictures too -
// a frame number from ImGui when it runs, else a 30 ms time slot, so one file per slot, never a null ImGui read
static uint32_t LoadSlot()
{
    if(GImGui && GImGui->FrameCount > 0) return (uint32_t)GImGui->FrameCount;
    return 0x80000000u | (uint32_t)(MP_NowMs() / 30);
}
void* HUD::ServerIcon(int id, ImVec2* uv)
{
    if(id < 0 || id > MP_ICON_MAX) id = 0;
    IconSlot& s = s_Icons[id];
    if(!s.tried)
    {
        uint32_t fr = LoadSlot();
        if(s_nIconLoadFrame == fr) return id ? ServerIcon(0, uv) : nullptr;   // next frame
        s_nIconLoadFrame = fr;
        s.tried = true;
        char path[512];
        if(id == 0) snprintf(path, sizeof(path), "%s/main_df_icon.png", MP::DataDir());
        else        snprintf(path, sizeof(path), "%s/icon_%d.png", MP::DataDir(), id);
        int w = 0, h = 0, n = 0;
        // 3.36: icon_N.png comes from files/TYFMC/MP/Icons.jar first, a loose files/TYFMC/MP/icon_N.png still works
        JarOpen(s_IconsJar, "Icons.jar"); JarOpen(s_BgJar, "bg_server.jar");
        std::vector<unsigned char> mem;
        // 4.04: bg_N.jpg (512x256 CS:GO style row background) from bg_server.jar first, then Icons.jar
        // (icon_N.jpg of 4.03, the old icon_N.png), then a loose files/TYFMC/MP/icon_N.png
        char ent[32]; bool got = false;
        if(id) { snprintf(ent, sizeof(ent), "bg_%d.jpg", id); got = JarRead(s_BgJar, ent, mem); }
        if(!got) { if(id == 0) snprintf(ent, sizeof(ent), "main_df_icon.png"); else snprintf(ent, sizeof(ent), "icon_%d.jpg", id); got = JarRead(s_IconsJar, ent, mem); }
        if(!got && id) { snprintf(ent, sizeof(ent), "icon_%d.png", id); got = JarRead(s_IconsJar, ent, mem); }
        if(got && stbi_info_from_memory(mem.data(), (int)mem.size(), &w, &h, &n) && w > 0 && h > 0 && w <= 512 && h <= 512)
        {
            ImVec2 keep = s_LogoUV;
            s.r = LoadPNGRasterMem(mem.data(), (int)mem.size(), &w, &h);
            s.uv = s_LogoUV; s_LogoUV = keep;
        }
        if(s.r) {}
        else if(stbi_info(path, &w, &h, &n) && w > 0 && h > 0 && w <= 512 && h <= 512)
        {
            ImVec2 keep = s_LogoUV;
            s.r = LoadPNGRaster(path, &w, &h);
            s.uv = s_LogoUV; s_LogoUV = keep;
        }
        else if(w > 512 || h > 512) logger->Error("%s is %dx%d - server icons must be 512x512 or smaller", path, w, h);
    }
    if(!s.r) return id ? ServerIcon(0, uv) : nullptr;
    if(uv) *uv = s.uv;
    return (void*)s.r;
}
// 3.25: a missing built-in texture (Mega Vil badge / phone) is written into files/TYFMC/MP from the copy inside the .so
#include "embedded_assets.h"
static void EnsureEmbeddedAsset(const char* file, const char* path)
{
    for(const EmbeddedAsset& e : k_EmbeddedAssets)
    {
        if(strcmp(e.name, file)) continue;
        FILE* f = fopen(path, "rb");
        if(f) { fseek(f, 0, SEEK_END); long n = ftell(f); fclose(f); if(n == (long)e.size) return; }
        f = fopen(path, "wb");
        if(!f) { logger->Error("can't write %s", path); return; }
        fwrite(e.data, 1, e.size, f); fclose(f);
        logger->Info("3.25: installed the built-in %s", file);
        return;
    }
}
// 3.04: any other PNG in files/TYFMC/MP by file name (Brief Case War briefcase / lock / banner), max 512x512
struct NamedTex { char file[48]; RwRaster* r; ImVec2 uv; int w, h; };
static NamedTex s_NamedTex[192]; static int s_nNamedTex = 0;   // 3.60: 48 -> 96, 4.02: 192 (the featured icons kept failing once Day Z + RP filled it)
void* HUD::Texture(const char* file, ImVec2* uv)
{
    if(!file || !*file) return nullptr;
    for(int i = 0; i < s_nNamedTex; ++i)
        if(!strcmp(s_NamedTex[i].file, file)) { if(uv) *uv = s_NamedTex[i].uv; return (void*)s_NamedTex[i].r; }
    if(s_nNamedTex >= (int)(sizeof(s_NamedTex) / sizeof(s_NamedTex[0]))) return nullptr;
    uint32_t fr = LoadSlot();
    if(s_nIconLoadFrame == fr) return nullptr;   // one file per frame
    s_nIconLoadFrame = fr;
    NamedTex& t = s_NamedTex[s_nNamedTex++];
    snprintf(t.file, sizeof(t.file), "%s", file); t.r = nullptr; t.uv = ImVec2(1, 1); t.w = t.h = 0;
    char path[512]; snprintf(path, sizeof(path), "%s/%s", MP::DataDir(), file);
    EnsureEmbeddedAsset(file, path);   // 3.25
    int w = 0, h = 0, n = 0;
    std::vector<unsigned char> jm;
    if(stbi_info(path, &w, &h, &n) && w > 0 && h > 0 && w <= 2048 && h <= 2048)
    {
        ImVec2 keep = s_LogoUV;
        t.r = LoadPNGRaster(path, &w, &h);
        t.uv = s_LogoUV; s_LogoUV = keep;
    }
    else if(((JarOpen(s_BgJar, "bg_server.jar"), JarRead(s_BgJar, file, jm)) || (JarOpen(s_IconsJar, "Icons.jar"), JarRead(s_IconsJar, file, jm))) && stbi_info_from_memory(jm.data(), (int)jm.size(), &w, &h, &n) && w <= 2048 && h <= 2048)
    {   // 4.04: bg_default.jpg / bg_bcw.jpg ... + flags.png live in bg_server.jar (Icons.jar = fallback)
        ImVec2 keep = s_LogoUV;
        t.r = LoadPNGRasterMem(jm.data(), (int)jm.size(), &w, &h);
        t.uv = s_LogoUV; s_LogoUV = keep;
    }
    else logger->Error("%s missing or bigger than 2048x2048", path);
    if(t.r) { t.w = w; t.h = h; }   // 4.07.2: w/h are already the picture's own size (RasterFromPixels); scaling them by uv again
                                    // squashed a 1024x256 title logo to 1024x64 (Add server preview + the logo on top of the screen)
    if(uv) *uv = t.uv;
    return (void*)t.r;
}
bool HUD::TextureSize(const char* file, int* w, int* h)   // 4.07: the picture's own size (after Texture() loaded it)
{
    for(int i = 0; i < s_nNamedTex; ++i)
        if(!strcmp(s_NamedTex[i].file, file) && s_NamedTex[i].r) { *w = s_NamedTex[i].w; *h = s_NamedTex[i].h; return true; }
    return false;
}

// 3.36: a vehicle picture (files/TYFMC/MP/Vehicles.jar: Vehicle_400.png .. Vehicle_611.png, 204x125), loaded on
// first use (one per frame), kept while the hotel computer is open (FreeVehiclePics on close)
struct VehPic { RwRaster* r = nullptr; ImVec2 uv{1, 1}; bool tried = false; };
static VehPic s_VehPic[212];
void* HUD::VehiclePic(int model, ImVec2* uv)
{
    if(model < 400 || model > 611) return nullptr;
    VehPic& v = s_VehPic[model - 400];
    if(!v.tried)
    {
        uint32_t fr = LoadSlot();
        if(s_nIconLoadFrame == fr) return nullptr;   // next frame
        s_nIconLoadFrame = fr;
        v.tried = true;
        JarOpen(s_VehJar, "Vehicles.jar");
        std::vector<unsigned char> mem; char ent[32]; snprintf(ent, sizeof(ent), "Vehicle_%d.png", model);
        int w = 0, h = 0;
        if(JarRead(s_VehJar, ent, mem))
        {
            ImVec2 keep = s_LogoUV;
            v.r = LoadPNGRasterMem(mem.data(), (int)mem.size(), &w, &h);
            v.uv = s_LogoUV; s_LogoUV = keep;
        }
    }
    if(uv) *uv = v.uv;
    return (void*)v.r;
}
// 4.04: chat GIF sheets: a small LRU of rasters (512x512 each). A raster is only destroyed when it was not drawn
// this frame or the last one (ImGui renders the draw lists later, a freed raster there would crash).
struct GifTex { int id = 0; RwRaster* r = nullptr; ImVec2 uv{1, 1}; uint32_t used = 0; bool bad = false; };
static GifTex s_GifTex[32];
void* HUD::GifFrame(int id, ImVec2* uv0, ImVec2* uv1, float* aspect)
{
    const Gifs::Info* gi = Gifs::Get(id);
    if(!gi) return nullptr;
    if(aspect) *aspect = (float)gi->fw / (float)gi->fh;
    uint32_t fr = (uint32_t)ImGui::GetFrameCount();
    GifTex* t = nullptr;
    for(auto& g : s_GifTex) if(g.id == id) { t = &g; break; }
    if(!t)
    {
        std::string path;
        if(!Gifs::SheetPath(id, path)) return nullptr;     // downloading
        if(s_nIconLoadFrame == fr) return nullptr;         // one file per frame
        GifTex* v = nullptr;
        for(auto& g : s_GifTex) if(!g.id) { v = &g; break; }
        if(!v) for(auto& g : s_GifTex) if(g.used + 1 < fr && (!v || g.used < v->used)) v = &g;
        if(!v) return nullptr;
        s_nIconLoadFrame = fr;
        if(v->r) RwRasterDestroy(v->r);
        *v = GifTex(); v->id = id;
        int w = 0, h = 0; ImVec2 keep = s_LogoUV;
        v->r = LoadPNGRaster(path.c_str(), &w, &h);   // stb_image reads the jpg too
        v->uv = s_LogoUV; s_LogoUV = keep;
        if(!v->r) { v->bad = true; unlink(path.c_str()); }
        t = v;
    }
    t->used = fr;
    if(!t->r) return nullptr;
    int rows = (gi->frames + gi->cols - 1) / gi->cols;
    int f = (int)((ImGui::GetTime() * 1000.0) / gi->delay) % gi->frames;
    float cw = t->uv.x / gi->cols, ch = t->uv.y / rows;
    int cx = f % gi->cols, cy = f / gi->cols;
    if(uv0) *uv0 = ImVec2(cx * cw, cy * ch);
    if(uv1) *uv1 = ImVec2((cx + 1) * cw, (cy + 1) * ch);
    return (void*)t->r;
}
void HUD::FreeVehiclePics()
{
    for(auto& v : s_VehPic) { if(v.r) RwRasterDestroy(v.r); v = VehPic(); }
}

void HUD::ReloadTexture(const char* file)
{
    if(!file) return;
    for(int i = 0; i < s_nNamedTex; ++i)
        if(!strcmp(s_NamedTex[i].file, file))
        {
            if(s_NamedTex[i].r) RwRasterDestroy(s_NamedTex[i].r);
            s_NamedTex[i] = s_NamedTex[--s_nNamedTex];
            return;
        }
}

void HUD::ReloadServerIcons()
{
    for(auto& s : s_Icons) { if(s.r) RwRasterDestroy(s.r); s = IconSlot(); }
}

static void EnsureLogo()
{
    if(s_bLogoTried) return;
    s_bLogoTried = true;
    char path[512];
    snprintf(path, sizeof(path), "%s/title_logo_connected.png", MP::DataDir());
    int w = 0, h = 0;
    s_pLogo = LoadPNGRaster(path, &w, &h);
    if(s_pLogo) { s_LogoSize = ImVec2((float)w, (float)h); logger->Info("Loaded %s (%dx%d)", path, w, h); }
    else logger->Error("Could not load %s", path);
}

// ---- weapon icons (kill feed) ----------------------------------------------------------
static void DrawWeaponIcon(ImDrawList* dl, ImVec2 c, float s, uint8_t weapon)
{
    const ImU32 W = IM_COL32_WHITE;
    auto R = [&](float x0, float y0, float x1, float y1) { dl->AddRectFilled(ImVec2(c.x + x0 * s, c.y + y0 * s), ImVec2(c.x + x1 * s, c.y + y1 * s), W); };
    auto L = [&](float x0, float y0, float x1, float y1, float t) { dl->AddLine(ImVec2(c.x + x0 * s, c.y + y0 * s), ImVec2(c.x + x1 * s, c.y + y1 * s), W, t * s); };

    if(weapon == 0 || weapon == 1)                 // fist
    {
        dl->AddCircleFilled(ImVec2(c.x, c.y - 0.05f * s), 0.28f * s, W, 16);
        R(-0.22f, 0.05f, 0.22f, 0.32f);
    }
    else if(weapon <= 15)                           // melee
    {
        L(-0.35f, 0.35f, 0.25f, -0.25f, 0.10f);
        L(-0.12f, 0.02f, 0.02f, 0.16f, 0.08f);
        L(0.25f, -0.25f, 0.38f, -0.38f, 0.06f);
    }
    else if(weapon == 16)                           // 5.02.41: grenade - a frag grenade with its lever, pin ring and a spark
    {
        auto P = [&](float x, float y) { return ImVec2(c.x + x * s, c.y + y * s); };
        const ImU32 K = IM_COL32(0, 0, 0, 220), O = IM_COL32(255, 150, 30, 255);
        dl->AddCircleFilled(P(-0.04f, 0.10f), 0.25f * s, W, 20);                              // body
        L(-0.22f, 0.02f, 0.14f, 0.02f, 0.025f); L(-0.24f, 0.13f, 0.16f, 0.13f, 0.025f);        // the frag grooves
        L(-0.04f, -0.12f, -0.04f, 0.32f, 0.025f);
        dl->AddLine(P(-0.22f, 0.02f), P(0.14f, 0.02f), K, 0.025f * s); dl->AddLine(P(-0.24f, 0.13f), P(0.16f, 0.13f), K, 0.025f * s);
        dl->AddLine(P(-0.04f, -0.12f), P(-0.04f, 0.32f), K, 0.025f * s);
        R(-0.12f, -0.24f, 0.04f, -0.13f);                                                      // the fuse head
        dl->AddQuadFilled(P(0.02f, -0.24f), P(0.20f, -0.20f), P(0.22f, 0.04f), P(0.15f, 0.04f), W);   // the lever (spoon)
        dl->AddCircle(P(-0.19f, -0.23f), 0.075f * s, W, 12, 0.035f * s);                       // the pin ring
        for(int i = 0; i < 5; ++i)                                                              // spark at the fuse
        {
            const float a = -2.6f + i * 0.35f;
            dl->AddLine(P(-0.04f + cosf(a) * 0.04f, -0.26f + sinf(a) * 0.04f), P(-0.04f + cosf(a) * 0.15f, -0.26f + sinf(a) * 0.15f), O, 0.035f * s);
        }
    }
    else if(weapon >= 17 && weapon <= 18 || weapon == 39 || weapon == 51) // explosives
    {
        dl->AddCircleFilled(c, 0.22f * s, W, 16);
        for(int i = 0; i < 8; ++i) { float a = i * 0.785f; L(cosf(a) * 0.22f, sinf(a) * 0.22f, cosf(a) * 0.40f, sinf(a) * 0.40f, 0.07f); }
    }
    else if(weapon >= 22 && weapon <= 24)           // pistols
    {
        R(-0.34f, -0.18f, 0.34f, -0.04f);
        dl->AddQuadFilled(ImVec2(c.x - 0.30f * s, c.y - 0.05f * s), ImVec2(c.x - 0.10f * s, c.y - 0.05f * s),
                          ImVec2(c.x - 0.16f * s, c.y + 0.32f * s), ImVec2(c.x - 0.36f * s, c.y + 0.30f * s), W);
    }
    else if(weapon == 28 || weapon == 29 || weapon == 32) // SMGs
    {
        R(-0.38f, -0.16f, 0.38f, -0.02f);
        R(-0.12f, -0.02f, 0.00f, 0.30f);
        R(-0.34f, -0.02f, -0.22f, 0.18f);
    }
    else if(weapon >= 25 && weapon <= 34)           // shotguns / rifles / sniper
    {
        R(-0.44f, -0.10f, 0.44f, 0.00f);
        dl->AddQuadFilled(ImVec2(c.x - 0.44f * s, c.y - 0.10f * s), ImVec2(c.x - 0.18f * s, c.y - 0.10f * s),
                          ImVec2(c.x - 0.22f * s, c.y + 0.16f * s), ImVec2(c.x - 0.44f * s, c.y + 0.24f * s), W);
        if(weapon == 30 || weapon == 31) R(0.00f, 0.00f, 0.10f, 0.26f);     // magazine
        if(weapon == 33 || weapon == 34) R(-0.10f, -0.24f, 0.16f, -0.14f);  // scope
    }
    else if(weapon == 35 || weapon == 36)           // rocket launchers
    {
        R(-0.42f, -0.10f, 0.30f, 0.06f);
        dl->AddTriangleFilled(ImVec2(c.x + 0.30f * s, c.y - 0.16f * s), ImVec2(c.x + 0.46f * s, c.y - 0.02f * s), ImVec2(c.x + 0.30f * s, c.y + 0.12f * s), W);
    }
    else if(weapon == 37)                           // flamethrower
    {
        dl->AddTriangleFilled(ImVec2(c.x, c.y - 0.38f * s), ImVec2(c.x + 0.26f * s, c.y + 0.30f * s), ImVec2(c.x - 0.26f * s, c.y + 0.30f * s), IM_COL32(255, 140, 20, 255));
    }
    else if(weapon == 38)                           // minigun
    {
        for(int i = 0; i < 3; ++i) R(-0.42f, -0.16f + i * 0.10f, 0.42f, -0.10f + i * 0.10f);
        R(-0.10f, 0.14f, 0.06f, 0.32f);
    }
    else if(weapon == 49)                           // 2.37: car hit - a car ramming a player (impact burst)
    {
        auto P = [&](float x, float y) { return ImVec2(c.x + x * s, c.y + y * s); };
        // car (left), driving to the right
        R(-0.46f, 0.02f, 0.10f, 0.20f);                                                   // body
        dl->AddQuadFilled(P(-0.32f, 0.02f), P(-0.20f, -0.14f), P(-0.02f, -0.14f), P(0.06f, 0.02f), W);   // cabin
        dl->AddQuadFilled(P(-0.17f, -0.03f), P(-0.12f, -0.10f), P(-0.05f, -0.10f), P(-0.02f, -0.03f), IM_COL32(0, 0, 0, 200));   // window
        dl->AddCircleFilled(P(-0.32f, 0.22f), 0.075f * s, W, 10);
        dl->AddCircleFilled(P(-0.02f, 0.22f), 0.075f * s, W, 10);
        dl->AddCircleFilled(P(-0.32f, 0.22f), 0.03f * s, IM_COL32(0, 0, 0, 220), 8);
        dl->AddCircleFilled(P(-0.02f, 0.22f), 0.03f * s, IM_COL32(0, 0, 0, 220), 8);
        // speed lines behind the car
        L(-0.52f, -0.04f, -0.40f, -0.04f, 0.035f); L(-0.54f, 0.08f, -0.46f, 0.08f, 0.035f);
        // impact burst at the bumper
        const ImU32 O = IM_COL32(255, 150, 30, 255);
        for(int i = 0; i < 7; ++i)
        {
            float a = -1.4f + i * 0.47f;
            dl->AddLine(P(0.16f + cosf(a) * 0.04f, 0.06f + sinf(a) * 0.04f), P(0.16f + cosf(a) * 0.13f, 0.06f + sinf(a) * 0.13f), O, 0.04f * s);
        }
        // player knocked away (right), tilted back
        dl->AddCircleFilled(P(0.38f, -0.24f), 0.065f * s, W, 12);                       // head
        L(0.35f, -0.17f, 0.28f, 0.04f, 0.06f);                                          // body
        L(0.34f, -0.12f, 0.44f, -0.20f, 0.045f); L(0.33f, -0.10f, 0.22f, -0.20f, 0.045f);   // arms up
        L(0.28f, 0.04f, 0.40f, 0.14f, 0.05f);  L(0.28f, 0.04f, 0.24f, 0.18f, 0.05f);    // legs
    }
    else if(weapon == 50)                           // heli blades
    {
        L(-0.42f, -0.20f, 0.42f, -0.20f, 0.06f);
        R(-0.03f, -0.20f, 0.03f, -0.08f);
        dl->AddCircleFilled(ImVec2(c.x, c.y + 0.04f * s), 0.16f * s, W, 14);
        L(0.12f, 0.04f, 0.42f, 0.02f, 0.06f);
    }
    else if(weapon == 54)                           // fall
    {
        L(0, -0.36f, 0, 0.20f, 0.10f);
        dl->AddTriangleFilled(ImVec2(c.x - 0.20f * s, c.y + 0.10f * s), ImVec2(c.x + 0.20f * s, c.y + 0.10f * s), ImVec2(c.x, c.y + 0.38f * s), W);
    }
    else                                            // skull: suicide / unknown / drown
    {
        dl->AddCircleFilled(ImVec2(c.x, c.y - 0.06f * s), 0.30f * s, W, 20);
        R(-0.17f, 0.14f, 0.17f, 0.34f);
        ImU32 B = IM_COL32(0, 0, 0, 255);
        dl->AddCircleFilled(ImVec2(c.x - 0.12f * s, c.y - 0.06f * s), 0.08f * s, B, 10);
        dl->AddCircleFilled(ImVec2(c.x + 0.12f * s, c.y - 0.06f * s), 0.08f * s, B, 10);
        dl->AddLine(ImVec2(c.x - 0.06f * s, c.y + 0.26f * s), ImVec2(c.x - 0.06f * s, c.y + 0.34f * s), B, 0.04f * s);
        dl->AddLine(ImVec2(c.x + 0.06f * s, c.y + 0.26f * s), ImVec2(c.x + 0.06f * s, c.y + 0.34f * s), B, 0.04f * s);
    }
}

// ---- name tag + health bar --------------------------------------------------------------
static void DrawNameTag(ImDrawList* dl, const Vec3& head, const char* name, uint32_t rgba, int health, int armour, const Vec3& camRef, int paused = 0, bool talking = false, const char* sub = nullptr)
{
    float dx = head.x - camRef.x, dy = head.y - camRef.y, dz = head.z - camRef.z;
    float dist = sqrtf(dx * dx + dy * dy + dz * dz);
    if(dist > MP::settings.nametagDistance && !MP_WallhackOn()) return;   // 2.19 /wallhack: any distance

    Vec3 top = head; top.z += 0.30f;
    float sx, sy, depth;
    if(!Game::WorldToScreen(top, sx, sy, depth)) return;

    const float k = MP::settings.nametagSize;
    const float fs = UI::S(26.0f) * k;
    ImVec2 ts = UI::Font()->CalcTextSizeA(fs, FLT_MAX, 0, name);

    // name on top
    float y = sy - fs - UI::S(4) * k;
    // AdminTagLift is 0 since 3.00 (no dragon), kept so the tag position has one place to change
    const float lift = UI::IsAdminName(name) ? UI::AdminTagLift(fs) : 0.0f;
    y -= lift;
    const float nameY = y;
    if(sub && *sub)
    {   // 3.23 MW3: second tag over the name, "Rank - Class", same colour
        const float sfs = fs * 0.78f;
        ImVec2 sts = UI::Font()->CalcTextSizeA(sfs, FLT_MAX, 0, sub);
        y -= sfs + UI::S(2) * k;
        UI::OutlinedText(dl, sfs, ImVec2(sx - sts.x * 0.5f, y), UI::FromRGBA(rgba | 0xFF), sub);
    }
    if(paused)
    {
        const float pfs = fs * 0.8f;
        const char* pl = paused == 2 ? "AFK" : "PAUSED";   // 3.34
        ImVec2 pts = UI::Font()->CalcTextSizeA(pfs, FLT_MAX, 0, pl);
        UI::OutlinedText(dl, pfs, ImVec2(sx - pts.x * 0.5f, y - pfs - UI::S(2) * k), paused == 2 ? IM_COL32(255, 150, 60, 255) : IM_COL32(255, 210, 60, 255), pl);
    }
    if(talking)   // 3.11: white speaker over the head while this player talks (voice chat)
    {
        float r = UI::S(15) * k;
        ImVec2 c(sx, y - (paused ? fs * 0.8f + UI::S(4) * k : 0) - r - UI::S(4) * k);
        UI::DrawSpeaker(dl, ImVec2(c.x + UI::S(1.5f), c.y + UI::S(1.5f)), r, IM_COL32(0, 0, 0, 200), 2, false);
        UI::DrawSpeaker(dl, c, r, IM_COL32_WHITE, 2, false);
    }
    y = nameY;
    UI::NameText(dl, fs, ImVec2(sx - ts.x * 0.5f, y), UI::FromRGBA(rgba | 0xFF), name);   // 2.37
    y += fs + UI::S(3) * k + lift;

    if(!MP::settings.showHealthBars) return;

    const float bw = UI::S(68.0f) * k, bh = UI::S(9.0f) * k, b = fmaxf(1.0f, UI::S(2.0f) * k);
    auto Bar = [&](float frac, ImU32 bg, ImU32 fg)
    {
        if(frac < 0) frac = 0; if(frac > 1) frac = 1;
        ImVec2 p0(sx - bw * 0.5f, y), p1(sx + bw * 0.5f, y + bh);
        dl->AddRectFilled(ImVec2(p0.x - b, p0.y - b), ImVec2(p1.x + b, p1.y + b), IM_COL32(0, 0, 0, 255));
        dl->AddRectFilled(p0, p1, bg);
        dl->AddRectFilled(p0, ImVec2(p0.x + bw * frac, p1.y), fg);
        y += bh + b * 2 + UI::S(2) * k;
    };
    if(armour > 0) Bar(armour / 100.0f, IM_COL32(40, 40, 40, 255), IM_COL32(200, 200, 200, 255));
    Bar(health / 100.0f, IM_COL32(75, 11, 20, 255), IM_COL32(185, 34, 30, 255));
}

static void DrawNameTags(ImDrawList* dl)
{
    if(MP::classSelect) return;   // 3.01: class selection shows the skin only, no name tags
    if(MP::LgOwnTags()) { MP::LgDrawTags(dl); return; }   // 4.13.4: Rocket League (was San Andreas Online League)
    Vec3 ref = MP::myDrawPos;
    for(int i = 0; i < MP_MAX_PLAYERS; ++i)
    {
        RemotePlayer& p = MP::players[i];
        if(!p.active || i == MP::myId || !p.drawValid || !p.hasSync) continue;
        if(p.sync.flags & SYNC_DEAD) continue;
        if(p.invisible) continue;                               // 2.19 /invisible
        if(!MP::settings.showNameTags) continue;                // 3.35: player list > Settings > Name Tag
        if(p.tagBlocked && !MP_WallhackOn()) continue;          // 2.19: wall in between
        char bn[80]; uint32_t bc = MP::BcwDecorate(i, p.name, p.color, bn, sizeof(bn));   // 3.04: [GTV] / [SLZ] team tag + colour
        MP::NameTagId(i, bn, sizeof(bn));   // 3.34: name (id)
        char sb[64]; bool hasSub = MP::Mw3SubTag(i, sb, sizeof(sb)) || MP::RpSubTag(i, sb, sizeof(sb));   // 3.23 / 3.25
        DrawNameTag(dl, p.drawPos, bn, bc, p.sync.health, p.sync.armour, ref, p.paused ? 1 : (MP::IsAfk(i) ? 2 : 0), MP::VoiceSpeaking(i), hasSub ? sb : nullptr);
        MP::DrawDamageIndicator(dl, i, p.drawPos);   // 3.34
        MP::DrawBountyTag(dl, i, p.drawPos);         // 5.02.31: Bounty Hunter
    }
    if(MP::settings.showOwnTag && MP::myDrawValid && !MP::BcwOwnTagHidden() && !MP::Mw3OwnTagHidden() && !MP::RpOwnTagHidden())   // 3.10: never on the Brief Case War connection / respawn screen
    {
        const char* nm = (MP::myId < MP_MAX_PLAYERS && MP::players[MP::myId].active) ? MP::players[MP::myId].name : MP::settings.name;
        if(MP::IsLocalAdmin()) nm = "[ADMIN] SENJI";   // 2.37: admin.txt + name SENJI: my own tag always has the RGB rank
        else if(const char* mn = MP::LocalModName()) nm = mn;   // 3.50.1: moderator.txt: my own tag always has the [MOD] look
        char bn[80]; uint32_t bc = MP::BcwDecorate(MP::myId, nm, MP::myColor, bn, sizeof(bn));   // 3.04
        MP::NameTagId(MP::myId, bn, sizeof(bn));   // 3.34
        char sb[64]; bool hasSub = MP::Mw3SubTag(MP::myId, sb, sizeof(sb)) || MP::RpSubTag(MP::myId, sb, sizeof(sb));
        DrawNameTag(dl, MP::myDrawPos, bn, bc, MP::myHealth, MP::myArmour, ref, 0, MP::MeTalking(), hasSub ? sb : nullptr);
    }
}

// ---- 3.11: who is talking (voice chat), SA-MP mobile style on the left: "<speaker> Name (id)" ----
static void DrawVoiceList(ImDrawList* dl)
{
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float fs = UI::S(24), rh = UI::S(32);
    float x = UI::S(12), y = ds.y * 0.40f;
    int n = 0;
    auto Row = [&](const char* name, int id)
    {
        UI::DrawSpeaker(dl, ImVec2(x + UI::S(13), y + rh * 0.5f), UI::S(10), IM_COL32_WHITE, 2, false);
        char b[64]; snprintf(b, sizeof(b), "%s (%d)", name, id);
        UI::OutlinedText(dl, fs, ImVec2(x + UI::S(32), y + (rh - fs) * 0.5f), IM_COL32_WHITE, b);
        y += rh; ++n;
    };
    if(MP::MeTalking() && MP::myId < MP_MAX_PLAYERS) Row(MP::players[MP::myId].active ? MP::players[MP::myId].name : MP::settings.name, MP::myId);
    for(int i = 0; i < MP_MAX_PLAYERS && n < 6; ++i)
        if(i != MP::myId && MP::players[i].active && MP::VoiceSpeaking(i)) Row(MP::players[i].name, i);
}

// ---- chat -------------------------------------------------------------------------------
// 2.19.6: the chat no longer covers the screen. Lines shown, text size, width (long lines wrap),
// fade-out time and a see-through background are all set in game (Server > Chat, or
// /pagesize /fontsize /chatwidth /chatfade). While the chat box is open every recent line shows.
struct ChatRow { const ChatLine* l; bool first; std::string text; float alpha; ImU32 col = 0; int gif = 0; };   // 4.04: gif = a "[gif:N]" message (one tall row)
static const int kGifRows = 4;   // 4.04: a GIF message is as tall as 4 text rows (counted in the chat line budget)
// 3.39: SA-MP colour codes in chat lines: "{FFFF00}SERVER{FFFFFF}" -> coloured parts (the code is not shown)
static bool ChatColCode(const char* p, const char* e, ImU32& out)
{
    if(e - p < 8 || p[0] != '{' || p[7] != '}') return false;
    unsigned v = 0;
    for(int i = 1; i <= 6; ++i) { char c = p[i]; int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; if(d < 0) return false; v = v * 16 + d; }
    out = IM_COL32((v >> 16) & 255, (v >> 8) & 255, v & 255, 255);
    return true;
}
static void ChatColText(ImDrawList* dl, ImFont* f, float fs, ImVec2 pos, ImU32 col, const std::string& t, float alpha)
{
    const char* p = t.c_str(); const char* e = p + t.size(); const char* seg = p;
    ImU32 c = col;
    while(p < e)
    {
        ImU32 nc;
        if(*p == '{' && ChatColCode(p, e, nc))
        {
            if(p > seg) { std::string part(seg, p); UI::OutlinedText(dl, fs, pos, c, part.c_str(), alpha); pos.x += f->CalcTextSizeA(fs, FLT_MAX, 0, part.c_str()).x; }
            c = nc; p += 8; seg = p; continue;
        }
        ++p;
    }
    if(p > seg) { std::string part(seg, p); UI::OutlinedText(dl, fs, pos, c, part.c_str(), alpha); }
}
static void DrawChat(ImDrawList* dl)
{
    MP::chatDrawnH = 0;
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const MPSettings& st = MP::settings;
    const float fs = UI::S(27.0f) * st.chatSize * st.chatScale, rowH = fs + UI::S(3) * st.chatSize * st.chatScale;   // 3.04.5: chat scale
    const float x = ds.x * st.chatX, y0 = ds.y * st.chatY;
    const float W = ImMax(UI::S(120), ImMin(ds.x * st.chatWidth, ds.x - x - UI::S(8)));
    bool open = MP::IsChatBoxOpen();
    int maxRows = open ? ImMax(st.chatLines, 10) : st.chatLines;
    if(maxRows <= 0 || MP::chat.empty()) return;
    uint64_t now = MP_NowMs();
    ImFont* f = UI::Font();

    // 3.34: chat scroll - with the chat box open, drag up / down over the chat (or the mouse wheel)
    // to read older lines; it snaps back to the newest when the box closes
    static float s_fScroll = 0; static bool s_bDrag = false; static float s_fDragY = 0, s_fDragScroll = 0;
    int skip = 0;
    if(open)
    {
        ImGuiIO& io = ImGui::GetIO();
        ImVec2 m = io.MousePos;
        bool inside = m.x >= x - UI::S(10) && m.x <= x + W + UI::S(10) && m.y >= y0 - UI::S(10) && m.y <= y0 + maxRows * rowH + UI::S(10);
        if(io.MouseClicked[0] && inside) { s_bDrag = true; s_fDragY = m.y; s_fDragScroll = s_fScroll; }
        if(!io.MouseDown[0]) s_bDrag = false;
        if(s_bDrag) s_fScroll = s_fDragScroll + (m.y - s_fDragY) / rowH;
        if(inside && io.MouseWheel != 0) s_fScroll += io.MouseWheel * 3;
        int maxSkip = (int)MP::chat.size() * 2;
        if(s_fScroll < 0) s_fScroll = 0; if(s_fScroll > maxSkip) s_fScroll = (float)maxSkip;
        skip = (int)s_fScroll;
    }
    else { s_fScroll = 0; s_bDrag = false; }
    // newest first, split into wrapped rows, until the row budget is used
    std::vector<ChatRow> rows;
    const int budget = maxRows + skip;
    int units = 0;   // 4.04: rows used (a GIF uses kGifRows)
    for(int i = (int)MP::chat.size() - 1; i >= 0 && units < budget; --i)
    {
        const ChatLine& l = MP::chat[i];
        float alpha = 1.0f;
        if(!open && st.chatFadeOn && st.chatFade > 0 && l.t)
        {
            float age = (float)(now - l.t) / 1000.0f, life = (float)st.chatFade;
            if(age >= life) break;                          // older ones are gone too
            if(age > life - 1.5f) alpha = (life - age) / 1.5f;
        }
        std::string pre = l.prefix.empty() ? "" : l.prefix + ": ";
        std::string t = UI::EmojiToPUA(l.text.c_str());   // 2.19: emojis
        float preW = pre.empty() ? 0 : f->CalcTextSizeA(fs, FLT_MAX, 0, pre.c_str()).x;
        if(st.chatTimestamps && l.stamp[0]) { std::string ts = std::string(l.stamp) + " "; preW += f->CalcTextSizeA(fs, FLT_MAX, 0, ts.c_str()).x; }   // 3.11
        if(int gid = Gifs::ParseToken(l.text.c_str()))   // 4.04: chat GIF
        {
            ChatRow gr{ &l, true, std::string(), alpha, 0, gid };
            rows.push_back(gr); units += kGifRows;
            continue;
        }
        std::vector<ChatRow> mine;
        const char* s = t.c_str(); const char* e = s + t.size();
        bool first = true;
        do
        {
            float avail = first ? ImMax(W - preW, UI::S(40)) : W;
            const char* cut = f->CalcWordWrapPositionA(fs / f->FontSize, s, e, avail);
            if(cut <= s) cut = s + 1 > e ? e : s + 1;
            {   // 3.39: the colour in effect where this row starts (codes before it)
                ImU32 rc = UI::FromRGBA(l.textColor), nc;
                for(const char* q = t.c_str(); q < s; ++q) if(*q == '{' && ChatColCode(q, e, nc)) { rc = nc; q += 7; }
                const uint32_t ov = l.prefix.empty() ? st.serverChatColor : st.playerChatColor;   // 3.53.1: Settings > Display chat colours
                if(ov) rc = UI::FromRGBA(ov);
                mine.push_back({ &l, first, std::string(s, cut), alpha, rc });
            }
            s = cut; while(s < e && *s == ' ') ++s;
            first = false;
        } while(s < e && mine.size() < 6);
        for(int k = (int)mine.size() - 1; k >= 0 && units < budget; --k) { rows.push_back(mine[k]); ++units; }
    }
    if(skip > 0)
    {
        if(skip > (int)rows.size() - 1) { skip = (int)rows.size() - 1; if(skip < 0) skip = 0; s_fScroll = (float)skip; }
        rows.erase(rows.begin(), rows.begin() + skip);
    }
    if(rows.empty()) return;

    // 4.04: the newest rows that fit maxRows (a GIF = kGifRows), the rest is dropped instead of overlapping
    {
        int u = 0; size_t keep = 0;
        for(; keep < rows.size(); ++keep) { int ru = rows[keep].gif ? kGifRows : 1; if(u + ru > maxRows && keep) break; u += ru; }
        rows.resize(keep);
    }
    float h = 0;
    for(auto& r : rows) h += r.gif ? rowH * kGifRows : rowH;
    if(st.chatBg)
    {
        float bgA = 0;
        for(auto& r : rows) bgA = ImMax(bgA, r.alpha);
        dl->AddRectFilled(ImVec2(x - UI::S(6), y0 - UI::S(4)), ImVec2(x + W + UI::S(6), y0 + h + UI::S(4)),
                          IM_COL32(0, 0, 0, (int)(85 * bgA)), UI::S(8));
    }
    float yb = y0 + h;   // 4.04: bottom of the next row (rows have their own heights now)
    for(auto& r : rows)   // newest at the bottom
    {
        const float rh = r.gif ? rowH * kGifRows : rowH;
        float y = yb - rh;
        yb -= rh;
        float cx = x;
        if(r.first && st.chatTimestamps && r.l->stamp[0])   // 3.11: "[18:02:48] " like SA-MP timestamps
        {
            std::string ts = std::string(r.l->stamp) + " ";
            UI::OutlinedText(dl, fs, ImVec2(cx, y), IM_COL32(215, 215, 215, 255), ts.c_str(), r.alpha);
            cx += f->CalcTextSizeA(fs, FLT_MAX, 0, ts.c_str()).x;
        }
        if(r.first && !r.l->prefix.empty())
        {
            std::string pre = r.l->prefix + ": ";
            UI::NameText(dl, fs, ImVec2(cx, y), UI::FromRGBA(r.l->prefixColor), pre.c_str(), r.alpha, true, UI::NAME_CHAT);
            cx += f->CalcTextSizeA(fs, FLT_MAX, 0, pre.c_str()).x;
        }
        else if(!r.first) cx += UI::S(14) * st.chatSize * st.chatScale;   // wrapped rest: small indent
        if(r.gif)
        {   // 4.04: the animated GIF right after the name, inside its own tall row
            ImVec2 a0, a1; float asp = 4.0f / 3.0f;
            float gh = rh - UI::S(4);
            if(void* tex = HUD::GifFrame(r.gif, &a0, &a1, &asp))
            {
                float gw = ImMin(gh * asp, x + W - cx);
                ImVec2 p0(cx, y + UI::S(2)), p1(cx + gw, y + UI::S(2) + gh);
                int ia = (int)(255 * r.alpha);
                dl->AddRectFilled(ImVec2(p0.x - UI::S(1), p0.y - UI::S(1)), ImVec2(p1.x + UI::S(1), p1.y + UI::S(1)), IM_COL32(0, 0, 0, (int)(160 * r.alpha)));
                dl->AddImage((ImTextureID)tex, p0, p1, a0, a1, IM_COL32(255, 255, 255, ia));
            }
            else
            {
                float gw = ImMin(gh * asp, x + W - cx);
                dl->AddRectFilled(ImVec2(cx, y + UI::S(2)), ImVec2(cx + gw, y + UI::S(2) + gh), IM_COL32(26, 29, 34, (int)(200 * r.alpha)));
                dl->AddRect(ImVec2(cx, y + UI::S(2)), ImVec2(cx + gw, y + UI::S(2) + gh), IM_COL32(126, 178, 226, (int)(160 * r.alpha)), 0, 0, UI::S(1));
                UI::OutlinedText(dl, fs * 0.8f, ImVec2(cx + UI::S(8), y + UI::S(8)), IM_COL32(150, 157, 166, 255), Gifs::Get(r.gif) ? "GIF loading..." : "GIF", r.alpha);
            }
            continue;
        }
        const uint32_t ov = r.l->prefix.empty() ? st.serverChatColor : st.playerChatColor;   // 3.53.1
        if(ov)
        {   // one colour for the whole line: the {RRGGBB} codes are left out
            std::string plain; plain.reserve(r.text.size()); ImU32 dummy;
            const char* q = r.text.c_str(); const char* qe = q + r.text.size();
            for(; q < qe; ++q) { if(*q == '{' && ChatColCode(q, qe, dummy)) { q += 7; continue; } plain += *q; }
            UI::OutlinedText(dl, fs, ImVec2(cx, y), UI::FromRGBA(ov), plain.c_str(), r.alpha);
        }
        else if(r.text.find('{') != std::string::npos) ChatColText(dl, f, fs, ImVec2(cx, y), r.col ? r.col : UI::FromRGBA(r.l->textColor), r.text, r.alpha);   // 3.39
        else UI::OutlinedText(dl, fs, ImVec2(cx, y), r.col ? r.col : UI::FromRGBA(r.l->textColor), r.text.c_str(), r.alpha);
    }
    if(open && skip > 0)   // 3.34: scrolled up: a hint + a small bar on the right
    {
        const char* hint = "scrolled up - drag down for new messages";
        float hfs = fs * 0.75f;
        UI::OutlinedText(dl, hfs, ImVec2(x, y0 + h + UI::S(6)), IM_COL32(255, 210, 90, 255), hint);
        dl->AddRectFilled(ImVec2(x + W + UI::S(2), y0), ImVec2(x + W + UI::S(6), y0 + h), IM_COL32(255, 255, 255, 50));
    }
    MP::chatDrawnH = h;
}

// ---- kill feed --------------------------------------------------------------------------
// 2.17: no animation at all. A line appears instantly and simply stays visible - no slide-in,
// no fade-off. Only the newest 5 kills are kept (MP pushes the oldest out when a 6th arrives).
static void DrawKillFeed(ImDrawList* dl)
{
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float fs0 = UI::S(28.0f), icon0 = UI::S(46.0f), gap = UI::S(8.0f);   // 5.00.04: bigger icons (were 36 px)
    ImVec2 wuv(1, 1);
    void* wtex = HUD::Texture("weapon_icons.png", &wuv);   // 5.00.04: the real GTA SA weapon icons, 8 x 6 cells (id 0..46)
    const float cx = ds.x * 0.80f;
    float y = ds.y * 0.30f;
    for(const KillEntry& k : MP::kills)
    {
        // 3.01: every kill line looks the same - [ADMIN] SENJI only has the RGB rank + name (no popup)
        const float fs = fs0, icon = icon0;
        ImVec2 ic(cx, y + icon * 0.5f);
        dl->AddRectFilled(ImVec2(ic.x - icon * 0.5f, y), ImVec2(ic.x + icon * 0.5f, y + icon), IM_COL32(0, 0, 0, 200), UI::S(4));
        if(k.weapon == 16 && !(k.airModel && MP_AirKind(k.airModel))) dl->AddRect(ImVec2(ic.x - icon * 0.5f, y), ImVec2(ic.x + icon * 0.5f, y + icon), IM_COL32(255, 150, 30, 200), UI::S(4), 0, UI::S(2));   // 5.02.41: grenade kill
        if(k.airModel && MP_AirKind(k.airModel))   // 5.00.04: died in a heli / jet / plane - crash / shot / blast / fire
            MP_DrawAirKillIcon(dl, ic, icon, MP_AirKind(k.airModel), k.weapon);
        else if(wtex && k.weapon <= 46 && k.weapon != 16 && (k.weapon < 19 || k.weapon > 21))   // 5.02.41: grenade = its own drawn icon
        {
            const int col = k.weapon % 8, row = k.weapon / 8;
            const float e = 0.004f;   // keep the neighbour cell out of the filtering
            ImVec2 a(wuv.x * (col / 8.0f + e), wuv.y * (row / 6.0f + e)), b(wuv.x * ((col + 1) / 8.0f - e), wuv.y * ((row + 1) / 6.0f - e));
            const float h = icon * 0.5f;
            dl->AddImage((ImTextureID)wtex, ImVec2(ic.x - h, ic.y - h), ImVec2(ic.x + h, ic.y + h), a, b);
        }
        else DrawWeaponIcon(dl, ic, icon * 0.9f, k.weapon);
        float ty = y + (icon - fs) * 0.5f;
        if(!k.killer.empty())
        {
            float w = UI::Font()->CalcTextSizeA(fs, FLT_MAX, 0, k.killer.c_str()).x;
            UI::NameText(dl, fs, ImVec2(ic.x - icon * 0.5f - gap - w, ty), UI::FromRGBA(k.killerColor), k.killer.c_str(), 1.0f, true, UI::NAME_FEED);
        }
        UI::NameText(dl, fs, ImVec2(ic.x + icon * 0.5f + gap, ty), UI::FromRGBA(k.victimColor), k.victim.c_str(), 1.0f, true, UI::NAME_FEED);
        y += icon + UI::S(6);
    }
}

// ---- connection status (bottom-left) ------------------------------------------------------
static void DrawStatus(ImDrawList* dl)
{
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const float fs = UI::S(24.0f);
    char buf[256];
    ImU32 col;
    int count = 0;
    for(auto& p : MP::players) if(p.active) ++count;
    switch(MP::client.GetState())
    {
        case NET_CONNECTED:
            // 2.16: server name only, the IP is never shown
        {   // 5.02.99: the lobby region we are really on (was the menu setting) + what the ping measured
            char pn[40]; MP::PingNote(pn, sizeof(pn));
            const int cr = Online::CurrentRegion();
            snprintf(buf, sizeof(buf), "MP: Connected to %s  |  %s  |  Players: %d/%d  |  Ping: %d ms%s%s",
                     MP::client.GetServerName()[0] ? MP::client.GetServerName() : "server", cr >= 0 ? g_MPRegionNames[cr] : (Online::IsConnected() ? "public lobby" : "no lobby"), MP::OnlineCount(), MP::OnlineMax(), MP::DisplayPing(), pn, MP::IsBotHosted() ? "  |  Host: " MP_BOT_NAME : (MP::IsHosting() ? "  |  Hosting" : ""));
        }
            col = IM_COL32(60, 220, 90, 255); break;
        case NET_CONNECTING:
            snprintf(buf, sizeof(buf), "MP: Connecting ...");
            col = IM_COL32(240, 200, 40, 255); break;
        default:
            snprintf(buf, sizeof(buf), "MP: Disconnected%s", MP::IsBotHosted() ? "  |  Host: " MP_BOT_NAME : (MP::IsHosting() ? "  |  Hosting" : ""));
            col = IM_COL32(230, 60, 60, 255); break;
    }
    UI::OutlinedText(dl, fs, ImVec2(UI::S(12), ds.y - fs - UI::S(10)), col, buf);
}

// ---- connected logo -----------------------------------------------------------------------
static uint64_t NowMs() { return MP_NowMs(); }
static void DrawLogo(ImDrawList* dl)
{
    if(!MP::logoStartMs) return;
    uint64_t t = NowMs() - MP::logoStartMs;
    if(t >= LOGO_TOTAL_MS) { MP::logoStartMs = 0; return; }
    const uint64_t fadeStart = LOGO_TOTAL_MS - LOGO_FADE_TICKS * LOGO_TICK_MS;
    float alpha = 1.0f;
    if(t > fadeStart)
    {
        // step the fade in whole ticks: 20 ticks -> 20 alpha steps
        int tick = (int)((t - fadeStart) / LOGO_TICK_MS);
        alpha = 1.0f - (float)tick / (float)LOGO_FADE_TICKS;
    }
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    EnsureLogo();
    if(s_pLogo)
    {
        float maxW = ds.x * 0.60f, maxH = ds.y * 0.40f;
        float sc = fminf(maxW / s_LogoSize.x, maxH / s_LogoSize.y);
        ImVec2 sz(s_LogoSize.x * sc, s_LogoSize.y * sc);
        ImVec2 p0((ds.x - sz.x) * 0.5f, (ds.y - sz.y) * 0.5f);
        dl->AddImage((ImTextureID)s_pLogo, p0, ImVec2(p0.x + sz.x, p0.y + sz.y), ImVec2(0, 0), s_LogoUV, IM_COL32(255, 255, 255, (int)(255 * alpha)));
    }
    else
    {
        const char* txt = "CONNECTED";
        float fs = UI::S(110);
        ImVec2 ts = UI::Font()->CalcTextSizeA(fs, FLT_MAX, 0, txt);
        UI::OutlinedText(dl, fs, ImVec2((ds.x - ts.x) * 0.5f, (ds.y - ts.y) * 0.5f), IM_COL32(46, 180, 70, (int)(255 * alpha)), txt, alpha);
    }
}

// ---- 3.60: global_click.mp3 - a click for every button of the mod (like the MO launcher UI) -------
static char s_szGlobalClick[512];
static bool s_bGlobalClick = false;
bool HUD::HasGlobalClick()
{
    static uint64_t s_next = 0;
    const uint64_t now = (uint64_t)(ImGui::GetTime() * 1000.0);
    if(now >= s_next || now + 10000 < s_next)
    {
        s_next = now + 3000;   // look for the file again every 3 s (it can be pasted while playing)
        const char* d = MP::DataDir();
        s_bGlobalClick = false;
        if(d && d[0])
        {
            snprintf(s_szGlobalClick, sizeof(s_szGlobalClick), "%s/global_click.mp3", d); s_bGlobalClick = access(s_szGlobalClick, R_OK) == 0;
            if(!s_bGlobalClick)
            {   // 4.00.2: any case / extension: "Global_click.mp3", "GLOBAL_CLICK.MP3", "global_click.mp3.mp3", ".wav", ".ogg" ...
                DIR* dir = opendir(d);
                if(dir)
                {
                    struct dirent* e;
                    while((e = readdir(dir)) != nullptr)
                        if(!strncasecmp(e->d_name, "global_click", 12) || !strncasecmp(e->d_name, "global click", 12) || !strncasecmp(e->d_name, "globalclick", 11))
                        { snprintf(s_szGlobalClick, sizeof(s_szGlobalClick), "%s/%s", d, e->d_name); s_bGlobalClick = access(s_szGlobalClick, R_OK) == 0; if(s_bGlobalClick) break; }
                    closedir(dir);
                }
            }
        }
    }
    return s_bGlobalClick;
}
static void GlobalClickTick()
{
    ImGuiContext& g = *GImGui;
    // a button / tab / checkbox / slider was just pressed this frame (not a window being dragged)
    if(!g.ActiveIdIsJustActivated || !g.ActiveId || g.MovingWindow || g.ActiveIdSource == ImGuiInputSource_Keyboard) return;
    if(!HUD::HasGlobalClick()) return;
    Sound::PlayUi(s_szGlobalClick, 1.0f);
}

// ---- frame ----------------------------------------------------------------------------------
static void PublishHitRects();   // 2.22
void PadDrawCursor();   // main.cpp
// 4.13.4: the game's loading screen while a main menu Multiplayer load runs: MP's launcher-styled panel
// instead of the splash pictures. false = not drawn (the game draws its own).
bool HUD::RenderLoading(float pct)
{
    // 4.13.5: the first init may happen here (Multiplayer tapped on the title menu: no in-game frame yet)
    if(!RsGlobal || RsGlobal->maximumWidth < 64 || RsGlobal->maximumHeight < 64) return false;
    if(!s_bInit && !Init()) return false;
    ImGuiContext* g = ImGui::GetCurrentContext();
    if(!g || g->WithinFrameScope) return false;
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)RsGlobal->maximumWidth, (float)RsGlobal->maximumHeight);
    ImGui_ImplRenderWare_NewFrame();
    if(io.DeltaTime <= 0.0f) io.DeltaTime = 1.0f / 30.0f;
    ImGui::NewFrame();
    MP::DrawMenuLoading(ImGui::GetBackgroundDrawList(), pct, true);
    ImGui::EndFrame();
    ImGui::Render();
    ImGui_ImplRenderWare_RenderDrawData(ImGui::GetDrawData());
    return true;
}

void HUD::Render()
{
    if(!s_bInit && !Init()) return;

    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)RsGlobal->maximumWidth, (float)RsGlobal->maximumHeight);
    FontsUpdate();   // 3.52 / 3.53: a new language = its characters (and phone font) in a new atlas, built in the background
    ImGui_ImplRenderWare_NewFrame();
    ImGui::NewFrame();

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    MP::DrawMenuMpBack(dl);   // 4.13.4: main menu Multiplayer: the black server-select screen (under the launcher)
    if(!Game::IsPaused())
    {
        // 2.19 join screen: full black slide overlay (under the chat + title logo)
        float ox0, ox1; bool overlay = MP::JoinOverlay(ox0, ox1);
        // 4.12.1: no cinema bars / dip to black on the cinematic connection camera any more (one continuous move)
        if(overlay) dl->AddRectFilled(ImVec2(ox0 * io.DisplaySize.x, 0), ImVec2(ox1 * io.DisplaySize.x, io.DisplaySize.y), IM_COL32(0, 0, 0, 255));
        // 4.05: the 4.04 "CONNECTING TO SERVER" box is gone - the main "Please Wait, Loading Server Data" window shows it
        MP::DrawDefaultTitle(dl);   // 3.53.1: the Broker MQQ title, also over the black join screen
        // 2.35: launcher open = nothing of the HUD behind it (tags, chat, kill feed, status)
        const bool launcher = FloatMenu::IsModal();
        if(!launcher)
        {
            if(MP::IsConnected() && !overlay && !MP::JoinScreenActive()) DrawNameTags(dl);   // 2.19.1: no tags (not even yours) on the join view
            if(MP::settings.showChat && !MP::DzConnScreenShown()) DrawChat(dl);   // 4.05.2: not over the Day Z connection screen
            if(MP::IsConnected() && !overlay) DrawVoiceList(dl);   // 3.11
            if(MP::settings.showKillFeed && MP::IsConnected()) DrawKillFeed(dl);   // 2.35: not after leaving
            (void)&DrawStatus;   // 3.34: the "MP: Connected to ..." status line is gone (it showed the server, region, players, ping and host)
        }
        DrawLogo(ImGui::GetForegroundDrawList());
        FloatMenu::Render();
        VKeyboard::Render();
    }
    MP::DrawMenuMpFront();   // 4.13.4: its 6 s loading panel / [Servers] card / the main menu tile (no SAUtils)
    PadDrawCursor();   // 3.39.2: controller cursor
    GlobalClickTick();   // 3.60

    ImGui::EndFrame();
    PublishHitRects();   // 2.22
    ImGui::Render();
    ImGui_ImplRenderWare_RenderDrawData(ImGui::GetDrawData());
}

// 4.13.24: the neon title menu, drawn from the game's menu pass (MobileMenu::Render). Only the menu, the floating
// menu and the keyboard - 4.13.23 drew the whole HUD::Render there, and the in-game HUD parts (name tags, chat, radar,
// world reads) ran before any game was loaded, which closed the game.
// 4.13.26: the title frame is guarded. 4.13.25 closed the game on the first neon frame with no crash log; now a
// crash (SIGSEGV / SIGBUS / SIGABRT / SIGILL / SIGFPE) inside it is caught: MP writes the step and the address to
// mp_log.txt, the neon title menu is turned off for this run and the game's own menu is drawn - the game stays open.
// The first frames also write a line per step, so a hard kill (no signal) still shows how far it got.
namespace
{
    sigjmp_buf          s_TitleJmp;
    volatile sig_atomic_t s_bTitleArmed = 0, s_nTitleSig = 0;
    pthread_t           s_TitleThread;
    volatile const char* s_szTitleStep = "start";
    volatile uintptr_t  s_nTitlePc = 0, s_nTitleAddr = 0, s_nTitleLr = 0;
    int                 s_nTitleFrames = 0;
    bool                s_bTitleBroken = false;
    const int           kTitleSigs[] = { SIGSEGV, SIGBUS, SIGABRT, SIGILL, SIGFPE };
    struct sigaction    s_TitleOld[5];
    void TitleFault(int sig, siginfo_t* si, void* ucv)
    {
        if(s_bTitleArmed && pthread_equal(pthread_self(), s_TitleThread))   // only the menu thread's own crash
        {
            s_bTitleArmed = 0; s_nTitleSig = sig; s_nTitleAddr = si ? (uintptr_t)si->si_addr : 0;
            ucontext_t* uc = (ucontext_t*)ucv;
          #if defined(__aarch64__)
            if(uc) { s_nTitlePc = (uintptr_t)uc->uc_mcontext.pc; s_nTitleLr = (uintptr_t)uc->uc_mcontext.regs[30]; }
          #elif defined(__arm__)
            if(uc) { s_nTitlePc = (uintptr_t)uc->uc_mcontext.arm_pc; s_nTitleLr = (uintptr_t)uc->uc_mcontext.arm_lr; }
          #endif
            siglongjmp(s_TitleJmp, 1);
        }
        for(int i = 0; i < 5; ++i) if(kTitleSigs[i] == sig)
        {   // not in the title frame: whoever was there before (AML's crash log, the system)
            struct sigaction* o = &s_TitleOld[i];
            if(o->sa_flags & SA_SIGINFO) { if(o->sa_sigaction) { o->sa_sigaction(sig, si, ucv); return; } }
            else if(o->sa_handler != SIG_DFL && o->sa_handler != SIG_IGN) { o->sa_handler(sig); return; }
        }
        signal(sig, SIG_DFL); raise(sig);
    }
    void TitleArm()
    {
        struct sigaction sa; memset(&sa, 0, sizeof(sa));
        sa.sa_sigaction = TitleFault; sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER; sigemptyset(&sa.sa_mask);
        for(int i = 0; i < 5; ++i) sigaction(kTitleSigs[i], &sa, &s_TitleOld[i]);
        s_TitleThread = pthread_self();
        s_bTitleArmed = 1;
    }
    void TitleDisarm()
    {
        s_bTitleArmed = 0;
        for(int i = 0; i < 5; ++i) sigaction(kTitleSigs[i], &s_TitleOld[i], nullptr);
    }
    void TitleWhere(uintptr_t a, char* o, size_t n)
    {
        Dl_info di; memset(&di, 0, sizeof(di));
        if(a && dladdr((void*)a, &di) && di.dli_fname)
        {
            const char* b = strrchr(di.dli_fname, '/'); b = b ? b + 1 : di.dli_fname;
            if(di.dli_sname && di.dli_saddr) snprintf(o, n, "%s + 0x%lX (%s + %lu)", b, (unsigned long)(a - (uintptr_t)di.dli_fbase), di.dli_sname, (unsigned long)(a - (uintptr_t)di.dli_saddr));
            else snprintf(o, n, "%s + 0x%lX", b, (unsigned long)(a - (uintptr_t)di.dli_fbase));
        }
        else snprintf(o, n, "0x%lX", (unsigned long)a);
    }
    void TitleErrLog(void*, const char* fmt, ...) { char b[256]; va_list v; va_start(v, fmt); vsnprintf(b, sizeof(b), fmt, v); va_end(v); logger->Info("Neon title frame recover: %s", b); }
}
void UI::TitleStep(const char* s)
{
    s_szTitleStep = s;
    if(s_nTitleFrames <= 2) logger->Info("Neon title frame %d: %s", s_nTitleFrames, s);   // flushed to mp_log.txt
}
bool HUD::TitleMenuBroken() { return s_bTitleBroken; }
// 5.01.08: neon_mode.txt put (back) in the MP folder: the title menu is tried again (the crash guard still catches a
// crash, at most 3 tries a run)
bool HUD::TitleMenuRetry()
{
    static int s_nTries = 0;
    if(!s_bTitleBroken) return true;
    if(s_nTries >= 3) return false;
    ++s_nTries; s_bTitleBroken = false;
    logger->Info("Neon menu: the title menu crashed before - trying it again (%d/3)", s_nTries);
    return true;
}
static void TitleFrameBody(ImGuiIO& io)
{
    UI::TitleStep("fonts");
    FontsUpdate();
    UI::TitleStep("font texture + new frame");
    ImGui_ImplRenderWare_NewFrame();
    if(io.DeltaTime <= 0.0f) io.DeltaTime = 1.0f / 30.0f;
    ImGui::NewFrame();
    UI::TitleStep("neon menu");
    MP::DrawMenuMpFront();
    UI::TitleStep("floating menu");
    if(FloatMenu::IsModal() || FloatMenu::IsOpen()) FloatMenu::Render();
    UI::TitleStep("keyboard");
    VKeyboard::Render();
    GlobalClickTick();
    UI::TitleStep("end frame");
    ImGui::EndFrame();
    PublishHitRects();
    UI::TitleStep("render");
    ImGui::Render();
    ImGui_ImplRenderWare_RenderDrawData(ImGui::GetDrawData());
    UI::TitleStep("done");
}
bool HUD::RenderTitleMenu()
{
    if(s_bTitleBroken) return false;
    if(!RsGlobal || RsGlobal->maximumWidth < 64 || RsGlobal->maximumHeight < 64) return false;
    ++s_nTitleFrames;
    if(!s_bInit)
    {
        UI::TitleStep("init");
        if(!Init()) return false;
    }
    ImGuiContext* g = ImGui::GetCurrentContext();
    if(!g || g->WithinFrameScope) return false;
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)RsGlobal->maximumWidth, (float)RsGlobal->maximumHeight);
    if(sigsetjmp(s_TitleJmp, 0) == 0)
    {
        TitleArm();
        TitleFrameBody(io);
        TitleDisarm();
        return true;
    }
    // crashed inside the title frame
    TitleDisarm();
    s_bTitleBroken = true;
    char pc[160], lr[160]; TitleWhere(s_nTitlePc, pc, sizeof(pc)); TitleWhere(s_nTitleLr, lr, sizeof(lr));
    logger->Error("Neon title frame CRASHED (signal %d, step \"%s\", frame %d, fault address 0x%lX)", (int)s_nTitleSig, (const char*)s_szTitleStep, s_nTitleFrames, (unsigned long)s_nTitleAddr);
    logger->Error("  pc: %s", pc);
    logger->Error("  lr: %s", lr);
    logger->Error("The neon title menu is off for this run - the game's own menu is shown. Please send this mp_log.txt.");
    if(GImGui && GImGui->WithinFrameScope)
    {   // close what the crashed frame left open, so the next frames (in game) work
        ImGui::ErrorCheckEndFrameRecover(TitleErrLog, nullptr);
        ImGui::EndFrame();
    }
    return false;
}

// 4.13.35: the same guard for MP's native (PCMenu-style) title painting from MobileMenu::Render. A crash inside fn
// is caught and logged with the step + address; the caller turns the native title off for this run.
bool HUD::GuardedNative(const char* what, void (*fn)(void*), void* arg)
{
    if(s_bTitleBroken || !fn) return false;
    s_szTitleStep = what;
    if(sigsetjmp(s_TitleJmp, 0) == 0)
    {
        TitleArm();
        fn(arg);
        TitleDisarm();
        return true;
    }
    TitleDisarm();
    s_bTitleBroken = true;
    char pc[160], lr[160]; TitleWhere(s_nTitlePc, pc, sizeof(pc)); TitleWhere(s_nTitleLr, lr, sizeof(lr));
    logger->Error("Neon title (native) CRASHED (signal %d, step \"%s\", fault address 0x%lX)", (int)s_nTitleSig, (const char*)s_szTitleStep, (unsigned long)s_nTitleAddr);
    logger->Error("  pc: %s", pc);
    logger->Error("  lr: %s", lr);
    logger->Error("The neon title menu is off for this run - the [Multiplayer] button is shown instead. Please send this mp_log.txt.");
    return false;
}

// 3.34: pause-menu map layers. The game's map screen does not go through Render2dStuff, so this is
// its own tiny ImGui frame (only draw lists, no windows - nothing here takes touches).
bool HUD::RenderMenuMapLayer(int layer, const void* labelsV, int n)
{
    if(!s_bInit) return false;
    ImGuiContext* g = ImGui::GetCurrentContext();
    if(!g || g->WithinFrameScope) return false;
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)RsGlobal->maximumWidth, (float)RsGlobal->maximumHeight);
    ImGui_ImplRenderWare_NewFrame();
    if(io.DeltaTime <= 0.0f) io.DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    bool drew = false;
    if(layer == 0) drew = MP::DrawMenuMapBackground(dl);
    else if(labelsV && n > 0)
    {   // names: one fixed size (the zoom only moves them), outlined like the HUD name tags
        const Game::MapLabel* L = (const Game::MapLabel*)labelsV;
        const float fs = UI::S(15.0f);
        for(int i = 0; i < n; ++i)
        {
            ImVec2 ts = UI::Font()->CalcTextSizeA(fs, FLT_MAX, 0, L[i].name);
            ImVec2 p(floorf(L[i].sx - ts.x * 0.5f), floorf(L[i].sy - UI::S(13) - ts.y));
            uint32_t c = L[i].rgba;
            ImU32 col = IM_COL32((c >> 24) & 0xFF, (c >> 16) & 0xFF, (c >> 8) & 0xFF, 255);
            for(int k = 0; k < 4; ++k)
            {
                const float ox = (k & 1) ? 1.5f : -1.5f, oy = (k & 2) ? 1.5f : -1.5f;
                dl->AddText(UI::Font(), fs, ImVec2(p.x + ox, p.y + oy), IM_COL32(0, 0, 0, 230), L[i].name);
            }
            dl->AddText(UI::Font(), fs, p, col, L[i].name);
        }
        drew = true;
    }
    ImGui::EndFrame();
    ImGui::Render();
    if(drew) ImGui_ImplRenderWare_RenderDrawData(ImGui::GetDrawData());
    return drew;
}

// Touch routing: returns true if the touch at (x,y) is over an interactive MP window.
// 2.22: called from the touch (Java) thread, so it never reads ImGui's live window list - the
// game thread publishes a small snapshot of the clickable window rects after every frame.
static std::mutex          s_HitMx;
static std::vector<ImRect> s_HitRects;
static void PublishHitRects()
{
    static std::vector<ImRect> tmp;
    tmp.clear();
    ImGuiContext* g = ImGui::GetCurrentContext();
    for(ImGuiWindow* w : g->Windows)
    {
        if(!w->WasActive || w->Hidden) continue;
        if(w->Flags & ImGuiWindowFlags_NoMouseInputs) continue;
        if(w->Flags & ImGuiWindowFlags_Tooltip) continue;
        if(strncmp(w->Name, "Debug##", 7) == 0) continue;
        tmp.push_back(w->Rect());
    }
    std::lock_guard<std::mutex> lk(s_HitMx);
    s_HitRects.swap(tmp);
}
bool MP_GizmoWantsTouch(float x, float y);
bool HUD::WantsTouch(float x, float y)
{
    if(!s_bInit) return false;
    if(VKeyboard::IsOpen()) return true;
    if(FloatMenu::IsModal()) return true;   // 2.26: full-screen launcher: nothing behind it gets the touch
    if(MP_GizmoWantsTouch(x, y)) return true;   // 4.13.15: the map editor's handles (mp_hostmap.inc)
    std::lock_guard<std::mutex> lk(s_HitMx);
    for(const ImRect& r : s_HitRects) if(r.Contains(ImVec2(x, y))) return true;
    return false;
}
