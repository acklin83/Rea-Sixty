// The Manual pane of the web settings window: the chapters on the left with the
// search field, the chosen chapter on the right. What the ImGui pane showed
// (ManualView::draw, last in 4b4c03ff), from the same parsed manual and the
// same search (ManualModel.h).
//
// The page gets the chapter as blocks of runs (a run = words of one style) and
// draws them; it decides nothing. Which words a search lights is marked here.
#include "WebUiModel.h"

#include "../ManualModel.h"

#include <cstdlib>
#include <string>
#include <vector>

void reasixty_openUrl(const char* url);

namespace uf8::webui {

namespace {

using namespace uf8::manual;

// What the pane remembers, as the ImGui pane does between frames.
int         g_chapter = 0;
std::string g_query;
// Where the page is to scroll, and a count that goes up with every request so
// the page scrolls once per request.
int g_scrollBlock = 0;
int g_scrollGen   = 0;
// The shown chapter as JSON. A chapter is thousands of words and the state is
// asked for thirty times a second: built when the chapter or the search changes.
std::string g_bodyKey, g_body;

void scrollTo(int block)
{
    g_scrollBlock = block;
    ++g_scrollGen;
}

// Words of one style, one link and one search state as a single run. `sp`:
// white space stood before it.
void writeRuns(Json& o, const std::vector<Tok>& toks, const std::vector<std::string>& terms)
{
    o.arr();
    std::string text, href;
    int         style = S_PLAIN;
    bool        hit = false, space = false, have = false;
    auto flush = [&] {
        if (!have) return;
        o.obj().kv("t", text).kv("s", style).kv("h", hit).kv("sp", space);
        if (!href.empty()) o.kv("href", href);
        o.endObj();
        have = false;
    };
    bool first = true;
    for (const Tok& t : toks) {
        const bool h      = isSearchHit(t.text, terms);
        const bool before = t.spaceBefore && !first;
        first = false;
        if (have && style == t.style && href == t.href && hit == h) {
            if (before) text += ' ';
            text += t.text;
            continue;
        }
        flush();
        text  = t.text;
        href  = t.href;
        style = t.style;
        hit   = h;
        space = before;
        have  = true;
    }
    flush();
    o.endArr();
}

const char* blockKind(uint8_t type)
{
    switch (type) {
        case B_H1:     return "h1";
        case B_H2:     return "h2";
        case B_H3:     return "h3";
        case B_BULLET:
        case B_NUM:    return "li";
        case B_TABLE:  return "table";
        case B_RULE:   return "hr";
        case B_SPACER: return "gap";
        default:       return "p";
    }
}

const std::string& chapterBody(const Model& m, const std::vector<std::string>& terms)
{
    const std::string key = std::to_string(g_chapter) + "|" + g_query;
    if (key == g_bodyKey && !g_body.empty()) return g_body;
    g_bodyKey = key;
    Json o;
    o.arr();
    const Chapter& c = m.chapters[static_cast<size_t>(g_chapter)];
    for (int bi = c.blockStart; bi < c.blockEnd; ++bi) {
        const Block& b = m.blocks[static_cast<size_t>(bi)];
        o.obj().kv("i", bi).kv("k", blockKind(b.type));
        if (b.type == B_BULLET || b.type == B_NUM) o.kv("level", b.level).kv("marker", b.marker);
        if (b.type == B_TABLE) {
            o.key("rows").arr();
            for (const auto& row : b.rows) {
                o.arr();
                for (const auto& col : row) writeRuns(o, col, terms);
                o.endArr();
            }
            o.endArr();
        } else if (b.type != B_RULE && b.type != B_SPACER) {
            o.key("runs");
            writeRuns(o, b.inl, terms);
        }
        o.endObj();
    }
    o.endArr();
    g_body = o.text();
    return g_body;
}

void state(Json& o)
{
    const Model& m = model();
    o.obj();
    if (m.chapters.empty()) {
        o.kv("unavailable", true).endObj();
        return;
    }
    if (g_chapter < 0 || g_chapter >= static_cast<int>(m.chapters.size())) g_chapter = 0;
    const std::vector<std::string> terms = searchTerms(g_query);

    o.kv("version", m.version.empty() ? std::string() : "Manual " + m.version);
    o.kv("query", g_query);
    // The list on the left: with a search, every chapter that holds all its
    // terms; without one, every chapter, the chosen one with its sections.
    o.key("toc").arr();
    if (!terms.empty()) {
        for (const Hit& h : search(m, terms)) {
            const Chapter& c = m.chapters[static_cast<size_t>(h.chapter)];
            o.obj().kv("title", c.title).kv("chapter", h.chapter).kv("on", h.chapter == g_chapter).endObj();
        }
    } else {
        for (int ci = 0; ci < static_cast<int>(m.chapters.size()); ++ci) {
            const Chapter& c = m.chapters[static_cast<size_t>(ci)];
            o.obj().kv("title", c.title).kv("chapter", ci).kv("on", ci == g_chapter);
            if (ci == g_chapter && !c.sections.empty()) {
                o.key("sections").arr();
                for (const SectionRef& s : c.sections) o.obj().kv("title", s.title).kv("block", s.blockIdx).endObj();
                o.endArr();
            }
            o.endObj();
        }
    }
    o.endArr();
    o.kv("searching", !terms.empty());
    o.kv("bodyKey", std::to_string(g_chapter) + "|" + g_query);
    o.key("body").raw(chapterBody(m, terms));
    o.kv("scrollBlock", g_scrollBlock).kv("scrollGen", g_scrollGen);
    o.endObj();
}

void act(const Msg& msg)
{
    const Model& m = model();
    if (m.chapters.empty()) return;
    if (msg.id == "search") {
        g_query = msg.str;
    } else if (msg.id == "chapter") {
        const int ci = static_cast<int>(msg.num);
        if (ci < 0 || ci >= static_cast<int>(m.chapters.size())) return;
        g_chapter = ci;
        // To its first match while a search is on, to its top otherwise.
        int to = m.chapters[static_cast<size_t>(ci)].blockStart;
        for (const Hit& h : search(m, searchTerms(g_query)))
            if (h.chapter == ci) to = h.firstBlock;
        scrollTo(to);
    } else if (msg.id == "section") {
        const int block = static_cast<int>(msg.num);
        const Chapter& c = m.chapters[static_cast<size_t>(g_chapter)];
        for (const SectionRef& s : c.sections)
            if (s.blockIdx == block) scrollTo(block);
    } else if (msg.id == "link") {
        // Only an address the manual itself holds: the page names it, it does not supply it.
        for (const Block& b : m.blocks) {
            for (const Tok& t : b.inl)
                if (t.style == S_LINK && t.href == msg.str) { reasixty_openUrl(t.href.c_str()); return; }
            for (const auto& row : b.rows)
                for (const auto& col : row)
                    for (const Tok& t : col)
                        if (t.style == S_LINK && t.href == msg.str) { reasixty_openUrl(t.href.c_str()); return; }
        }
    }
}

} // namespace

const PageModel kManualModel{"manual", state, act};

} // namespace uf8::webui
