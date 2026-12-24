#pragma once
//
// The user manual as a model: the embedded docs/user-manual.md (baked in at
// build time, generated/user_manual.h) parsed into blocks and chapters, and the
// manual's search.
//
// src/webui/Model_Manual.cpp sends it to the web page. (ManualView.cpp, which
// drew it with ImGui from the same parser and the same search rule, went with
// the ImGui settings window; last in 4b4c03ff.)
//
// The parser covers exactly the constructs the manual uses: H1/H2/H3 headings,
// paragraphs, bullet and numbered lists, GFM tables, rules, and inline
// **bold** / `code` / [links](url). No images, no code fences: the manual has
// none.
//
#include <cstdint>
#include <string>
#include <vector>

namespace uf8::manual {

enum InlineStyle : uint8_t { S_PLAIN = 0, S_BOLD = 1, S_CODE = 2, S_LINK = 3 };

// One word of inline text plus its style. The renderer lays these out with
// manual word-wrapping so bold / code / link runs can mix fonts on a flowing,
// wrapping line (ImGui has no rich-text primitive). spaceBefore records
// whether whitespace preceded this word in the source — a style boundary with
// no intervening space (e.g. `foo**bar**`) yields spaceBefore=false so the
// words butt together.
struct Tok {
    std::string text;
    std::string href;        // S_LINK only
    uint8_t     style = S_PLAIN;
    bool        spaceBefore = false;
};

enum BlockType : uint8_t {
    B_H1, B_H2, B_H3, B_PARA, B_BULLET, B_NUM, B_TABLE, B_RULE, B_SPACER
};

struct Block {
    uint8_t                 type = B_PARA;
    int                     level = 0;       // bullet/numbered indent depth
    std::string             marker;          // "•" or "1." for list items
    std::vector<Tok>        inl;             // text blocks
    std::vector<std::vector<std::vector<Tok>>> rows; // table: rows→cols→tokens
};

struct SectionRef { std::string title; int blockIdx = 0; };
struct Chapter {
    std::string             title;
    int                     blockStart = 0;
    int                     blockEnd   = 0;
    std::vector<SectionRef> sections;
};

struct Model {
    std::vector<Block>   blocks;
    std::vector<Chapter> chapters;
    std::string          version;   // from frontmatter `date:`
    bool                 built = false;
};

// The manual, parsed once.
const Model& model();
// A run of words as plain text (a heading's title).
std::string plainText(const std::vector<Tok>& toks);

// ---- Search ----------------------------------------------------------------
// ADDITIVE: a query is split at white space into lowercase terms, and a chapter
// matches only when it contains EVERY term, anywhere in it and in any order
// (so "focus strip" finds a chapter mentioning both), not the literal phrase.
std::string              toLower(std::string s);
std::vector<std::string> searchTerms(const std::string& q);
// The text of a block without its styles.
std::string blockPlain(const Block& b);
// A word of the body is lit when it contains one of the terms.
bool isSearchHit(const std::string& word, const std::vector<std::string>& terms);

struct Hit {
    int chapter    = 0;
    int firstBlock = 0;   // the first block that holds one of the terms: where to scroll to
};
// Every chapter that contains all the terms, in the manual's order. No terms: none.
std::vector<Hit> search(const Model& m, const std::vector<std::string>& terms);

} // namespace uf8::manual
