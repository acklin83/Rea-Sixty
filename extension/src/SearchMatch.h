#pragma once
//
// The search fields' one rule, for every window that has one: a query is split
// at white space into lowercased tokens, and a candidate matches when EVERY
// token is somewhere in its text, in any order. So "favo focu" finds
// "Favourite … Focused". An empty query matches everything.
// (Frank 2026-06-26: "suchfeld additiv … bei allen".)
//
#include <cctype>
#include <string>
#include <vector>

namespace uf8::search {

inline std::vector<std::string> tokensLower(const char* q)
{
    std::vector<std::string> toks;
    if (!q) return toks;
    std::string s;
    for (const char* p = q; *p; ++p) s += static_cast<char>(std::tolower(static_cast<unsigned char>(*p)));
    for (size_t i = 0; i < s.size();) {
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
        size_t j = i;
        while (j < s.size() && !std::isspace(static_cast<unsigned char>(s[j]))) ++j;
        if (j > i) toks.emplace_back(s.substr(i, j - i));
        i = j;
    }
    return toks;
}

// `hayLower` is lowercased already.
inline bool allTokens(const std::vector<std::string>& toks, const std::string& hayLower)
{
    for (const auto& t : toks)
        if (hayLower.find(t) == std::string::npos) return false;
    return true;
}

// Lowercases the text first.
inline bool allTokensCI(const std::vector<std::string>& toks, const std::string& hay)
{
    std::string h;
    h.reserve(hay.size());
    for (const char c : hay) h += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return allTokens(toks, h);
}

} // namespace uf8::search
