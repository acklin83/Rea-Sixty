#include "ManualModel.h"

#include <algorithm>
#include <cctype>
#include <cstddef>

// Embedded manual: kUserManualBytes / kUserManualSize in uf8::setup_bundle,
// baked from docs/user-manual.md at build time.
#include "user_manual.h"

namespace uf8::manual {

namespace {

// ---------------------------------------------------------------------------
// Inline parsing
// ---------------------------------------------------------------------------

// Split a styled span into per-word tokens. The first word inherits
// `leadingSpace`; subsequent words always have a preceding space.
void appendWords(std::vector<Tok>& out, const std::string& txt,
                 uint8_t style, const std::string& href, bool leadingSpace)
{
    size_t i = 0, n = txt.size();
    bool first = true;
    while (i < n) {
        if (txt[i] == ' ' || txt[i] == '\t') { i++; continue; }
        size_t j = i;
        while (j < n && txt[j] != ' ' && txt[j] != '\t') j++;
        Tok t;
        t.text = txt.substr(i, j - i);
        t.style = style;
        t.href = href;
        t.spaceBefore = first ? leadingSpace : true;
        out.push_back(std::move(t));
        first = false;
        i = j;
    }
}

std::vector<Tok> parseInline(const std::string& s)
{
    std::vector<Tok> out;
    std::string cur;
    bool spaceSeen = false;
    auto flushPlain = [&]() {
        if (!cur.empty()) {
            Tok t; t.text = cur; t.style = S_PLAIN; t.spaceBefore = spaceSeen;
            out.push_back(std::move(t));
            cur.clear();
            spaceSeen = false;
        }
    };
    size_t i = 0, n = s.size();
    while (i < n) {
        char c = s[i];
        // `code span`
        if (c == '`') {
            size_t end = s.find('`', i + 1);
            if (end != std::string::npos) {
                flushPlain();
                appendWords(out, s.substr(i + 1, end - (i + 1)),
                            S_CODE, "", spaceSeen);
                spaceSeen = false;
                i = end + 1;
                continue;
            }
        }
        // **bold**
        if (c == '*' && i + 1 < n && s[i + 1] == '*') {
            size_t end = s.find("**", i + 2);
            if (end != std::string::npos) {
                flushPlain();
                appendWords(out, s.substr(i + 2, end - (i + 2)),
                            S_BOLD, "", spaceSeen);
                spaceSeen = false;
                i = end + 2;
                continue;
            }
        }
        // [text](url)
        if (c == '[') {
            size_t close = s.find(']', i + 1);
            if (close != std::string::npos && close + 1 < n
                && s[close + 1] == '(') {
                size_t paren = s.find(')', close + 2);
                if (paren != std::string::npos) {
                    flushPlain();
                    appendWords(out, s.substr(i + 1, close - (i + 1)), S_LINK,
                                s.substr(close + 2, paren - (close + 2)),
                                spaceSeen);
                    spaceSeen = false;
                    i = paren + 1;
                    continue;
                }
            }
        }
        // <https://…> autolink
        if (c == '<') {
            size_t close = s.find('>', i + 1);
            if (close != std::string::npos) {
                std::string inner = s.substr(i + 1, close - (i + 1));
                if (inner.rfind("http", 0) == 0) {
                    flushPlain();
                    appendWords(out, inner, S_LINK, inner, spaceSeen);
                    spaceSeen = false;
                    i = close + 1;
                    continue;
                }
            }
        }
        if (c == ' ' || c == '\t') {
            flushPlain();
            spaceSeen = true;
            i++;
            continue;
        }
        cur.push_back(c);
        i++;
    }
    flushPlain();
    return out;
}

} // namespace

std::string plainText(const std::vector<Tok>& toks)
{
    std::string s;
    for (const Tok& t : toks) {
        if (t.spaceBefore && !s.empty()) s.push_back(' ');
        s += t.text;
    }
    return s;
}

namespace {

// ---------------------------------------------------------------------------
// Block parsing
// ---------------------------------------------------------------------------

std::string rtrim(const std::string& s)
{
    size_t e = s.size();
    while (e > 0 && (s[e - 1] == '\r' || s[e - 1] == ' ' || s[e - 1] == '\t'))
        e--;
    return s.substr(0, e);
}
std::string trim(const std::string& s)
{
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t')) b++;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r'))
        e--;
    return s.substr(b, e - b);
}

bool isTableSeparator(const std::string& line)
{
    bool sawDash = false;
    for (char c : line) {
        if (c == '-') sawDash = true;
        else if (c != '|' && c != ':' && c != ' ' && c != '\t') return false;
    }
    return sawDash;
}

std::vector<std::vector<Tok>> parseTableRow(const std::string& line)
{
    // Drop the leading/trailing pipe, split on the rest.
    std::vector<std::vector<Tok>> cells;
    std::string body = trim(line);
    size_t start = (!body.empty() && body[0] == '|') ? 1 : 0;
    size_t end = body.size();
    if (end > start && body[end - 1] == '|') end--;
    std::string seg;
    for (size_t i = start; i < end; ++i) {
        if (body[i] == '|') {
            cells.push_back(parseInline(trim(seg)));
            seg.clear();
        } else {
            seg.push_back(body[i]);
        }
    }
    cells.push_back(parseInline(trim(seg)));
    return cells;
}

void buildModel(Model& m)
{
    const std::string raw(
        reinterpret_cast<const char*>(uf8::setup_bundle::kUserManualBytes),
        uf8::setup_bundle::kUserManualSize);

    // Split into lines.
    std::vector<std::string> lines;
    {
        std::string cur;
        for (char c : raw) {
            if (c == '\n') { lines.push_back(rtrim(cur)); cur.clear(); }
            else cur.push_back(c);
        }
        if (!cur.empty()) lines.push_back(rtrim(cur));
    }

    // Strip YAML frontmatter (--- … ---), grabbing the version from `date:`.
    size_t i = 0;
    if (!lines.empty() && lines[0] == "---") {
        size_t j = 1;
        while (j < lines.size() && lines[j] != "---") {
            const std::string& fl = lines[j];
            if (fl.rfind("date:", 0) == 0) m.version = trim(fl.substr(5));
            j++;
        }
        i = (j < lines.size()) ? j + 1 : j;
    }

    std::string para;
    auto flushPara = [&]() {
        if (!para.empty()) {
            Block b; b.type = B_PARA; b.inl = parseInline(para);
            m.blocks.push_back(std::move(b));
            para.clear();
        }
    };

    for (; i < lines.size(); ++i) {
        const std::string& line = lines[i];
        if (line.empty()) { flushPara(); continue; }

        // LaTeX / pandoc directives (e.g. \newpage) are PDF-only — drop them
        // so they don't render as literal text in the chapters.
        if (line[0] == '\\') continue;

        // Headings
        if (line.rfind("### ", 0) == 0) {
            flushPara();
            Block b; b.type = B_H3; b.inl = parseInline(trim(line.substr(4)));
            m.blocks.push_back(std::move(b));
            continue;
        }
        if (line.rfind("## ", 0) == 0) {
            flushPara();
            Block b; b.type = B_H2; b.inl = parseInline(trim(line.substr(3)));
            m.blocks.push_back(std::move(b));
            continue;
        }
        if (line.rfind("# ", 0) == 0) {
            flushPara();
            Block b; b.type = B_H1; b.inl = parseInline(trim(line.substr(2)));
            m.blocks.push_back(std::move(b));
            continue;
        }
        // Horizontal rule
        if (line == "---" || line == "***" || line == "___") {
            flushPara();
            Block b; b.type = B_RULE;
            m.blocks.push_back(std::move(b));
            continue;
        }
        // Table — gather consecutive pipe rows.
        if (!line.empty() && trim(line)[0] == '|') {
            flushPara();
            Block b; b.type = B_TABLE;
            size_t k = i;
            while (k < lines.size() && !lines[k].empty()
                   && trim(lines[k])[0] == '|') {
                if (!isTableSeparator(lines[k]))
                    b.rows.push_back(parseTableRow(lines[k]));
                k++;
            }
            i = k - 1;  // outer loop ++ lands on the line after the table
            if (!b.rows.empty()) m.blocks.push_back(std::move(b));
            continue;
        }
        // Indent / list detection
        size_t indent = 0;
        while (indent < line.size() && line[indent] == ' ') indent++;
        const std::string body = line.substr(indent);
        // Bullet
        if (body.size() >= 2 && (body[0] == '-' || body[0] == '*')
            && body[1] == ' ') {
            flushPara();
            Block b; b.type = B_BULLET;
            b.level = static_cast<int>(indent / 2);
            b.marker = "\xE2\x80\xA2";  // •
            b.inl = parseInline(trim(body.substr(2)));
            m.blocks.push_back(std::move(b));
            continue;
        }
        // Numbered: digits '.' ' '
        {
            size_t d = 0;
            while (d < body.size() && body[d] >= '0' && body[d] <= '9') d++;
            if (d > 0 && d + 1 < body.size() && body[d] == '.'
                && body[d + 1] == ' ') {
                flushPara();
                Block b; b.type = B_NUM;
                b.level = static_cast<int>(indent / 2);
                b.marker = body.substr(0, d + 1);
                b.inl = parseInline(trim(body.substr(d + 2)));
                m.blocks.push_back(std::move(b));
                continue;
            }
        }
        // Blockquote — strip the marker, treat as paragraph text.
        if (body.rfind("> ", 0) == 0) {
            if (!para.empty()) para.push_back(' ');
            para += trim(body.substr(2));
            continue;
        }
        // Plain paragraph text — soft-join with a space.
        if (!para.empty()) para.push_back(' ');
        para += trim(line);
    }
    flushPara();

    // Build chapter / section navigation from H1 / H2.
    for (int bi = 0; bi < static_cast<int>(m.blocks.size()); ++bi) {
        const Block& b = m.blocks[bi];
        if (b.type == B_H1) {
            if (!m.chapters.empty()) m.chapters.back().blockEnd = bi;
            Chapter c;
            c.title = plainText(b.inl);
            c.blockStart = bi;
            m.chapters.push_back(std::move(c));
        } else if (b.type == B_H2 && !m.chapters.empty()) {
            m.chapters.back().sections.push_back({ plainText(b.inl), bi });
        }
    }
    if (!m.chapters.empty())
        m.chapters.back().blockEnd = static_cast<int>(m.blocks.size());
    // Fallback: no H1 at all → one chapter covering everything.
    if (m.chapters.empty() && !m.blocks.empty()) {
        Chapter c;
        c.title = "Manual";
        c.blockStart = 0;
        c.blockEnd = static_cast<int>(m.blocks.size());
        m.chapters.push_back(std::move(c));
    }
    m.built = true;
}

} // namespace

const Model& model()
{
    static Model m;
    if (!m.built) buildModel(m);
    return m;
}

// ---------------------------------------------------------------------------
// Search
// ---------------------------------------------------------------------------

std::string toLower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return s;
}

bool isSearchHit(const std::string& word, const std::vector<std::string>& terms)
{
    if (terms.empty()) return false;
    const std::string low = toLower(word);
    for (const std::string& term : terms)
        if (!term.empty() && low.find(term) != std::string::npos) return true;
    return false;
}

std::string blockPlain(const Block& b)
{
    std::string s;
    for (const Tok& t : b.inl) {
        if (t.spaceBefore && !s.empty()) s += ' ';
        s += t.text;
    }
    for (const auto& row : b.rows)
        for (const auto& col : row)
            for (const Tok& t : col) { s += ' '; s += t.text; }
    return s;
}

std::vector<std::string> searchTerms(const std::string& q)
{
    std::vector<std::string> terms;
    size_t i = 0, n = q.size();
    while (i < n) {
        while (i < n && std::isspace(static_cast<unsigned char>(q[i]))) ++i;
        size_t j = i;
        while (j < n && !std::isspace(static_cast<unsigned char>(q[j]))) ++j;
        if (j > i) terms.push_back(toLower(q.substr(i, j - i)));
        i = j;
    }
    return terms;
}

namespace {
bool matchesAll(const std::string& lowText, const std::vector<std::string>& terms)
{
    for (const std::string& t : terms)
        if (lowText.find(t) == std::string::npos) return false;
    return !terms.empty();
}
} // namespace

std::vector<Hit> search(const Model& m, const std::vector<std::string>& terms)
{
    std::vector<Hit> out;
    if (terms.empty()) return out;
    for (int ci = 0; ci < static_cast<int>(m.chapters.size()); ++ci) {
        const Chapter& c = m.chapters[static_cast<size_t>(ci)];
        std::string chapLow;
        int firstBlock = -1;
        for (int bi = c.blockStart; bi < c.blockEnd; ++bi) {
            const std::string low = toLower(blockPlain(m.blocks[static_cast<size_t>(bi)]));
            if (firstBlock < 0) {
                for (const std::string& t : terms)
                    if (!t.empty() && low.find(t) != std::string::npos) {
                        firstBlock = bi;
                        break;
                    }
            }
            chapLow += low;
            chapLow += ' ';
        }
        if (!matchesAll(chapLow, terms)) continue;
        out.push_back({ci, firstBlock >= 0 ? firstBlock : c.blockStart});
    }
    return out;
}

} // namespace uf8::manual
