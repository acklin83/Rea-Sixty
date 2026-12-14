#include "ExtIndex.h"

#include "ExtJson.h"
#include "ExtManifest.h"
#include "JsonTree.h"
#include "OrcFiles.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>

namespace fs = std::filesystem;

namespace orc::ext {
namespace {

constexpr const char* kOwnReleases = "https://github.com/acklin83/orc-extensions/releases/download/";

std::string str(const wdl_json_element* o, const char* name)
{
    const wdl_json_element* e = o ? o->get_item_by_name(name) : nullptr;
    const char* s = e ? e->get_string_value(false) : nullptr;
    return s ? s : "";
}

std::vector<std::string> strList(const wdl_json_element* o, const char* name)
{
    std::vector<std::string> out;
    const wdl_json_element* e = o ? o->get_item_by_name(name) : nullptr;
    if (!e || !e->is_array()) return out;
    for (int i = 0; const wdl_json_element* it = e->enum_item(i); ++i)
        if (const char* s = it->get_string_value(false)) out.emplace_back(s);
    return out;
}

bool okPart(const std::string& s)
{
    if (s.empty() || s.size() > 100 || s == "." || s == "..") return false;
    for (char c : s) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-'
                        || c == '_' || c == '.';
        if (!ok) return false;
    }
    return true;
}

bool hex64(const std::string& s)
{
    if (s.size() != 64) return false;
    for (char c : s)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}

} // namespace

Source stoersenderSource()
{
    return { "stoersender", "Störsender Studio", "https://github.com/acklin83/orc-extensions", true };
}

bool githubRepo(const std::string& url, std::string& owner, std::string& repo)
{
    const std::string head = "https://github.com/";
    if (url.compare(0, head.size(), head) != 0) return false;
    std::string rest = url.substr(head.size());
    while (!rest.empty() && rest.back() == '/') rest.pop_back();
    if (rest.size() > 4 && rest.compare(rest.size() - 4, 4, ".git") == 0) rest.resize(rest.size() - 4);
    const std::size_t slash = rest.find('/');
    if (slash == std::string::npos || rest.find('/', slash + 1) != std::string::npos) return false;
    owner = rest.substr(0, slash);
    repo  = rest.substr(slash + 1);
    return okPart(owner) && okPart(repo);
}

bool sourceFor(const std::string& url, Source& out, std::string& err)
{
    std::string owner, repo;
    if (!githubRepo(url, owner, repo)) {
        err = "A source is a GitHub repository: https://github.com/<owner>/<repository>";
        return false;
    }
    out.key = "github.com/" + owner + "/" + repo;
    out.name = owner + "/" + repo;
    out.repo = "https://github.com/" + owner + "/" + repo;
    out.reviewed = false;
    if (out.repo == stoersenderSource().repo) { err = "Störsender Studio's source is always there."; return false; }
    return true;
}

std::string sourceFileUrl(const Source& s, const std::string& file)
{
    std::string owner, repo;
    if (!githubRepo(s.repo, owner, repo)) return {};
    return "https://raw.githubusercontent.com/" + owner + "/" + repo + "/HEAD/" + file;
}

bool packageUrlAllowed(const IndexEntry& e, const Source& s, const std::string& url)
{
    std::string owner, repo;
    if (!githubRepo(e.repo, owner, repo)) return false;
    const std::string own = "https://github.com/" + owner + "/" + repo + "/releases/download/";
    const auto under = [&](const std::string& prefix) {
        if (url.compare(0, prefix.size(), prefix) != 0) return false;
        // <tag>/<file>, nothing that walks out of it.
        const std::string rest = url.substr(prefix.size());
        return rest.find("..") == std::string::npos && rest.find('?') == std::string::npos
               && rest.find('#') == std::string::npos && rest.find('/') != std::string::npos;
    };
    if (under(own)) return true;
    return s.key == "stoersender" && e.id.compare(0, 15, "ch.stoersender.") == 0 && under(kOwnReleases);
}

bool parseIndex(const std::string& json, const Source& s, std::vector<IndexEntry>& out,
                std::vector<std::string>& skipped, std::string& err)
{
    out.clear();
    wdl_json_parser p;
    const wdl_json_element* root = p.parse(json.c_str(), static_cast<int>(json.size()));
    JsonTreeGuard guard{ p, root };
    const wdl_json_element* list = root && !p.m_err && root->is_object() ? root->get_item_by_name("extensions") : nullptr;
    if (!list || !list->is_array()) { err = "not an extension index"; return false; }
    for (int i = 0; const wdl_json_element* o = list->enum_item(i); ++i) {
        IndexEntry e;
        e.id = str(o, "id");
        e.name = str(o, "name");
        e.author = str(o, "author");
        e.description = str(o, "description");
        e.repo = str(o, "repo");
        e.licence = str(o, "licence");
        e.surfaces = strList(o, "surfaces");
        std::string why;
        if (!validId(e.id)) why = "not a valid id";
        else if (e.name.empty()) why = "no name";
        std::string owner, repo;
        if (why.empty() && !githubRepo(e.repo, owner, repo)) why = "repo is not a GitHub repository";
        const wdl_json_element* vs = o->get_item_by_name("versions");
        if (why.empty() && (!vs || !vs->is_array())) why = "no versions";
        for (int j = 0; why.empty() && vs && vs->enum_item(j); ++j) {
            const wdl_json_element* v = vs->enum_item(j);
            IndexVersion iv;
            iv.version = str(v, "version");
            iv.url = str(v, "url");
            iv.sha256 = str(v, "sha256");
            iv.minOrc = str(v, "minOrc");
            iv.permissionsKey = str(v, "permissionsKey");
            iv.changes = str(v, "changes");
            iv.permissions = strList(v, "permissions");
            const wdl_json_element* api = v->get_item_by_name("api");
            iv.api = api && api->m_value && !api->m_value_string ? std::atoi(api->m_value) : 0;
            int parts[3];
            if (!parseVersion(iv.version, parts)) why = "version " + iv.version + " is not x.y.z";
            else if (!e.versions.empty() && compareVersions(iv.version, e.versions.back().version) <= 0)
                why = "versions do not go up";
            else if (!hex64(iv.sha256)) why = "a version without a sha256";
            else if (!packageUrlAllowed(e, s, iv.url)) why = "a package from outside " + e.repo;
            else e.versions.push_back(std::move(iv));
        }
        if (why.empty() && e.versions.empty()) why = "no versions";
        if (!why.empty()) { skipped.push_back((e.id.empty() ? std::string("an entry") : e.id) + ": " + why); continue; }
        bool twice = false;
        for (const IndexEntry& x : out) twice = twice || x.id == e.id;
        if (twice) { skipped.push_back(e.id + ": listed twice"); continue; }
        out.push_back(std::move(e));
    }
    return true;
}

bool parseRemoved(const std::string& json, std::map<std::string, std::string>& out, std::string& err)
{
    out.clear();
    wdl_json_parser p;
    const wdl_json_element* root = p.parse(json.c_str(), static_cast<int>(json.size()));
    JsonTreeGuard guard{ p, root };
    const wdl_json_element* list = root && !p.m_err && root->is_object() ? root->get_item_by_name("removed") : nullptr;
    if (!list || !list->is_array()) { err = "not a removed list"; return false; }
    for (int i = 0; const wdl_json_element* o = list->enum_item(i); ++i) {
        const std::string id = str(o, "id");
        if (validId(id)) out[id] = str(o, "reason");
    }
    return true;
}

const IndexVersion* bestVersion(const IndexEntry& e, const std::string& orcVersion)
{
    const IndexVersion* best = nullptr;
    for (const IndexVersion& v : e.versions) {
        if (v.api != kApiVersion) continue;
        if (orcVersion != "?" && compareVersions(v.minOrc, orcVersion) > 0) continue;
        best = &v;   // oldest first: the last that fits is the newest
    }
    return best;
}

std::vector<Source> readSources(const std::string& root)
{
    std::vector<Source> out;
    std::ifstream f(fs::path(root) / "sources.json", std::ios::binary);
    if (!f) return out;
    std::ostringstream ss;
    ss << f.rdbuf();
    const std::string text = ss.str();
    wdl_json_parser p;
    const wdl_json_element* r = p.parse(text.c_str(), static_cast<int>(text.size()));
    JsonTreeGuard guard{ p, r };
    const wdl_json_element* list = r && !p.m_err && r->is_object() ? r->get_item_by_name("sources") : nullptr;
    if (!list || !list->is_array()) return out;
    for (int i = 0; const wdl_json_element* o = list->enum_item(i); ++i) {
        Source s;
        std::string err;
        if (sourceFor(str(o, "repo"), s, err)) out.push_back(std::move(s));
    }
    return out;
}

bool writeSources(const std::string& root, const std::vector<Source>& added)
{
    std::string text = "{\"sources\":[";
    for (std::size_t i = 0; i < added.size(); ++i)
        text += std::string(i ? "," : "") + "{\"repo\":" + jsonQuote(added[i].repo) + "}";
    text += "]}\n";
    std::error_code ec;
    fs::create_directories(root, ec);
    const std::string path = (fs::path(root) / "sources.json").string(), tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        f << text;
        if (!f) return false;
    }
    return orc_files::replaceFile(tmp, path);
}

} // namespace orc::ext
