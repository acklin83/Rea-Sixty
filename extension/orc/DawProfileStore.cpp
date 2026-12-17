#include "DawProfileStore.h"

#include "DawJson.h"
#include "JsonTree.h"
#include "OrcFiles.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace orc::daw {

namespace {

// A key name ("s1.3", "g84", "u2") to its place, false for one that is not. A UF1
// key has bank kUf1Bank and its index in k.
constexpr int kUf1Bank = -2;
bool parseKey(const std::string& key, int& bank, int& k, int& id)
{
    bank = k = id = -1;
    if (key.size() == 2 && key[0] == 'u') {
        bank = kUf1Bank;
        k = key[1] - '0';
        return k >= 0 && k < kUf1Keys;
    }
    if (key.size() >= 4 && key[0] == 's' && key[2] == '.') {
        bank = key[1] - '0';
        k = std::atoi(key.c_str() + 3);
        return bank >= 0 && bank < kSoftBanks && k >= 0 && k < 8;
    }
    if (key.size() >= 2 && key[0] == 'g') {
        id = std::atoi(key.c_str() + 1);
        if (id < 0 || id >= 128) return false;
        for (const auto& g : globalKeys()) if (g.id == id) return true;
    }
    return false;
}

ProfileKey keyOf(const Profile& p, int bank, int k, int id)
{
    if (bank >= 0) return p.soft[static_cast<size_t>(bank)][static_cast<size_t>(k)];
    if (bank == kUf1Bank) return ProfileKey{ p.uf1[static_cast<size_t>(k)], "" };
    return ProfileKey{ p.global[static_cast<size_t>(id)], "" };
}

bool takenName(const std::string& n, const std::vector<ProfileInfo>& all)
{
    for (const auto& p : all) if (p.name == n) return true;
    return false;
}

std::string clean(const std::string& s, size_t max)
{
    std::string o;
    for (const char c : s)
        if (static_cast<unsigned char>(c) >= 0x20) o += c;
    while (!o.empty() && o.back() == ' ') o.pop_back();
    while (!o.empty() && o.front() == ' ') o.erase(o.begin());
    if (o.size() > max) o.resize(max);
    return o;
}

} // namespace

ProfileStore& profiles()
{
    static ProfileStore s;
    static std::once_flag once;
    std::call_once(once, [] { s.load(""); });   // factory profiles until ORC loads the file
    return s;
}

const Profile* ProfileStore::factory_(const std::string& name) const
{
    for (const auto& f : factoryProfiles()) if (f.name == name) return &f;
    return nullptr;
}

ProfileStore::Own* ProfileStore::own_(const std::string& name)
{
    for (auto& o : own_list_) if (o.name == name) return &o;
    return nullptr;
}

std::shared_ptr<const Profile> ProfileStore::build_(const Own& o) const
{
    const Profile* f = factory_(o.base);
    auto p = std::make_shared<Profile>(f ? *f : Profile{});
    p->name = o.name;
    p->app  = o.app;
    for (const auto& [key, v] : o.keys) {
        int bank, k, id;
        if (!parseKey(key, bank, k, id)) continue;
        if (bank >= 0)             p->soft[static_cast<size_t>(bank)][static_cast<size_t>(k)] = v;
        else if (bank == kUf1Bank) p->uf1[static_cast<size_t>(k)] = v.action;
        else                       p->global[static_cast<size_t>(id)] = v.action;
    }
    return p;
}

void ProfileStore::rebuild_()
{
    built_.clear();
    for (const auto& f : factoryProfiles()) built_[f.name] = std::make_shared<Profile>(f);
    for (const auto& o : own_list_) built_[o.name] = build_(o);
}

void ProfileStore::load(const std::string& path)
{
    std::lock_guard<std::mutex> lk(mx_);
    path_ = path;
    own_list_.clear();
    err_.clear();
    if (!path.empty())
        if (FILE* f = std::fopen(path.c_str(), "rb")) {
            std::string json;
            char buf[4096];
            size_t n;
            while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) json.append(buf, n);
            std::fclose(f);
            wdl_json_parser jp;
            const wdl_json_element* root = jp.parse(json.c_str(), static_cast<int>(json.size()));
            JsonTreeGuard guard{jp, root};
            const wdl_json_element* arr = root ? root->get_item_by_name("profiles") : nullptr;
            for (int i = 0; arr && arr->is_array(); ++i) {
                const wdl_json_element* e = arr->enum_item(i);
                if (!e) break;
                Own o;
                if (const char* v = e->get_string_by_name("name")) o.name = v;
                if (const char* v = e->get_string_by_name("base")) o.base = v;
                if (const char* v = e->get_string_by_name("app"))  o.app = v;
                if (o.name.empty() || factory_(o.name) || !factory_(o.base) || own_(o.name)) continue;
                if (const wdl_json_element* ks = e->get_item_by_name("keys"); ks && ks->is_array())
                    for (int j = 0; const wdl_json_element* kv = ks->enum_item(j); ++j) {
                        const char* key = kv->get_string_by_name("k");
                        if (!key) continue;
                        int b, k, id;
                        if (!parseKey(key, b, k, id)) continue;
                        ProfileKey pk;
                        if (const char* a = kv->get_string_by_name("a")) pk.action = a;
                        if (const char* l = kv->get_string_by_name("l")) pk.label = l;
                        o.keys[key] = pk;
                    }
                own_list_.push_back(std::move(o));
            }
        }
    rebuild_();
}

std::string ProfileStore::save_()
{
    rebuild_();
    if (path_.empty()) return {};
    std::string j = "{\n  \"profiles\": [";
    for (size_t i = 0; i < own_list_.size(); ++i) {
        const Own& o = own_list_[i];
        j += std::string(i ? "," : "") + "\n    { \"name\": " + jsonString(o.name) + ", \"base\": " + jsonString(o.base)
           + ", \"app\": " + jsonString(o.app) + ", \"keys\": [";
        bool first = true;
        for (const auto& [key, v] : o.keys) {
            j += std::string(first ? "" : ",") + "\n        { \"k\": " + jsonString(key) + ", \"a\": "
               + jsonString(v.action) + ", \"l\": " + jsonString(v.label) + " }";
            first = false;
        }
        j += " ] }";
    }
    j += "\n  ]\n}\n";
    const std::string tmp = path_ + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return err_ = "Cannot write " + path_;
    const bool ok = std::fwrite(j.data(), 1, j.size(), f) == j.size();
    std::fclose(f);
    // ⛔ Not std::rename: on Windows it fails when the file is already there, so every save after the first one did.
    if (!ok || !orc_files::replaceFile(tmp, path_)) {
        orc_files::removeFile(tmp);
        return err_ = "Cannot write " + path_;
    }
    err_.clear();
    return {};
}

std::shared_ptr<const Profile> ProfileStore::find(const std::string& name) const
{
    std::lock_guard<std::mutex> lk(mx_);
    const auto it = built_.find(name);
    return it == built_.end() ? nullptr : it->second;
}

std::shared_ptr<const Profile> ProfileStore::base(const std::string& name) const
{
    std::lock_guard<std::mutex> lk(mx_);
    std::string b = name;
    for (const auto& o : own_list_) if (o.name == name) b = o.base;
    const auto it = built_.find(b);
    return it == built_.end() ? nullptr : it->second;
}

std::vector<ProfileInfo> ProfileStore::list() const
{
    std::lock_guard<std::mutex> lk(mx_);
    std::vector<ProfileInfo> v;
    for (const auto& f : factoryProfiles()) v.push_back({ f.name, f.name, f.app, false });
    for (const auto& o : own_list_) v.push_back({ o.name, o.base, o.app, true });
    return v;
}

std::string ProfileStore::duplicate(const std::string& from, const std::string& nameIn)
{
    const std::string name = clean(nameIn, 24);
    if (name.empty()) return "A profile needs a name.";
    const auto all = list();
    if (takenName(name, all)) return "There is a profile with that name.";
    std::lock_guard<std::mutex> lk(mx_);
    Own o;
    o.name = name;
    if (const Profile* f = factory_(from)) { o.base = f->name; o.app = f->app; }
    else if (const Own* src = own_(from))  { o = *src; o.name = name; }
    else return "No profile " + from + ".";
    own_list_.push_back(std::move(o));
    return save_();
}

std::string ProfileStore::rename(const std::string& from, const std::string& toIn)
{
    const std::string to = clean(toIn, 24);
    if (to.empty()) return "A profile needs a name.";
    if (to == from) return {};
    const auto all = list();
    if (takenName(to, all)) return "There is a profile with that name.";
    std::lock_guard<std::mutex> lk(mx_);
    Own* o = own_(from);
    if (!o) return "Only an own profile can be renamed.";
    o->name = to;
    return save_();
}

std::string ProfileStore::remove(const std::string& name)
{
    std::lock_guard<std::mutex> lk(mx_);
    for (auto it = own_list_.begin(); it != own_list_.end(); ++it)
        if (it->name == name) { own_list_.erase(it); return save_(); }
    return "Only an own profile can be deleted.";
}

std::string ProfileStore::setApp(const std::string& name, const std::string& app)
{
    std::lock_guard<std::mutex> lk(mx_);
    Own* o = own_(name);
    if (!o) return "A factory profile does not change; duplicate it first.";
    o->app = clean(app, 200);
    return save_();
}

std::string ProfileStore::setAction(const std::string& name, const std::string& key, const std::string& action)
{
    int b, k, id;
    if (!parseKey(key, b, k, id)) return "No such key.";
    std::lock_guard<std::mutex> lk(mx_);
    Own* o = own_(name);
    if (!o) return "A factory profile does not change; duplicate it first.";
    const Profile* f = factory_(o->base);
    // Only what this DAW's MCU knows (Frank 04.12.2026): its command list.
    if (f && !f->offers(action)) return "That is no command of " + f->name + ".";
    ProfileKey now = o->keys.count(key) ? o->keys[key] : (f ? keyOf(*f, b, k, id) : ProfileKey{});
    now.action = action;
    if (f && now == keyOf(*f, b, k, id)) o->keys.erase(key);
    else                                  o->keys[key] = now;
    return save_();
}

std::string ProfileStore::setLabel(const std::string& name, const std::string& key, const std::string& label)
{
    int b, k, id;
    if (!parseKey(key, b, k, id) || b < 0) return "Only a soft key has a label.";
    std::lock_guard<std::mutex> lk(mx_);
    Own* o = own_(name);
    if (!o) return "A factory profile does not change; duplicate it first.";
    const Profile* f = factory_(o->base);
    ProfileKey now = o->keys.count(key) ? o->keys[key] : (f ? keyOf(*f, b, k, id) : ProfileKey{});
    now.label = clean(label, 8);
    if (f && now == keyOf(*f, b, k, id)) o->keys.erase(key);
    else                                  o->keys[key] = now;
    return save_();
}

std::string ProfileStore::reset(const std::string& name, const std::string& key)
{
    std::lock_guard<std::mutex> lk(mx_);
    Own* o = own_(name);
    if (!o) return {};
    o->keys.erase(key);
    return save_();
}

bool ProfileStore::changed(const std::string& name, const std::string& key) const
{
    std::lock_guard<std::mutex> lk(mx_);
    for (const auto& o : own_list_) if (o.name == name) return o.keys.count(key) != 0;
    return false;
}

std::string ProfileStore::lastError() const
{
    std::lock_guard<std::mutex> lk(mx_);
    return err_;
}

} // namespace orc::daw
