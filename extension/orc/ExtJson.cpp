#include "ExtJson.h"

#include "JsonTree.h"
#include "lua.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace orc::ext {

std::string jsonQuote(const std::string& s)
{
    std::string o;
    o.reserve(s.size() + 2);
    o += '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"':  o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) {
                    char b[8];
                    snprintf(b, sizeof b, "\\u%04x", c);
                    o += b;
                } else {
                    o += static_cast<char>(c);
                }
        }
    }
    o += '"';
    return o;
}

namespace {

bool numberText(double v, std::string& out, std::string& err)
{
    if (!std::isfinite(v)) { err = "JSON has no NaN or infinity"; return false; }
    char b[40];
    if (v == std::floor(v) && std::fabs(v) < 9007199254740992.0)
        snprintf(b, sizeof b, "%lld", static_cast<long long>(v));
    else
        snprintf(b, sizeof b, "%.17g", v);
    out += b;
    return true;
}

bool encode(lua_State* L, int idx, std::string& out, std::string& err, int depth)
{
    if (depth > kMaxJsonDepth) { err = "nested deeper than 32 (a table inside itself?)"; return false; }
    idx = lua_absindex(L, idx);
    switch (lua_type(L, idx)) {
        case LUA_TNIL:     out += "null"; return true;
        case LUA_TBOOLEAN: out += lua_toboolean(L, idx) ? "true" : "false"; return true;
        case LUA_TNUMBER:  return numberText(lua_tonumber(L, idx), out, err);
        case LUA_TSTRING: {
            size_t n = 0;
            const char* s = lua_tolstring(L, idx, &n);
            out += jsonQuote(std::string(s, n));
            return true;
        }
        case LUA_TTABLE: break;
        default:
            err = std::string("a ") + lua_typename(L, lua_type(L, idx)) + " cannot be written as JSON";
            return false;
    }

    if (!lua_checkstack(L, 3)) { err = "out of stack"; return false; }
    // First pass: what kind of keys.
    int count = 0, strings = 0;
    double maxIndex = 0;
    bool integerKeys = true;
    lua_pushnil(L);
    while (lua_next(L, idx) != 0) {
        ++count;
        if (lua_type(L, -2) == LUA_TSTRING) {
            ++strings;
        } else if (lua_type(L, -2) == LUA_TNUMBER) {
            const double k = lua_tonumber(L, -2);
            if (k < 1 || k != std::floor(k)) integerKeys = false;
            else if (k > maxIndex) maxIndex = k;
        } else {
            lua_pop(L, 2);
            err = "table keys are strings or 1..n";
            return false;
        }
        lua_pop(L, 1);
    }
    if (strings > 0 && strings != count) { err = "a table mixes string keys and list entries"; return false; }

    if (strings == 0) {
        if (!integerKeys || maxIndex != count) { err = "a list has holes or keys that are not 1..n"; return false; }
        out += '[';
        for (int i = 1; i <= count; ++i) {
            if (i > 1) out += ',';
            lua_rawgeti(L, idx, i);
            const bool ok = encode(L, -1, out, err, depth + 1);
            lua_pop(L, 1);
            if (!ok) return false;
        }
        out += ']';
        return true;
    }

    out += '{';
    bool first = true;
    lua_pushnil(L);
    while (lua_next(L, idx) != 0) {
        size_t n = 0;
        // ⛔ lua_tolstring on the key is safe: it is a string (checked above), so
        // nothing converts it in place and confuses lua_next.
        const char* k = lua_tolstring(L, -2, &n);
        if (!first) out += ',';
        first = false;
        out += jsonQuote(std::string(k, n));
        out += ':';
        if (!encode(L, -1, out, err, depth + 1)) { lua_pop(L, 2); return false; }
        lua_pop(L, 1);
    }
    out += '}';
    return true;
}

bool push(lua_State* L, const wdl_json_element* e, std::string& err, int depth)
{
    if (depth > kMaxJsonDepth) { err = "JSON nested deeper than 32"; return false; }
    if (!lua_checkstack(L, 3)) { err = "out of stack"; return false; }
    if (e->is_object()) {
        lua_createtable(L, 0, 0);
        for (int i = 0; const wdl_json_element* v = e->enum_item(i); ++i) {
            if (!push(L, v, err, depth + 1)) { lua_pop(L, 1); return false; }
            lua_setfield(L, -2, e->enum_item_name(i));
        }
        return true;
    }
    if (e->is_array()) {
        lua_createtable(L, 0, 0);
        for (int i = 0; const wdl_json_element* v = e->enum_item(i); ++i) {
            if (!push(L, v, err, depth + 1)) { lua_pop(L, 1); return false; }
            lua_rawseti(L, -2, i + 1);
        }
        return true;
    }
    if (!e->m_value) { lua_pushnil(L); return true; }
    if (e->m_value_string) { lua_pushstring(L, e->m_value); return true; }
    if (!std::strcmp(e->m_value, "true"))  { lua_pushboolean(L, 1); return true; }
    if (!std::strcmp(e->m_value, "false")) { lua_pushboolean(L, 0); return true; }
    if (!std::strcmp(e->m_value, "null"))  { lua_pushnil(L); return true; }
    char* end = nullptr;
    const double v = std::strtod(e->m_value, &end);
    if (!end || *end) { err = std::string("not a JSON value: ") + e->m_value; return false; }
    lua_pushnumber(L, v);
    return true;
}

void elementText(const wdl_json_element* e, std::string& out)
{
    if (e->is_object()) {
        out += '{';
        for (int i = 0; const wdl_json_element* v = e->enum_item(i); ++i) {
            if (i) out += ',';
            out += jsonQuote(e->enum_item_name(i));
            out += ':';
            elementText(v, out);
        }
        out += '}';
    } else if (e->is_array()) {
        out += '[';
        for (int i = 0; const wdl_json_element* v = e->enum_item(i); ++i) {
            if (i) out += ',';
            elementText(v, out);
        }
        out += ']';
    } else if (!e->m_value) {
        out += "null";
    } else if (e->m_value_string) {
        out += jsonQuote(e->m_value);
    } else {
        out += e->m_value;
    }
}

} // namespace

bool luaToJson(lua_State* L, int idx, std::string& out, std::string& err)
{
    out.clear();
    return encode(L, idx, out, err, 0);
}

bool pushJson(lua_State* L, const std::string& json, std::string& err)
{
    // ⛔ wdl_json_parser reads only an object or an array at the top ("1" is
    // "Unexpected EOF"), and a stored number or string is exactly that. So the
    // text goes in as the one entry of a list.
    const std::string wrapped = "[" + json + "]";
    wdl_json_parser p;
    const wdl_json_element* root = p.parse(wrapped.c_str(), static_cast<int>(wrapped.size()));
    JsonTreeGuard rootGuard{p, root};
    if (!root || p.m_err || !root->is_array()) {
        err = std::string("not JSON: ") + (p.m_err ? p.m_err : "empty");
        return false;
    }
    const wdl_json_element* v = root->enum_item(0);
    if (!v || root->enum_item(1)) { err = "not one JSON value"; return false; }
    return push(L, v, err, 0);
}

bool jsonScalarText(const std::string& json, std::string& out)
{
    const std::string wrapped = "[" + json + "]";
    wdl_json_parser p;
    const wdl_json_element* root = p.parse(wrapped.c_str(), static_cast<int>(wrapped.size()));
    JsonTreeGuard rootGuard{p, root};
    if (!root || !root->is_array()) return false;
    const wdl_json_element* v = root->enum_item(0);
    if (!v || !v->m_value || v->is_array() || v->is_object()) return false;
    if (v->m_value_string)                  out = v->m_value;
    else if (!std::strcmp(v->m_value, "true"))  out = "1";
    else if (!std::strcmp(v->m_value, "false")) out = "0";
    else if (!std::strcmp(v->m_value, "null"))  out.clear();
    else                                    out = v->m_value;
    return true;
}

bool parseStore(const std::string& json, std::map<std::string, std::string>& out, std::string& err)
{
    out.clear();
    wdl_json_parser p;
    const wdl_json_element* root = p.parse(json.c_str(), static_cast<int>(json.size()));
    JsonTreeGuard rootGuard{p, root};
    if (!root || p.m_err || !root->is_object()) { err = "store.json is not a JSON object"; return false; }
    for (int i = 0; const wdl_json_element* v = root->enum_item(i); ++i) {
        std::string text;
        elementText(v, text);
        out[root->enum_item_name(i)] = std::move(text);
    }
    return true;
}

std::string storeToJson(const std::map<std::string, std::string>& values)
{
    std::string o = "{";
    bool first = true;
    for (const auto& [k, v] : values) {
        if (!first) o += ",\n";
        first = false;
        o += jsonQuote(k);
        o += ':';
        o += v;
    }
    o += "}\n";
    return o;
}

} // namespace orc::ext
