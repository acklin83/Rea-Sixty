#include "ExtManifest.h"

#include "JsonTree.h"

#include <cstdlib>
#include <cstring>

namespace orc::ext {

namespace {

bool isLowerAlnum(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }

// A string member, or nullptr when it is missing or not a string.
const char* strMember(const wdl_json_element* o, const char* name)
{
    const wdl_json_element* e = o->get_item_by_name(name);
    return e ? e->get_string_value(false) : nullptr;
}

// A raw member (number, true, false), or nullptr.
const char* rawMember(const wdl_json_element* o, const char* name)
{
    const wdl_json_element* e = o->get_item_by_name(name);
    if (!e || e->m_array || e->m_value_string) return nullptr;
    return e->m_value;
}

bool boolMember(const wdl_json_element* o, const char* name, bool def, bool& ok)
{
    const wdl_json_element* e = o->get_item_by_name(name);
    if (!e) return def;
    if (e->m_array || e->m_value_string || !e->m_value) { ok = false; return def; }
    if (!std::strcmp(e->m_value, "true")) return true;
    if (!std::strcmp(e->m_value, "false")) return false;
    ok = false;
    return def;
}

bool wholeNumber(const char* s, long& out)
{
    if (!s || !*s) return false;
    char* end = nullptr;
    const long v = std::strtol(s, &end, 10);
    if (!end || *end) return false;
    out = v;
    return true;
}

// A list of strings; false if the member is there but is not one.
bool stringList(const wdl_json_element* o, const char* name, std::vector<std::string>& out)
{
    const wdl_json_element* e = o->get_item_by_name(name);
    if (!e) return true;
    if (!e->is_array()) return false;
    for (int i = 0; const wdl_json_element* it = e->enum_item(i); ++i) {
        const char* s = it->get_string_value(false);
        if (!s) return false;
        out.emplace_back(s);
    }
    return true;
}

} // namespace

bool validId(const std::string& id)
{
    // two or more parts, each [a-z0-9-], not starting or ending with '-'
    if (id.empty() || id.size() > 128) return false;
    int parts = 0;
    std::size_t start = 0;
    while (start <= id.size()) {
        std::size_t dot = id.find('.', start);
        if (dot == std::string::npos) dot = id.size();
        const std::string part = id.substr(start, dot - start);
        if (part.empty() || part.front() == '-' || part.back() == '-') return false;
        for (char c : part)
            if (!isLowerAlnum(c) && c != '-') return false;
        ++parts;
        start = dot + 1;
        if (dot == id.size()) break;
    }
    return parts >= 2;
}

bool parseVersion(const std::string& v, int out[3])
{
    int n = 0;
    std::size_t i = 0;
    while (n < 3) {
        if (i >= v.size() || v[i] < '0' || v[i] > '9') return false;
        long x = 0;
        while (i < v.size() && v[i] >= '0' && v[i] <= '9') {
            x = x * 10 + (v[i] - '0');
            if (x > 100000) return false;
            ++i;
        }
        out[n++] = static_cast<int>(x);
        if (n < 3) {
            if (i >= v.size() || v[i] != '.') return false;
            ++i;
        }
    }
    return i == v.size();
}

int compareVersions(const std::string& a, const std::string& b)
{
    int x[3] = {0, 0, 0}, y[3] = {0, 0, 0};
    const bool okA = parseVersion(a, x), okB = parseVersion(b, y);
    if (!okA || !okB) return 0;
    for (int i = 0; i < 3; ++i)
        if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}

bool safeRelativePath(const std::string& p)
{
    if (p.empty() || p.size() > 256 || p.front() == '/' || p.back() == '/') return false;
    std::size_t start = 0;
    while (true) {
        std::size_t slash = p.find('/', start);
        if (slash == std::string::npos) slash = p.size();
        const std::string part = p.substr(start, slash - start);
        if (part.empty() || part == "." || part == "..") return false;
        for (char c : part) {
            const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
                            || c == '_' || c == '-' || c == '.';
            if (!ok) return false;
        }
        if (slash == p.size()) break;
        start = slash + 1;
    }
    return true;
}

// A field a rule names: [A-Za-z0-9_]{1,64}, or (listOk) "<list>.<column>".
static bool validUserField(const std::string& field, bool listOk)
{
    const std::size_t dot = field.find('.');
    if (dot != std::string::npos) {
        if (!listOk || field.find('.', dot + 1) != std::string::npos) return false;
        return validUserField(field.substr(0, dot), false) && validUserField(field.substr(dot + 1), false);
    }
    if (field.empty() || field.size() > 64) return false;
    for (char c : field) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    return true;
}

bool validNetHost(const std::string& h)
{
    if (h == "lan") return true;
    if (h.rfind("user:", 0) == 0) return validUserField(h.substr(5), true);
    // a host name: labels of [a-z0-9-], at least one dot, no wildcard
    if (h.empty() || h.size() > 253 || h.find('.') == std::string::npos) return false;
    std::size_t start = 0;
    while (true) {
        std::size_t dot = h.find('.', start);
        if (dot == std::string::npos) dot = h.size();
        const std::string label = h.substr(start, dot - start);
        if (label.empty() || label.size() > 63 || label.front() == '-' || label.back() == '-') return false;
        for (char c : label)
            if (!isLowerAlnum(c) && c != '-') return false;
        if (dot == h.size()) break;
        start = dot + 1;
    }
    return true;
}

bool parseManifest(const std::string& json, const std::string& orcVersion, Manifest& out, std::string& err)
{
    out = Manifest{};
    wdl_json_parser p;
    const wdl_json_element* root = p.parse(json.c_str(), static_cast<int>(json.size()));
    JsonTreeGuard rootGuard{p, root};
    if (!root || p.m_err || !root->is_object()) {
        err = "extension.json is not a JSON object";
        return false;
    }

    auto need = [&](const char* name, std::string& into) {
        const char* s = strMember(root, name);
        if (!s || !*s) { err = std::string("\"") + name + "\" is missing"; return false; }
        into = s;
        return true;
    };
    if (!need("id", out.id) || !need("name", out.name) || !need("version", out.version)
        || !need("minOrc", out.minOrc) || !need("main", out.main))
        return false;
    if (const char* s = strMember(root, "author"))  out.author = s;
    if (const char* s = strMember(root, "license")) out.license = s;
    if (const char* s = strMember(root, "repo"))    out.repo = s;

    if (!validId(out.id)) { err = "\"id\" is not a reverse domain name in lower case: " + out.id; return false; }
    if (out.name.size() > 64) { err = "\"name\" is longer than 64 characters"; return false; }
    int v[3];
    if (!parseVersion(out.version, v)) { err = "\"version\" is not x.y.z: " + out.version; return false; }
    if (!parseVersion(out.minOrc, v)) { err = "\"minOrc\" is not x.y.z: " + out.minOrc; return false; }

    long api = 0;
    if (!wholeNumber(rawMember(root, "api"), api)) { err = "\"api\" is missing or not a whole number"; return false; }
    out.api = static_cast<int>(api);
    if (out.api != kApiVersion) {
        err = "written for extension API " + std::to_string(out.api) + ", this ORC speaks "
              + std::to_string(kApiVersion);
        return false;
    }
    int o[3];
    if (parseVersion(orcVersion, o) && compareVersions(orcVersion, out.minOrc) < 0) {
        err = "needs ORC " + out.minOrc + " or later";
        return false;
    }

    if (!safeRelativePath(out.main) || out.main.size() < 6
        || out.main.compare(out.main.size() - 5, 5, ".luau") != 0) {
        err = "\"main\" is not a .luau file inside the extension: " + out.main;
        return false;
    }

    if (!stringList(root, "surfaces", out.surfaces)) { err = "\"surfaces\" is not a list of names"; return false; }
    for (const auto& s : out.surfaces)
        if (s != "uf8" && s != "uf1" && s != "uc1") { err = "unknown surface \"" + s + "\""; return false; }

    if (!stringList(root, "secrets", out.secrets)) { err = "\"secrets\" is not a list of keys"; return false; }

    if (const wdl_json_element* perm = root->get_item_by_name("permissions")) {
        if (!perm->is_object()) { err = "\"permissions\" is not an object"; return false; }
        bool ok = true;
        if (const wdl_json_element* comp = perm->get_item_by_name("companion")) {
            if (comp->is_object()) {
                const char* app = strMember(comp, "app");
                std::vector<std::string> files;
                if (!app || !*app || std::strlen(app) > 40 || !stringList(comp, "files", files) || files.empty()
                    || files.size() > 32) {
                    err = "\"companion\" needs \"app\" and a list of \"files\"";
                    return false;
                }
                for (const std::string& f : files)
                    if (!safeRelativePath(f)) { err = "a companion file that is not inside the extension: " + f; return false; }
                out.permissions.companionApp = app;
                out.permissions.companionFiles = std::move(files);
            } else if (comp->m_array || comp->m_value_string || !comp->m_value || std::strcmp(comp->m_value, "null") != 0) {
                err = "\"companion\" is an object or null";
                return false;
            }
        }
        out.permissions.files = boolMember(perm, "files", false, ok);
        out.permissions.peer  = boolMember(perm, "peer", false, ok);
        out.permissions.daw   = boolMember(perm, "daw", false, ok);
        if (!ok) { err = "\"files\", \"peer\" and \"daw\" are true or false"; return false; }
        if (const wdl_json_element* net = perm->get_item_by_name("net")) {
            if (!net->is_array()) { err = "\"net\" is not a list"; return false; }
            for (int i = 0; const wdl_json_element* r = net->enum_item(i); ++i) {
                NetRule rule;
                const char* host = r->is_object() ? strMember(r, "host") : nullptr;
                if (!host || !validNetHost(host)) {
                    err = std::string("net rule ") + std::to_string(i + 1) + ": \"host\" is not lan, user:<field> or a host name";
                    return false;
                }
                rule.host = host;
                const wdl_json_element* ports = r->get_item_by_name("ports");
                if (!ports || !ports->is_array() || !ports->enum_item(0)) {
                    err = "net rule " + std::to_string(i + 1) + ": \"ports\" is missing or empty";
                    return false;
                }
                for (int k = 0; const wdl_json_element* pe = ports->enum_item(k); ++k) {
                    // "user:<field>": the port the user enters in that number field.
                    if (!pe->m_array && pe->m_value_string && pe->m_value
                        && std::strncmp(pe->m_value, "user:", 5) == 0) {
                        if (!rule.portField.empty() || !validUserField(pe->m_value + 5, false)) {
                            err = "net rule " + std::to_string(i + 1) + ": one \"user:<field>\" port at most, a field name";
                            return false;
                        }
                        rule.portField = pe->m_value + 5;
                        continue;
                    }
                    long port = 0;
                    if (pe->m_array || pe->m_value_string || !wholeNumber(pe->m_value, port) || port < 1 || port > 65535) {
                        err = "net rule " + std::to_string(i + 1) + ": a port is not 1-65535 or user:<field>";
                        return false;
                    }
                    rule.ports.push_back(static_cast<int>(port));
                }
                out.permissions.net.push_back(std::move(rule));
            }
        }
    }
    return true;
}

} // namespace orc::ext
