#include "ManualView.h"

#include "ManualModel.h"   // the manual parsed, and its search: shared with the web window

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

// ReaImGui bindings — declarations only; REAIMGUIAPI_IMPLEMENT lives in
// SettingsScreen.cpp (one TU materialises the lazy-resolved function storage).
#include "reaper_imgui_functions.h"

// The window that set these is gone (MixerWindow.cpp); nothing draws this pane
// any more, and it goes with the next step.
ImGui_Font* reasixty_uiSansFont() { return nullptr; }
ImGui_Font* reasixty_uiBoldFont() { return nullptr; }
ImGui_Font* reasixty_uiMonoFont() { return nullptr; }
double      reasixty_uiFontPx()   { return 14.0; }

// Opens a URL in the user's browser (defined in main.cpp). Used for inline
// [text](url) links.
void reasixty_openUrl(const char* url);

namespace uf8 {

using namespace uf8::manual;

namespace {

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------

constexpr int kCodeColour = 0xE6A45CFF;  // warm amber — reads on dark + light
constexpr int kLinkColour = 0x4AA3FFFF;  // blue
constexpr int kHitColour  = 0xF2C84BFF;  // yellow — search-term highlight

// Active manual-search terms (lowercased), set each frame by ManualView::draw.
// drawTok highlights any body token that contains one of them, so the matched
// words light up in the chapter text on the right, where they are readable.
std::vector<std::string> g_searchTerms;

static bool tokenIsSearchHit(const std::string& text)
{
    return isSearchHit(text, g_searchTerms);
}

ImGui_Font* fontFor(uint8_t style)
{
    ImGui_Font* sans = reasixty_uiSansFont();
    if (style == S_CODE) { ImGui_Font* f = reasixty_uiMonoFont(); return f ? f : sans; }
    if (style == S_BOLD) { ImGui_Font* f = reasixty_uiBoldFont(); return f ? f : sans; }
    return sans;
}

void drawTok(ImGui_Context* ctx, const Tok& t)
{
    if (tokenIsSearchHit(t.text)) {
        ImGui_TextColored(ctx, kHitColour, t.text.c_str());
        if (t.style == S_LINK && ImGui_IsItemClicked(ctx, nullptr)
            && !t.href.empty())
            reasixty_openUrl(t.href.c_str());
        return;
    }
    if (t.style == S_LINK) {
        ImGui_TextColored(ctx, kLinkColour, t.text.c_str());
        if (ImGui_IsItemClicked(ctx, nullptr) && !t.href.empty())
            reasixty_openUrl(t.href.c_str());
    } else if (t.style == S_CODE) {
        ImGui_TextColored(ctx, kCodeColour, t.text.c_str());
    } else {
        ImGui_Text(ctx, t.text.c_str());
    }
}

// Width of a token's text under its own font.
double tokWidth(ImGui_Context* ctx, const Tok& t, double basePx)
{
    ImGui_Font* f = fontFor(t.style);
    if (f) ImGui_PushFont(ctx, f, basePx);
    double w = 0, h = 0;
    ImGui_CalcTextSize(ctx, t.text.c_str(), &w, &h, nullptr, nullptr);
    if (f) ImGui_PopFont(ctx);
    return w;
}

// Lay out inline tokens with manual word-wrapping. ImGui's cursor sits at the
// next line's start after each item, so we use the classic "decide after the
// item is drawn" idiom (Dear ImGui demo): draw token n, then measure whether
// token n+1 still fits before the content edge and, if so, SameLine() it onto
// the current line with our own inter-word gap.
void renderInline(ImGui_Context* ctx, const std::vector<Tok>& toks,
                  double basePx)
{
    if (toks.empty()) { ImGui_Text(ctx, ""); return; }

    // Right edge in screen space, derived cell-awarely: GetContentRegionAvail
    // reports the *column* width inside a table cell (window-level queries
    // would give the whole body and the cell text would never wrap). The
    // cursor is at the line start on entry, so avail == full line width in
    // both the body and a cell. GetCursorScreenPos matches GetItemRectMax's
    // screen-space basis.
    double availX = 0, availY = 0;
    ImGui_GetContentRegionAvail(ctx, &availX, &availY);
    double curSX = 0, curSY = 0;
    ImGui_GetCursorScreenPos(ctx, &curSX, &curSY);
    const double visibleX2 = curSX + availX;   // screen-space right edge

    ImGui_Font* sans = reasixty_uiSansFont();
    double spaceW = 0, sh = 0;
    if (sans) ImGui_PushFont(ctx, sans, basePx);
    ImGui_CalcTextSize(ctx, " ", &spaceW, &sh, nullptr, nullptr);
    if (sans) ImGui_PopFont(ctx);

    const size_t n = toks.size();
    for (size_t i = 0; i < n; ++i) {
        ImGui_Font* f = fontFor(toks[i].style);
        if (f) ImGui_PushFont(ctx, f, basePx);
        drawTok(ctx, toks[i]);
        if (f) ImGui_PopFont(ctx);

        if (i + 1 < n) {
            double gap = toks[i + 1].spaceBefore ? spaceW : 0.0;
            double wNext = tokWidth(ctx, toks[i + 1], basePx);
            double itemX2 = 0, itemY2 = 0;
            ImGui_GetItemRectMax(ctx, &itemX2, &itemY2);
            if (itemX2 + gap + wNext < visibleX2)
                ImGui_SameLine(ctx, nullptr, &gap);
            // else: leave the default line break so token i+1 wraps.
        }
    }
}

void renderHeading(ImGui_Context* ctx, const Block& b, double basePx)
{
    double mult = (b.type == B_H1) ? 1.5 : (b.type == B_H2) ? 1.22 : 1.06;
    ImGui_Font* bold = reasixty_uiBoldFont();
    ImGui_Font* use = bold ? bold : reasixty_uiSansFont();
    if (b.type != B_H1) { double pad = basePx * 0.5; ImGui_Dummy(ctx, 0.0, pad); }
    if (use) ImGui_PushFont(ctx, use, basePx * mult);
    ImGui_Text(ctx, plainText(b.inl).c_str());
    if (use) ImGui_PopFont(ctx);
    if (b.type != B_H3) ImGui_Separator(ctx);
}

void renderTable(ImGui_Context* ctx, const Block& b, int blockIdx,
                 double basePx)
{
    int ncols = 0;
    for (const auto& row : b.rows)
        ncols = (static_cast<int>(row.size()) > ncols)
                    ? static_cast<int>(row.size()) : ncols;
    if (ncols == 0) return;

    char id[32];
    snprintf(id, sizeof(id), "##man_tbl_%d", blockIdx);
    int flags = ImGui_TableFlags_Borders | ImGui_TableFlags_RowBg
              | ImGui_TableFlags_SizingStretchProp;
    if (!ImGui_BeginTable(ctx, id, ncols, &flags, nullptr, nullptr, nullptr))
        return;
    int colFlags = ImGui_TableColumnFlags_WidthStretch;
    for (int c = 0; c < ncols; ++c) {
        char cn[16]; snprintf(cn, sizeof(cn), "c%d", c);
        ImGui_TableSetupColumn(ctx, cn, &colFlags, nullptr, nullptr);
    }
    for (size_t r = 0; r < b.rows.size(); ++r) {
        ImGui_TableNextRow(ctx, nullptr, nullptr);
        const bool header = (r == 0);
        ImGui_Font* bold = reasixty_uiBoldFont();
        for (int c = 0; c < ncols; ++c) {
            ImGui_TableNextColumn(ctx);
            if (c >= static_cast<int>(b.rows[r].size())) continue;
            if (header && bold) ImGui_PushFont(ctx, bold, basePx);
            renderInline(ctx, b.rows[r][c], basePx);
            if (header && bold) ImGui_PopFont(ctx);
        }
    }
    ImGui_EndTable(ctx);
    ImGui_Dummy(ctx, 0.0, basePx * 0.4);
}

void renderListItem(ImGui_Context* ctx, const Block& b, double basePx)
{
    double indent = basePx * 1.4 * (b.level + 1);
    ImGui_Indent(ctx, &indent);
    ImGui_Text(ctx, b.marker.c_str());
    double gap = basePx * 0.4;
    ImGui_SameLine(ctx, nullptr, &gap);
    renderInline(ctx, b.inl, basePx);
    ImGui_Unindent(ctx, &indent);
}

} // namespace

// Flatten a block's visible text (paragraph/heading inline tokens + table
void ManualView::draw(ImGui_Context* ctx)
{
    const Model& m = model();
    const double basePx = reasixty_uiFontPx();

    // Persisted-across-frames navigation state.
    static int selectedChapter = 0;
    static int pendingScrollBlock = -1;
    if (selectedChapter >= static_cast<int>(m.chapters.size()))
        selectedChapter = 0;
    if (m.chapters.empty()) { ImGui_Text(ctx, "Manual unavailable."); return; }

    // ---- Left navigation rail ---------------------------------------------
    double navW = basePx * 18.0;     // ~ chapter-title width
    int navFlags = ImGui_ChildFlags_Borders;
    if (ImGui_BeginChild(ctx, "##man_nav", &navW, nullptr, &navFlags, nullptr)) {
        if (!m.version.empty()) {
            std::string v = "Manual " + m.version;
            ImGui_TextDisabled(ctx, v.c_str());
        }

        // ---- Search box: filters to a flat hit list across all chapters ----
        static char searchBuf[128] = {0};
        ImGui_PushItemWidth(ctx, -1.0);
        ImGui_InputTextWithHint(ctx, "##man_search", "Search the manual…",
                                searchBuf, sizeof(searchBuf),
                                nullptr, nullptr);
        ImGui_PopItemWidth(ctx);
        ImGui_Separator(ctx);

        const std::vector<std::string> terms =
            searchTerms(std::string(searchBuf));
        g_searchTerms = terms;   // the body renderer highlights these
        if (!terms.empty()) {
            // Readable result list: every chapter that contains ALL the terms
            // (anywhere in it). Click a chapter → the right pane shows it,
            // scrolled to the first match, with the terms highlighted in the
            // text. The query stays active so the highlight persists.
            int hits = 0;
            for (const Hit& h : search(m, terms)) {
                const int ci = h.chapter;
                const Chapter& c = m.chapters[ci];
                bool sel = (ci == selectedChapter);
                char lbl[256];
                snprintf(lbl, sizeof(lbl), "%s##man_hit_%d", c.title.c_str(), ci);
                if (ImGui_Selectable(ctx, lbl, &sel, nullptr, nullptr, nullptr)) {
                    selectedChapter    = ci;
                    pendingScrollBlock = h.firstBlock;
                }
                ++hits;
            }
            if (hits == 0) ImGui_TextDisabled(ctx, "No matches.");
        } else {
            for (int ci = 0; ci < static_cast<int>(m.chapters.size()); ++ci) {
                const Chapter& c = m.chapters[ci];
                bool sel = (ci == selectedChapter);
                char lbl[256];
                snprintf(lbl, sizeof(lbl), "%s##man_ch_%d", c.title.c_str(), ci);
                if (ImGui_Selectable(ctx, lbl, &sel, nullptr, nullptr, nullptr)) {
                    selectedChapter = ci;
                    pendingScrollBlock = c.blockStart;
                }
                if (ci == selectedChapter && !c.sections.empty()) {
                    double ind = basePx * 1.0;
                    ImGui_Indent(ctx, &ind);
                    for (size_t si = 0; si < c.sections.size(); ++si) {
                        const SectionRef& s = c.sections[si];
                        bool ssel = false;
                        char slbl[300];
                        snprintf(slbl, sizeof(slbl), "%s##man_sec_%d_%zu",
                                 s.title.c_str(), ci, si);
                        if (ImGui_Selectable(ctx, slbl, &ssel, nullptr,
                                             nullptr, nullptr)) {
                            pendingScrollBlock = s.blockIdx;
                        }
                    }
                    ImGui_Unindent(ctx, &ind);
                }
            }
        }
    }
    ImGui_EndChild(ctx);

    ImGui_SameLine(ctx, nullptr, nullptr);

    // ---- Right body --------------------------------------------------------
    int bodyFlags = ImGui_ChildFlags_Borders;
    if (ImGui_BeginChild(ctx, "##man_body", nullptr, nullptr, &bodyFlags,
                         nullptr)) {
        double pad = basePx * 0.6;
        ImGui_Indent(ctx, &pad);
        const Chapter& c = m.chapters[selectedChapter];
        for (int bi = c.blockStart; bi < c.blockEnd; ++bi) {
            const Block& b = m.blocks[bi];
            // Anchor-scroll: remember where the target block STARTS. Scrolling
            // after it is drawn (SetScrollHereY) aimed at its last item, the
            // separator under a heading, and left the title just above the
            // visible area. GetCursorPosY is content-relative, so it is the
            // scroll position that puts the block's top at the top.
            const bool scrollHere = (bi == pendingScrollBlock);
            const double blockTopY = scrollHere ? ImGui_GetCursorPosY(ctx) : 0.0;
            switch (b.type) {
                case B_H1: case B_H2: case B_H3:
                    renderHeading(ctx, b, basePx); break;
                case B_PARA:
                    renderInline(ctx, b.inl, basePx); break;
                case B_BULLET: case B_NUM:
                    renderListItem(ctx, b, basePx); break;
                case B_TABLE:
                    renderTable(ctx, b, bi, basePx); break;
                case B_RULE:
                    ImGui_Separator(ctx); break;
                case B_SPACER:
                    ImGui_Dummy(ctx, 0.0, basePx * 0.4); break;
            }
            if (scrollHere) {
                ImGui_SetScrollY(ctx, blockTopY);
                pendingScrollBlock = -1;
            }
        }
        ImGui_Unindent(ctx, &pad);
    }
    ImGui_EndChild(ctx);
}

} // namespace uf8
