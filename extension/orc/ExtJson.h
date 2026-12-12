#pragma once
//
// ⇨ ORC EXTENSIONS: JSON BETWEEN LUAU AND TEXT (plan, block B: orc.json, orc.store).
//
// Tables with keys 1..n become arrays, tables with string keys objects, an empty
// table an empty array. A table that mixes the two, a function, a cycle (more than
// kMaxDepth deep), NaN or an infinity is refused with a reason: the script gets a
// Luau error, never half a file. JSON null reads back as nil.
//
// Also the store's file (store.json): one object, each member the JSON text of one
// value, written whole and replaced in one step.

#include <map>
#include <string>

struct lua_State;

namespace orc::ext {

constexpr int kMaxJsonDepth = 32;

// The value at `idx` as JSON. False with `err` set.
bool luaToJson(lua_State* L, int idx, std::string& out, std::string& err);

// Parses `json` and pushes the value (one slot, nil for null). False with `err`
// set and nothing pushed.
bool pushJson(lua_State* L, const std::string& json, std::string& err);

// store.json: key -> JSON text of the value.
bool parseStore(const std::string& json, std::map<std::string, std::string>& out, std::string& err);
std::string storeToJson(const std::map<std::string, std::string>& values);

// A JSON string literal for `s`, quotes included.
std::string jsonQuote(const std::string& s);

// A JSON scalar as the settings page writes it: a string's text, "1"/"0" for
// true/false, a number as written, "" for null. False for an array, an object or
// text that does not parse.
bool jsonScalarText(const std::string& json, std::string& out);

} // namespace orc::ext
