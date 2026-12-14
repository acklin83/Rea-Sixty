#include "ExtProfile.h"

#include "ExtInstall.h"
#include "ExtJson.h"
#include "ExtMarket.h"
#include "JsonTree.h"
#include "OrcFiles.h"

#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <system_error>

namespace fs = std::filesystem;

namespace orc::ext {
namespace {

std::string readText(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

bool writeText(const fs::path& p, const std::string& text)
{
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    const std::string tmp = p.string() + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        f << text;
        if (!f) return false;
    }
    return orc_files::replaceFile(tmp, p.string());
}

// The type of a settings key: a field's, or for "<list>.<row>.<column>" the column's.
bool keyType(const std::vector<Field>& schema, const std::string& key, FieldType& out)
{
    const std::size_t a = key.find('.');
    for (const Field& f : schema) {
        if (a == std::string::npos) {
            if (f.key == key) { out = f.type; return true; }
            continue;
        }
        if (f.type != FieldType::List || f.key != key.substr(0, a)) continue;
        const std::size_t b = key.find('.', a + 1);
        if (b == std::string::npos) return false;
        const std::string col = key.substr(b + 1);
        for (const Field& c : f.columns)
            if (c.key == col) { out = c.type; return true; }
    }
    return false;
}

} // namespace

std::vector<orc::profile::File> exportExtensions(const Host* host, const std::string& root)
{
    std::vector<orc::profile::File> out;
    const auto now = installedNow(root);
    std::string list = "[";
    for (const auto& [id, n] : now) {
        list += std::string(list.size() > 1 ? "," : "") + "{\"id\":" + jsonQuote(id) + ",\"version\":"
                + jsonQuote(n.version) + ",\"origin\":" + jsonQuote(n.origin) + "}";
        // Its settings, as far as its schema says what each is. An extension that
        // did not load this time (off, held) has no schema here: none of its settings.
        Extension* x = host ? host->find(id) : nullptr;
        if (!x || !x->waitLoaded(0)) continue;
        std::map<std::string, std::string> values, keep;
        std::string err;
        const std::string text = readText(fs::path(root) / id / "data" / "settings.json");
        if (text.empty() || !parseStore(text, values, err)) continue;
        for (const auto& [k, v] : values) {
            FieldType t;
            if (!keyType(x->schema(), k, t) || !fieldHoldsValue(t)) continue;
            if (t == FieldType::Address || t == FieldType::Secret) continue;   // the computer's
            keep[k] = v;
        }
        if (!keep.empty()) out.push_back({ "extensions/" + id + "/settings.json", storeToJson(keep) });
    }
    list += "]";
    if (!now.empty()) out.insert(out.begin(), { "extensions.json", list });
    return out;
}

std::string importExtensions(const std::vector<orc::profile::File>& files, const std::string& root)
{
    const auto now = installedNow(root);
    int applied = 0;
    for (const auto& f : files) {
        const std::string head = "extensions/", tail = "/settings.json";
        if (f.name.compare(0, head.size(), head) != 0 || f.name.size() <= head.size() + tail.size()
            || f.name.compare(f.name.size() - tail.size(), tail.size(), tail) != 0)
            continue;
        const std::string id = f.name.substr(head.size(), f.name.size() - head.size() - tail.size());
        if (!validId(id)) continue;
        std::map<std::string, std::string> from, here;
        std::string err;
        if (!parseStore(f.data, from, err)) continue;
        // Installed: over its own settings. Not installed: kept for its install.
        const fs::path path = now.count(id) ? fs::path(root) / id / "data" / "settings.json"
                                            : fs::path(root) / ".kept" / id / "data" / "settings.json";
        const std::string old = readText(path);
        if (!old.empty()) (void)parseStore(old, here, err);
        for (const auto& [k, v] : from) here[k] = v;
        if (writeText(path, storeToJson(here))) ++applied;
    }
    // Which the profile has and this computer has not.
    std::vector<Wanted> wanted;
    for (const auto& f : files) {
        if (f.name != "extensions.json") continue;
        wdl_json_parser p;
        const wdl_json_element* r = p.parse(f.data.c_str(), static_cast<int>(f.data.size()));
        JsonTreeGuard guard{ p, r };
        if (!r || p.m_err || !r->is_array()) continue;
        for (int i = 0; const wdl_json_element* o = r->enum_item(i); ++i) {
            const auto str = [&](const char* n) {
                const wdl_json_element* e = o->get_item_by_name(n);
                const char* s = e ? e->get_string_value(false) : nullptr;
                return std::string(s ? s : "");
            };
            Wanted w{ str("id"), str("version"), str("origin") };
            if (validId(w.id) && !now.count(w.id)) wanted.push_back(std::move(w));
        }
    }
    std::string list = "[";
    for (const Wanted& w : wanted)
        list += std::string(list.size() > 1 ? "," : "") + "{\"id\":" + jsonQuote(w.id) + ",\"version\":"
                + jsonQuote(w.version) + ",\"origin\":" + jsonQuote(w.origin) + "}";
    list += "]";
    std::error_code ec;
    if (wanted.empty()) fs::remove(fs::path(root) / "profile-wanted.json", ec);
    else (void)writeText(fs::path(root) / "profile-wanted.json", list);
    std::string line;
    if (applied) line = std::to_string(applied) + (applied == 1 ? " extension's settings" : " extensions' settings") + " imported.";
    if (!wanted.empty())
        line += std::string(line.empty() ? "" : " ") + std::to_string(wanted.size())
                + (wanted.size() == 1 ? " extension is" : " extensions are") + " not installed here: see Extensions.";
    return line;
}

std::vector<Wanted> profileWanted(const std::string& root)
{
    std::vector<Wanted> out;
    const std::string text = readText(fs::path(root) / "profile-wanted.json");
    if (text.empty()) return out;
    wdl_json_parser p;
    const wdl_json_element* r = p.parse(text.c_str(), static_cast<int>(text.size()));
    JsonTreeGuard guard{ p, r };
    if (!r || p.m_err || !r->is_array()) return out;
    for (int i = 0; const wdl_json_element* o = r->enum_item(i); ++i) {
        const auto str = [&](const char* n) {
            const wdl_json_element* e = o->get_item_by_name(n);
            const char* s = e ? e->get_string_value(false) : nullptr;
            return std::string(s ? s : "");
        };
        Wanted w{ str("id"), str("version"), str("origin") };
        // Installed since: no longer wanted.
        if (validId(w.id) && !fs::exists(fs::path(root) / w.id / "extension.json")) out.push_back(std::move(w));
    }
    return out;
}

void dropProfileWanted(const std::string& root)
{
    std::error_code ec;
    fs::remove(fs::path(root) / "profile-wanted.json", ec);
}

} // namespace orc::ext
