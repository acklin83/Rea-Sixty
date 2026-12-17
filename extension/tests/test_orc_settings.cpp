// ORC's settings page (docs/orc-settings-web-plan.md): the model against the files
// in a scratch HOME, the server over a real socket.
//
// ⛔ ONLY PORTS THIS TEST WAS GIVEN BY THE SYSTEM, AND HOME ON A SCRATCH FOLDER. No
// rme::manager link, no surface, no Hue, OBS or DynaMount worker: nothing here can
// reach a real program (memory never-send-osc-on-franks-mac). MoreMe's remote only
// starts on ports from freePort, nobody listening.

#include "OrcSock.h"

#include "../orc/OrcActions.h"
#include "../orc/OrcLight.h"
#include "../orc/OrcMedia.h"
#include "Bindings.h"
#include "BindingsHost.h"
#include "DynaMountManager.h"
#include "ExtActions.h"
#include "ExtHost.h"
#include "ExtInstall.h"
#include "ExtMarket.h"
#include "ExtPackage.h"
#include "HueManager.h"
#include "ObsManager.h"
#include "OrcConfig.h"
#include "OrcFiles.h"
#include "OrcHandover.h"
#include "OrcModes.h"
#include "OrcProfile.h"
#include "OrcSettingsModel.h"
#include "Performers.h"
#include "PhonesServer.h"
#include "RmeBuiltins.h"
#include "RmeInput.h"
#include "RmeManager.h"
#include "RmeSoftKeys.h"
#include "SettingsServer.h"
#include "Sha256.h"

#include "TestScratch.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <vector>

static int g_fail = 0;
#define EXPECT(cond) do { if (!(cond)) { \
    std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

namespace bnd  = uf8::bindings;
namespace dyna = uf8::dynamount;
namespace hue  = uf8::hue;
namespace ph   = orc::phones;
namespace rme  = reasixty::rme;
namespace set  = orc::settings;
using clk = std::chrono::steady_clock;
using orc::sock::kNone;
using orc::sock::sock_t;

static int pollOne(pollfd& p, int ms)
{
    std::vector<pollfd> one{ p };
    const int r = orc::sock::pollAll(one, ms);
    p = one[0];
    return r;
}

static bool has(const std::string& s, const std::string& what) { return s.find(what) != std::string::npos; }
static bool fileExists(const std::string& p) { struct stat sb{}; return ::stat(p.c_str(), &sb) == 0; }
static std::string file(const std::string& p) { return orc_handover::readFile(p); }

static int freePort(int type)
{
    const sock_t fd = ::socket(AF_INET, type, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a));
    socklen_t len = sizeof(a);
    ::getsockname(fd, reinterpret_cast<sockaddr*>(&a), &len);
    orc::sock::closeSock(fd);
    return ntohs(a.sin_port);
}

static sock_t connectTo(int port)
{
    const sock_t fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(static_cast<std::uint16_t>(port));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) { orc::sock::closeSock(fd); return kNone; }
    return fd;
}

// One request, with its answer.
static std::string http(int port, const std::string& path, const std::string& headers)
{
    const sock_t fd = connectTo(port);
    if (fd == kNone) return {};
    const std::string req = "GET " + path + " HTTP/1.1\r\n" + headers + "\r\n";
    orc::sock::sendSome(fd, req.data(), req.size());
    std::string in;
    const auto end = clk::now() + std::chrono::seconds(3);
    while (clk::now() < end) {
        pollfd p{ fd, POLLIN, 0 };
        if (pollOne(p, 50) <= 0) continue;
        char buf[8192];
        const long n = orc::sock::recvSome(fd, buf, sizeof(buf));
        if (n <= 0) break;
        in.append(buf, static_cast<std::size_t>(n));
    }
    orc::sock::closeSock(fd);
    return in;
}

// A browser: the upgrade, masked text frames.
struct Browser {
    sock_t fd = kNone;
    std::string in;
    bool connect(int port, const std::string& path, const std::string& host)
    {
        fd = connectTo(port);
        if (fd == kNone) return false;
        const std::string req = "GET " + path + " HTTP/1.1\r\nHost: " + host + "\r\nUpgrade: websocket\r\n"
            "Connection: Upgrade\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n";
        orc::sock::sendSome(fd, req.data(), req.size());
        const auto end = clk::now() + std::chrono::seconds(3);
        while (clk::now() < end && in.find("\r\n\r\n") == std::string::npos) readSome(50);
        const std::size_t e = in.find("\r\n\r\n");
        if (e == std::string::npos) return false;
        const bool ok = in.compare(0, 12, "HTTP/1.1 101") == 0;
        in.erase(0, e + 4);
        return ok;
    }
    void readSome(int ms)
    {
        pollfd p{ fd, POLLIN, 0 };
        if (pollOne(p, ms) <= 0) return;
        char buf[65536];
        const long n = orc::sock::recvSome(fd, buf, sizeof(buf));
        if (n > 0) in.append(buf, static_cast<std::size_t>(n));
    }
    void sendText(const std::string& s)
    {
        const unsigned char mask[4] = { 1, 2, 3, 4 };
        std::string f;
        f.push_back(static_cast<char>(0x81));
        f.push_back(static_cast<char>(0x80 | s.size()));
        for (const unsigned char m : mask) f.push_back(static_cast<char>(m));
        for (std::size_t i = 0; i < s.size(); ++i) f.push_back(static_cast<char>(s[i] ^ mask[i & 3]));
        orc::sock::sendSome(fd, f.data(), f.size());
    }
    // The newest whole text message within `ms`, "" for none.
    std::string message(int ms)
    {
        std::string got;
        const auto end = clk::now() + std::chrono::milliseconds(ms);
        while (clk::now() < end) {
            readSome(20);
            for (;;) {
                if (in.size() < 2) break;
                const auto b1 = static_cast<unsigned char>(in[1]);
                std::size_t len = b1 & 0x7F, off = 2;
                if (len == 126) {
                    if (in.size() < 4) break;
                    len = (static_cast<unsigned char>(in[2]) << 8) | static_cast<unsigned char>(in[3]);
                    off = 4;
                } else if (len == 127) {
                    if (in.size() < 10) break;
                    len = 0;
                    for (int i = 2; i < 10; ++i) len = (len << 8) | static_cast<unsigned char>(in[static_cast<std::size_t>(i)]);
                    off = 10;
                }
                if (in.size() < off + len) break;
                got = in.substr(off, len);
                in.erase(0, off + len);
            }
            if (!got.empty()) return got;
        }
        return got;
    }
    ~Browser() { if (fd != kNone) orc::sock::closeSock(fd); }
};

static void testAllowed()
{
    using set::requestAllowed;
    EXPECT(requestAllowed("127.0.0.1", "", "", "127.0.0.1:5000", "", 5000));
    EXPECT(requestAllowed("127.0.0.1", "", "", "127.0.0.1:5000", "http://127.0.0.1:5000", 5000));
    EXPECT(!requestAllowed("192.168.1.5", "", "", "127.0.0.1:5000", "", 5000));                      // from the network
    EXPECT(!requestAllowed("127.0.0.1", "8.8.8.8", "", "127.0.0.1:5000", "", 5000));                 // a proxy on this Mac
    EXPECT(!requestAllowed("127.0.0.1", "", "8.8.8.8", "127.0.0.1:5000", "", 5000));
    EXPECT(!requestAllowed("127.0.0.1", "", "", "localhost:5000", "", 5000));                        // a name that could be rebound
    EXPECT(!requestAllowed("127.0.0.1", "", "", "evil.example.com:5000", "", 5000));
    EXPECT(!requestAllowed("127.0.0.1", "", "", "127.0.0.1:5001", "", 5000));
    EXPECT(!requestAllowed("127.0.0.1", "", "", "127.0.0.1:5000", "http://127.0.0.1:8088", 5000));   // another page on this Mac
    EXPECT(!requestAllowed("127.0.0.1", "", "", "127.0.0.1:5000", "http://evil.example.com", 5000));
    EXPECT(!requestAllowed("127.0.0.1", "", "", "127.0.0.1:5000", "null", 5000));
}

static void testRmeEdits()
{
    set::Context c;
    set::apply(R"({"t":"rme","f":"host","v":"10.0.0.7"})", c);
    EXPECT(rme::manager().config().host == "10.0.0.7");
    EXPECT(has(file(orc::rmeConfigPath()), "10.0.0.7"));

    // Nothing changed, nothing written.
    std::remove(orc::rmeConfigPath().c_str());
    set::apply(R"({"t":"rme","f":"host","v":"10.0.0.7"})", c);
    EXPECT(!fileExists(orc::rmeConfigPath()));

    // Ports: a refused one leaves the old and says why.
    const int before = rme::manager().config().sendPort;
    set::apply(R"({"t":"rme","f":"sendPort","v":"70000"})", c);
    EXPECT(rme::manager().config().sendPort == before);
    EXPECT(has(c.error, "1 to 65535"));
    set::apply(R"({"t":"rme","f":"sendPort","v":"7111"})", c);
    EXPECT(rme::manager().config().sendPort == 7111);
    EXPECT(c.error.empty());

    // The clamps.
    set::apply(R"({"t":"rme","f":"uf1PotSpeed","v":"5"})", c);
    EXPECT(rme::manager().config().uf1PotSpeed == rme::Config::kPotSpeedMax);
    set::apply(R"({"t":"rme","f":"uf8PotSpeed","v":"0.01"})", c);
    EXPECT(rme::manager().config().uf8PotSpeed == rme::Config::kPotSpeedMin);
    set::apply(R"({"t":"rme","f":"sleepMinutes","v":"0"})", c);
    EXPECT(rme::manager().config().sleepMinutes == 1);
    set::apply(R"({"t":"rme","f":"sleepMinutes","v":"500"})", c);
    EXPECT(rme::manager().config().sleepMinutes == 99);
    // The UF8's LAYER places: TotalMix / DAW, nothing, the next DAW slot (where the
    // bridge ships); an id that is no UF8 face here, or a place out of range, is refused.
    set::apply(R"({"t":"rme","f":"layerKey","i":5,"v":"ground"})", c);
    EXPECT(rme::manager().config().layerKeys[5] == "ground");
    set::apply(R"({"t":"rme","f":"layerKey","i":1,"v":""})", c);
    EXPECT(rme::manager().config().layerKeys[1].empty());
    c.error.clear();
    set::apply(R"({"t":"rme","f":"layerKey","i":2,"v":"ch.nowhere.x"})", c);
    EXPECT(!c.error.empty() && rme::manager().config().layerKeys[2] == "ch.stoersender.dynamount");
    c.error.clear();
    set::apply(R"({"t":"rme","f":"layerKey","i":6,"v":"ground"})", c);
    EXPECT(!c.error.empty());
    c.error.clear();
    // Letters are no number: nothing changes.
    const double step = rme::manager().config().jogStepDb;
    set::apply(R"({"t":"rme","f":"jogStepDb","v":"abc"})", c);
    EXPECT(rme::manager().config().jogStepDb == step);

    // The switches.
    set::apply(R"({"t":"rme","f":"uf8Enabled","v":"0"})", c);
    EXPECT(!rme::manager().config().uf8Enabled);
    set::apply(R"({"t":"rme","f":"uf8Enabled","v":"1"})", c);
    EXPECT(rme::manager().config().uf8Enabled);

    // ⛔ A target the live list cannot contain stays in the file and shows nothing.
    set::apply(R"({"t":"pot","i":0,"f":"target","v":"input:99"})", c);
    EXPECT(rme::manager().config().vpots[0].target == "input:99");
    const std::string st = set::stateJson(c);
    EXPECT(has(st, R"("pots":[{"target":null)"));
    set::apply(R"({"t":"rme","f":"host","v":"10.0.0.8"})", c);
    EXPECT(has(file(orc::rmeConfigPath()), "input:99"));

    // A push that is no entry is refused.
    const std::string push = rme::manager().config().vpots[0].push;
    set::apply(R"({"t":"pot","i":0,"f":"push","v":"explode"})", c);
    EXPECT(rme::manager().config().vpots[0].push == push);
    set::apply(R"({"t":"pot","i":0,"f":"push","v":"mute"})", c);
    EXPECT(rme::manager().config().vpots[0].push == "mute");
    // Out of range does nothing, and does not crash.
    set::apply(R"({"t":"pot","i":99,"f":"target","v":"main"})", c);
    set::apply(R"({"t":"submixKey","i":99,"v":"main"})", c);
    set::apply(R"({"t":"colour","i":99,"v":"1"})", c);
    set::apply("not json at all", c);

    set::apply(R"({"t":"submixKey","i":2,"v":"phones1"})", c);
    EXPECT(rme::manager().config().uf8SubmixKeys[2] == "phones1");
    set::apply(R"({"t":"colour","i":3,"v":"5"})", c);
    EXPECT(rme::manager().config().colourMap[3] == 5);
}

static void testKeys()
{
    set::Context c;
    const int layer = bnd::getActiveLayer();
    set::apply(R"({"t":"keyAction","k":0,"v":"sleep_now"})", c);
    bnd::Binding bd = bnd::getBinding(layer, bnd::ButtonId::Uf1Rwd);
    EXPECT(bd.shortPress[0].type == bnd::ActionType::Builtin);
    EXPECT(bd.shortPress[0].action == "sleep_now");
    EXPECT(has(set::stateJson(c), R"("keys":[{"n":"Rewind","action":"sleep_now")"));

    // Off is the lamp's own Off; a colour is bright when active, dim otherwise.
    set::apply(R"({"t":"keyLed","k":0,"active":1,"v":"2"})", c);
    bd = bnd::getBinding(layer, bnd::ButtonId::Uf1Rwd);
    EXPECT(bd.brightness == bnd::Brightness::Bright);
    EXPECT(bd.color[0] == 0xFF && bd.color[1] == 0);
    set::apply(R"({"t":"keyLed","k":0,"active":0,"v":"3"})", c);
    bd = bnd::getBinding(layer, bnd::ButtonId::Uf1Rwd);
    EXPECT(bd.inactiveBrightness == bnd::Brightness::Dim);
    EXPECT(bd.inactiveColor[1] == 0xFF);
    set::apply(R"({"t":"keyLed","k":0,"active":1,"v":"0"})", c);
    EXPECT(bnd::getBinding(layer, bnd::ButtonId::Uf1Rwd).brightness == bnd::Brightness::Off);

    // A key's action cleared is None; so is an action ORC cannot run.
    set::apply(R"({"t":"keyAction","k":0,"v":""})", c);
    EXPECT(has(set::stateJson(c), R"("keys":[{"n":"Rewind","action":"")"));
    bd = bnd::getBinding(layer, bnd::ButtonId::Uf1Rwd);
    bd.shortPress[0].type = bnd::ActionType::Builtin;
    bd.shortPress[0].action = "some_reaper_thing";
    bnd::setBinding(layer, bnd::ButtonId::Uf1Rwd, bd);
    EXPECT(has(set::stateJson(c), R"("keys":[{"n":"Rewind","action":"")"));
    set::apply(R"({"t":"keyAction","k":99,"v":"sleep_now"})", c);
}

// ⇨ THE MEDIA KEYS (orc/OrcMedia.h, Frank 15.11.2026): on the page, on a key, and
// the jog wheel on the system volume, which only the jog's list offers.
static void testMediaKeys()
{
    set::Context c;
    const std::string js = set::stateJson(c);
    for (const char* n : { "media_play_pause", "media_next", "media_previous",
                           "media_volume_up", "media_volume_down", "media_mute" }) {
        EXPECT(std::string(bnd::builtinCategory(n)) == "Media");
        EXPECT(has(js, std::string("{\"a\":\"") + n + "\""));
        EXPECT(orc::offersAction(n));
    }
    EXPECT(!orc::offersAction("some_reaper_thing"));

    const int layer = bnd::getActiveLayer();
    set::apply(R"({"t":"keyAction","k":0,"v":"media_previous"})", c);
    const bnd::Binding bd = bnd::getBinding(layer, bnd::ButtonId::Uf1Rwd);
    EXPECT(bd.shortPress[0].action == "media_previous");
    EXPECT(orc::runsSlot(bd, 0) != nullptr);
    // ⛔ Rea-Sixty's side-car must leave it to REAPER: orcKeySlot stays at rme_.
    EXPECT(bnd::orcKeySlot(bd, 0) == nullptr);
    EXPECT(has(set::stateJson(c), R"("keys":[{"n":"Rewind","action":"media_previous")"));

    // The jog's list has the system volume; the pots' list does not.
    EXPECT(has(js, R"("jogTargets":[{"s":"","l":"None"},{"s":"system","l":"System volume"})"));
    EXPECT(has(js, R"("targets":[{"s":"","l":"None"},{"s":"main")"));
    set::apply(R"({"t":"rme","f":"jogTarget","v":"system"})", c);
    EXPECT(orc::media::jogIsSystem(rme::manager().config().jogTarget));
    EXPECT(has(set::stateJson(c), R"("jogTarget":"system")"));
    set::apply(R"({"t":"rme","f":"jogTarget","v":"main"})", c);
    EXPECT(has(set::stateJson(c), R"("jogTarget":"main")"));
    set::apply(R"({"t":"keyAction","k":0,"v":""})", c);
}

static void testSoftKeys()
{
    set::Context c;
    const int bank = bnd::kUf1RmeBankBase + 5;
    const auto slot = [&](int i) { return bnd::getUf1SoftBankSlot(bank, i); };

    set::apply(R"({"t":"skFactory","b":5})", c);
    // The first half's label is the key's own, the second half's its set's.
    set::apply(R"({"t":"skLabel","b":5,"h":0,"i":1,"v":"One"})", c);
    EXPECT(slot(1).label == "One");
    EXPECT(slot(1).labelIsUserSet);
    set::apply(R"({"t":"skLabel","b":5,"h":1,"i":1,"v":"Two"})", c);
    EXPECT(slot(1).shortPress[1].label == "Two");
    EXPECT(slot(1).label == "One");

    // A label nobody typed follows the action; a typed one stays.
    set::apply(R"({"t":"skAction","b":5,"h":0,"i":1,"v":"sleep_now"})", c);
    EXPECT(slot(1).shortPress[0].action == "sleep_now");
    EXPECT(slot(1).label == "One");
    set::apply(R"({"t":"skLabel","b":5,"h":0,"i":1,"v":""})", c);
    EXPECT(!slot(1).labelIsUserSet);

    // The colour belongs to the key: a new action keeps it.
    set::apply(R"({"t":"skLed","b":5,"h":0,"i":1,"active":1,"v":"2"})", c);
    EXPECT(slot(1).shortPress[0].led.hasActive);
    set::apply(R"({"t":"skAction","b":5,"h":0,"i":1,"v":""})", c);
    EXPECT(slot(1).shortPress[0].led.hasActive);
    EXPECT(slot(1).shortPress[0].led.color[0] == 0xFF);
    // Clearing the second half's action clears its label too.
    set::apply(R"({"t":"skAction","b":5,"h":1,"i":1,"v":"sleep_now"})", c);
    set::apply(R"({"t":"skAction","b":5,"h":1,"i":1,"v":""})", c);
    EXPECT(slot(1).shortPress[1].label.empty());

    // One name, both halves.
    set::apply(R"({"t":"skName","b":5,"v":"Cue"})", c);
    EXPECT(bnd::getUf1SoftBankName(bank, 0) == "Cue");
    EXPECT(bnd::getUf1SoftBankName(bank, 1) == "Cue");

    // A submix bank: the action is the output. Leaving it takes the outputs along.
    set::apply(R"({"t":"skKind","b":5,"v":"4"})", c);
    EXPECT(bnd::getUf1SoftBankDynamic(bank, 0) == bnd::DynamicBankKind::RmeSubmixes);
    EXPECT(bnd::getUf1SoftBankDynamic(bank, 1) == bnd::DynamicBankKind::None);
    set::apply(R"({"t":"skAction","b":5,"h":1,"i":2,"v":"phones2"})", c);
    EXPECT(rme::softkeys::submixSpec(bank, 6) == "phones2");
    set::apply(R"({"t":"skKind","b":5,"v":"0"})", c);
    EXPECT(bnd::getUf1SoftBankDynamic(bank, 0) == bnd::DynamicBankKind::None);
    EXPECT(rme::softkeys::submixSpec(bank, 6).empty());

    // A bank of snapshots has no label or action of its own.
    set::apply(R"({"t":"skKind","b":5,"v":"1"})", c);
    EXPECT(has(set::stateJson(c), R"("kind":1,"name":"Cue")"));
    set::apply(R"({"t":"skKind","b":5,"v":"0"})", c);

    // Factory: this bank only.
    const int other = bnd::kUf1RmeBankBase + 6;
    set::apply(R"({"t":"skName","b":6,"v":"Stays"})", c);
    set::apply(R"({"t":"skFactory","b":5})", c);
    EXPECT(bnd::getUf1SoftBankName(bank, 0).empty());
    EXPECT(bnd::getUf1SoftBankName(other, 0) == "Stays");
    // Out of range does nothing.
    set::apply(R"({"t":"skName","b":99,"v":"x"})", c);
    set::apply(R"({"t":"skLabel","b":5,"h":7,"i":1,"v":"x"})", c);
    set::apply(R"({"t":"skLabel","b":5,"h":0,"i":7,"v":"x"})", c);

    // What was edited is in orc.json.
    EXPECT(has(file(bnd::configPath()), "Stays"));
}

static void testModes()
{
    set::Context c;
    // ⛔ The password goes in, never out.
    set::apply(R"({"t":"obsPassword","v":"s3cret-word"})", c);
    EXPECT(reasixty::obs::manager().password() == "s3cret-word");
    const std::string st = set::stateJson(c);
    EXPECT(!has(st, "s3cret-word"));
    EXPECT(has(st, R"("hasPassword":true)"));
    set::apply(R"({"t":"obsPassword","v":""})", c);
    EXPECT(has(set::stateJson(c), R"("hasPassword":false)"));
    const int port = reasixty::obs::manager().config().port;
    set::apply(R"({"t":"obs","f":"port","v":"99999"})", c);
    EXPECT(reasixty::obs::manager().config().port == port);
    EXPECT(has(c.error, "1 to 65535"));
    set::apply(R"({"t":"obs","f":"host","v":"10.1.1.1"})", c);
    EXPECT(reasixty::obs::manager().config().host == "10.1.1.1");

    // One field of a stand changes that field.
    auto& dm = dyna::manager();
    set::apply(R"({"t":"dyna","i":2,"f":"name","v":"Vocal"})", c);
    set::apply(R"({"t":"dyna","i":2,"f":"ip","v":"10.2.2.2"})", c);
    set::apply(R"({"t":"dyna","i":2,"f":"colour","v":"3"})", c);
    set::apply(R"({"t":"dyna","i":2,"f":"on","v":"1"})", c);
    const auto in = dm.info(2);
    EXPECT(in.enabled && in.name == "Vocal" && in.ip == "10.2.2.2" && in.color == 3);
    EXPECT(has(file(orc::modes::dir() + "/dynamount_devices"), "10.2.2.2"));
    set::apply(R"({"t":"dyna","i":2,"f":"on","v":"0"})", c);
    EXPECT(!dm.info(2).enabled);
    set::apply(R"({"t":"dynaFill","v":"1"})", c);
    EXPECT(dm.fillDir() == dyna::FillDir::Right);
    EXPECT(orc::modes::read("dynamount_fill") == "R");
    set::apply(R"({"t":"presetName","i":1,"v":"Take"})", c);
    EXPECT(dm.preset(1).name == "Take");
    set::apply(R"({"t":"dyna","i":99,"f":"name","v":"x"})", c);

    // Hue: the labels' lengths, the roles.
    auto& hm = hue::manager();
    set::apply(R"({"t":"hueSlot","i":0,"f":"label","v":"Much too long a label"})", c);
    EXPECT(hm.slot(0).label.size() == static_cast<std::size_t>(hue::kLabelChars));
    set::apply(R"({"t":"hueSlot","i":0,"f":"on","v":"1"})", c);
    EXPECT(hm.slot(0).enabled);
    set::apply(R"({"t":"hueSceneLabel","i":0,"v":"Much too long a label"})", c);
    EXPECT(hm.sceneSlot(0).label.size() == 12);
    set::apply(R"({"t":"hueControls","f":"pot","v":"2"})", c);
    EXPECT(hm.controls().pot == hue::PotRole::Warmth);
    set::apply(R"({"t":"hueControls","f":"flip","v":"3"})", c);
    EXPECT(hm.controls().potFlip == hue::PotRole::Off);
    set::apply(R"({"t":"hueFill","v":"1"})", c);
    EXPECT(hm.fillDir() == hue::HueManager::FillDir::Right);
    set::apply(R"({"t":"hueTarget","i":0,"v":""})", c);
    set::apply(R"({"t":"hueScene","i":0,"v":""})", c);
    // No file for REAPER: nothing imported, and it says so.
    set::apply(R"({"t":"import"})", c);
    EXPECT(c.importResult == "0 values imported");
}

static void testMoreme()
{
    set::Context c;
    c.ownPort = freePort(SOCK_STREAM);
    ph::Settings s;
    s.webPort  = freePort(SOCK_STREAM);
    s.sendPort = freePort(SOCK_DGRAM);   // ⛔ nobody there: never 7003/7004
    s.recvPort = freePort(SOCK_DGRAM);
    ph::server().apply(s, "");

    // The first switch-on makes a PIN.
    set::apply(R"({"t":"mmOn","v":"1"})", c);
    const std::string pin = ph::server().pin();
    EXPECT(pin.size() == 4);
    EXPECT(ph::loadPin() == pin);
    EXPECT(ph::server().settings().enabled);
    EXPECT(has(file(ph::settingsPath()), "\"enabled\": true"));

    // A PIN that is none: the old one stays, the page says why.
    set::apply(R"({"t":"mmPin","v":"12"})", c);
    EXPECT(ph::server().pin() == pin);
    EXPECT(has(c.error, "4 to 8 digits"));
    set::apply(R"({"t":"mmPin","v":"123a"})", c);
    EXPECT(ph::server().pin() == pin);
    set::apply(R"({"t":"mmPin","v":"123456"})", c);
    EXPECT(ph::server().pin() == "123456");
    EXPECT(c.error.empty());

    // The window's own port is not for MoreMe.
    const int web = ph::server().settings().webPort;
    set::apply(("{\"t\":\"mmPort\",\"f\":\"webPort\",\"v\":\"" + std::to_string(c.ownPort) + "\"}").c_str(), c);
    EXPECT(ph::server().settings().webPort == web);
    EXPECT(!c.error.empty());
    set::apply(R"({"t":"mmPort","f":"webPort","v":"99999"})", c);
    EXPECT(ph::server().settings().webPort == web);

    // Studio Control's address comes once the page is served.
    {
        const auto end = clk::now() + std::chrono::seconds(3);
        while (clk::now() < end && !ph::server().status().listening)
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        EXPECT(has(set::stateJson(c), "/desk?embed=1"));
    }

    // What a page sends: quotes escaped, the rest as UTF-8, a backslash as \\u005c
    // because wdl_json_parser reads two backslashes as a quote.
    set::apply(R"({"t":"mmStudio","v":"Störsender \"A\" \u005c B"})", c);
    EXPECT(ph::server().settings().studio == "Störsender \"A\" \\ B");
    // And back out, so the page reads what it wrote.
    EXPECT(has(set::stateJson(c), R"("studio":"Störsender \"A\" \\ B")"));
    // ⛔ Names for Phones 1-4 are gone: a file from before is read without them, and
    // the next save drops them.
    {
        const std::string before = file(ph::settingsPath());
        const std::size_t end = before.rfind('}');
        orc_handover::writeFile(ph::settingsPath(), before.substr(0, end) + ",\n  \"names\": [\"Adi\", \"\", \"\", \"\"]\n}\n");
        ph::Settings old;
        EXPECT(ph::loadSettings(old));
        EXPECT(old.studio == ph::server().settings().studio);
        ph::saveSettings(old);
        EXPECT(!has(file(ph::settingsPath()), "Adi"));
        EXPECT(!has(set::stateJson(c), "\"names\""));
    }

    // The logo: through importLogo unchanged; a wrong type says why.
    set::logoChosen("/tmp/not-a-picture.txt", c);
    EXPECT(has(c.error, "PNG"));
    const std::string png = orc::supportDir() + "/source.png";
    orc_handover::writeFile(png, "not really a png");
    const int stamp = c.logoStamp;
    set::logoChosen(png, c);
    EXPECT(c.error.empty());
    EXPECT(ph::server().settings().logo == "moreme-logo.png");
    EXPECT(c.logoStamp == stamp + 1);
    std::string type;
    EXPECT(ph::logoData(type) == "not really a png");
    EXPECT(type == "image/png");
    set::apply(R"({"t":"mmLogoDefault"})", c);
    EXPECT(ph::server().settings().logo.empty());
    EXPECT(ph::logoData(type).empty());

    set::apply(R"({"t":"mmOn","v":"0"})", c);
    EXPECT(!ph::server().settings().enabled);
    EXPECT(!has(set::stateJson(c), "/desk?embed=1"));
    ph::server().stop();
}

// ⛔ rme.json: Rea-Sixty reads it about once a second while ORC writes it, from two
// threads at times (the settings, the surface loop). A reader only ever sees a
// whole file, and no temporary file stays behind.
static void testRmeJsonWhole()
{
    rme::Config one = rme::manager().config(), two = one;
    one.host = "one.example";
    two.host = "two.example";
    EXPECT(orc::saveRmeConfig(one));   // what is in the file before the race starts
    std::atomic<bool> run{true};
    std::thread w1([&] { while (run.load()) orc::saveRmeConfig(one); });
    std::thread w2([&] { while (run.load()) orc::saveRmeConfig(two); });
    int reads = 0, broken = 0;
    const auto end = clk::now() + std::chrono::milliseconds(400);
    while (clk::now() < end) {
        rme::Config got;
        const std::string json = file(orc::rmeConfigPath());
#if defined(_WIN32)
        // The moment of the swap can refuse the open there. That is no reading, and
        // the reader asks again (reasixty_rmeLoadConfig_); half a file would be wrong.
        if (json.empty()) { ++reads; continue; }
#endif
        if (json.empty() || !rme::configFromJson(json, got)
            || (got.host != one.host && got.host != two.host)) ++broken;
        ++reads;
    }
    run.store(false);
    w1.join();
    w2.join();
    EXPECT(reads > 10);
    if (broken) std::printf("FAIL %d of %d reads of rme.json were not a whole file\n", broken, reads);
    EXPECT(broken == 0);
    EXPECT(orc::saveRmeConfig(rme::manager().config()));
    bool leftover = false;
    for (const auto& e : std::filesystem::directory_iterator(orc::supportDir()))
        if (e.path().filename().string().find("rme.json.") == 0) leftover = true;
    EXPECT(!leftover);
}

// ⇨ THE LAMP COLOURS (Frank 23.11.2026, forum): SEND/PLUG-IN in rme.json, the
// bank keys in orc.json, both through the page's colour menus.
static void testKeyColours()
{
    set::Context c;
    set::apply(R"({"t":"submixLed","i":3,"active":1,"v":"2"})", c);       // Red
    set::apply(R"({"t":"submixLed","i":3,"active":0,"v":"4"})", c);       // Blue
    auto k = rme::manager().config().uf8SubmixLeds[3];
    EXPECT(k.on == 0xFF0000 && k.onBri == 2 && k.off == 0x0000FF && k.offBri == 1);
    set::apply(R"({"t":"submixLed","i":3,"active":0,"v":"0"})", c);       // Off
    k = rme::manager().config().uf8SubmixLeds[3];
    EXPECT(k.off == 0x0000FF && k.offBri == 0 && k.on == 0xFF0000);
    set::apply(R"({"t":"submixLed","i":9,"active":1,"v":"2"})", c);       // no such key
    EXPECT(has(set::stateJson(c), "\"submixLed\":["));

    set::apply(R"({"t":"skBankLed","b":2,"active":1,"v":"3"})", c);       // Green
    set::apply(R"({"t":"skBankLed","b":2,"active":0,"v":"0"})", c);       // Off
    bnd::SubBankLed b = bnd::getRmeBankLed(2);
    EXPECT(b.color[0] == 0 && b.color[1] == 0xFF && b.color[2] == 0);
    EXPECT(b.brightness == bnd::Brightness::Bright && b.inactiveBrightness == bnd::Brightness::Off);
    EXPECT(has(file(orc::supportDir() + "/orc.json"), "\"rme_bank_leds\""));
    // From the file again, as the next start (and Rea-Sixty) read it.
    bnd::load();
    b = bnd::getRmeBankLed(2);
    EXPECT(b.color[1] == 0xFF && b.inactiveBrightness == bnd::Brightness::Off);
    // The bank back to the factory takes its colours along.
    set::apply(R"({"t":"skFactory","b":2})", c);
    b = bnd::getRmeBankLed(2);
    EXPECT(b.color[0] == 0xFF && b.color[1] == 0xFF && b.inactiveBrightness == bnd::Brightness::Dim);
    EXPECT(bnd::getRmeBankLed(-1).brightness == bnd::Brightness::Bright);
}

// ⇨ PROFILES (OrcProfile.h): pack, check, and the import at the next start.
static void testProfile()
{
    namespace pr = orc::profile;
    {
        bool ok = false;
        const std::string bin("\x00\xFF\x10 Gr\xFCn\n", 9);
        EXPECT(pr::base64Decode(reasixty::base64Encode(bin.data(), bin.size()), ok) == bin && ok);
        pr::base64Decode("ab$c", ok);
        EXPECT(!ok);
    }
    std::vector<pr::File> files;
    pr::Info info;
    std::string err;
    EXPECT(!pr::unpack("{}", files, info, err) && !err.empty());
    EXPECT(!pr::unpack(R"({"format":"orc-profile","version":2,"files":{}})", files, info, err));
    EXPECT(has(err, "newer"));
    EXPECT(!pr::unpack(pr::pack({ { "orc.json", "{}" } }, pr::Info{ 1, "x", "y" }), files, info, err));
    EXPECT(!pr::unpack(R"({"format":"orc-profile","version":1,"files":{"orc.json":"*","rme.json":""}})",
                       files, info, err));
    EXPECT(pr::unpack(pr::pack({ { "orc.json", "A" }, { "rme.json", "B" } }, pr::Info{ 1, "1.7", "now" }),
                      files, info, err));
    EXPECT(files.size() == 2 && files[0].data == "A" && info.orc == "1.7" && info.created == "now");

    // The connection stays the computer's, the rest is the profile's.
    {
        rme::Config here, there;
        here.enabled = true;  here.host = "127.0.0.1";  here.sendPort = 7001; here.recvPort = 9001;
        there.enabled = false; there.host = "10.0.0.9"; there.sendPort = 1;   there.recvPort = 2;
        there.uf8SubmixKeys[0] = "main";
        there.jogStepDb = 2.5;
        rme::Config m;
        EXPECT(rme::configFromJson(pr::mergeRme(rme::configToJson(here), rme::configToJson(there)), m));
        EXPECT(m.enabled && m.host == "127.0.0.1" && m.sendPort == 7001 && m.recvPort == 9001);
        EXPECT(m.uf8SubmixKeys[0] == "main" && m.jogStepDb == 2.5);
        ph::Settings a, b, r;
        a.enabled = true; a.webPort = 8100; a.studio = "Here";
        b.enabled = false; b.webPort = 1; b.studio = "There"; b.logo = "moreme-logo.svg";
        EXPECT(ph::parseSettings(pr::mergeMoreMe(ph::settingsJson(a), ph::settingsJson(b)), r));
        EXPECT(r.enabled && r.webPort == 8100 && r.studio == "There" && r.logo == "moreme-logo.svg");
    }

    // Export, change things, import: the files come back, the connection does not.
    const std::string d = orc::supportDir();
    rme::Config cfg = rme::manager().config();
    cfg.uf8SubmixKeys[7] = "output:3";
    cfg.host = "127.0.0.1";
    EXPECT(orc::saveRmeConfig(cfg));
    EXPECT(orc_handover::writeFile(d + "/moreme-performers.json", "{\"performers\":[]}"));
    orc::modes::write("dynamount_presets", "profile-presets");
    const std::string out = d + "/test." + pr::kExtension;
    EXPECT(pr::exportTo(out, err));
    EXPECT(pr::check(out, info, err) && info.version == 1);
    const std::string orcJson = file(d + "/orc.json");

    cfg.uf8SubmixKeys[7] = "";
    cfg.host = "192.168.1.5";
    EXPECT(orc::saveRmeConfig(cfg));
    orc_files::removeFile(d + "/moreme-performers.json");
    orc::modes::write("dynamount_presets", "other");
    EXPECT(orc_handover::writeFile(d + "/orc.json", "{\"version\": 1}"));

    EXPECT(pr::applyStaged().empty());                     // nothing staged
    EXPECT(pr::stage(out, err));
    EXPECT(fileExists(d + "/profile-import.orcprofile"));
    const std::string line = pr::applyStaged();
    EXPECT(has(line, "Profile imported") && line == pr::lastApplied());
    EXPECT(!fileExists(d + "/profile-import.orcprofile"));
    EXPECT(file(d + "/orc.json") == orcJson);
    EXPECT(fileExists(d + "/moreme-performers.json"));
    EXPECT(orc::modes::read("dynamount_presets") == "profile-presets");
    rme::Config back;
    EXPECT(orc::loadRmeConfig(back));
    EXPECT(back.uf8SubmixKeys[7] == "output:3" && back.host == "192.168.1.5");
    // The settings before it, as a profile of their own.
    bool backup = false;
    for (const auto& e : std::filesystem::directory_iterator(d + "/profiles"))
        if (e.path().filename().string().rfind("before-import-", 0) == 0) {
            backup = true;
            EXPECT(pr::check(e.path().string(), info, err));
        }
    EXPECT(backup);
    // No temporary file left next to the real ones.
    for (const auto& e : std::filesystem::directory_iterator(d))
        EXPECT(e.path().extension() != ".import");
    // A file that is no profile is not staged.
    EXPECT(orc_handover::writeFile(d + "/bad." + pr::kExtension, "hello"));
    EXPECT(!pr::stage(d + "/bad." + pr::kExtension, err) && !fileExists(d + "/profile-import.orcprofile"));

    // The page: Import… answers with what the file is, Cancel forgets it.
    set::Context c;
    set::profileImportChosen(out, c);
    EXPECT(c.profilePending == out && has(set::stateJson(c), "\"pending\":\"test.orcprofile\""));
    set::apply(R"({"t":"profileCancel"})", c);
    EXPECT(c.profilePending.empty() && !orc::restartRequested());
    set::profileImportChosen(d + "/bad." + pr::kExtension, c);
    EXPECT(c.profilePending.empty() && !c.error.empty());
    bnd::load();
    EXPECT(orc::saveRmeConfig(rme::manager().config()));
}

// ⛔ A backslash through the files: wdl_json_parser reads two of them as a quote.
static void testBackslashInFiles()
{
    ph::Settings a;
    a.studio = "A\\B \"C\"";
    EXPECT(ph::saveSettings(a));
    ph::Settings b;
    EXPECT(ph::loadSettings(b));
    EXPECT(b.studio == a.studio);

    // ⛔ The logo's name is a file in ORC's folder and nothing else: under Windows
    // a backslash and a drive are paths too.
    for (const char* bad : { "../x.png", "..\\x.png", "C:x.png", "sub\\x.png", "..", "." }) {
        ph::Settings l;
        l.logo = bad;
        EXPECT(ph::saveSettings(l));
        ph::Settings r;
        EXPECT(ph::loadSettings(r));
        EXPECT(r.logo.empty());
    }
    {
        ph::Settings l;
        l.logo = "moreme-logo.png";
        EXPECT(ph::saveSettings(l));
        ph::Settings r;
        EXPECT(ph::loadSettings(r));
        EXPECT(r.logo == "moreme-logo.png");
    }
    EXPECT(ph::saveSettings(a));

    ph::Book book;
    ph::Performer p;
    p.id = "abcd1234";
    p.name = "Back\\slash";
    book.performers.push_back(p);
    ph::Book back;
    EXPECT(ph::parseBook(ph::bookJson(book), back));
    EXPECT(back.performers.size() == 1 && back.performers[0].name == p.name);
}

static void testServer(const std::string& res)
{
    bool asked = false;
    set::Host h;
    h.chooseLogo = [&] { asked = true; };
    const std::string url = set::server().start(res, h);
    EXPECT(!url.empty());
    const int port = set::server().port();
    EXPECT(port > 0);
    const std::string me = "127.0.0.1:" + std::to_string(port);
    const std::string base = url.substr(url.find("/s/"));
    const std::string goodHost = "Host: " + me + "\r\n";

    // The page, the font, the logo; only with the token, only under this address.
    const std::string page = http(port, base, goodHost);
    EXPECT(has(page, "HTTP/1.1 200"));
    EXPECT(has(page, "ORC Settings"));
    EXPECT(has(http(port, base + "fonts/inter-latin-400.woff2", goodHost), "font/woff2"));
    EXPECT(has(http(port, base + "fonts/../settings.html", goodHost), "404"));
    EXPECT(has(http(port, base + "logo", goodHost), "image/svg+xml"));
    EXPECT(has(http(port, "/s/0000000000000000/", goodHost), "404"));
    EXPECT(has(http(port, "/", goodHost), "404"));
    EXPECT(has(http(port, base, "Host: evil.example.com\r\n"), "403"));
    EXPECT(has(http(port, base, goodHost + "X-Forwarded-For: 8.8.8.8\r\n"), "403"));
    EXPECT(has(http(port, base, goodHost + "Origin: http://127.0.0.1:8088\r\n"), "403"));

    // ⛔ Not on the network: the Mac's own address does not answer.
    {
        const std::string addr = ph::pageAddress(port);
        if (!addr.empty()) {
            const std::string ip = addr.substr(7, addr.rfind(':') - 7);
            const sock_t fd = ::socket(AF_INET, SOCK_STREAM, 0);
            sockaddr_in a{};
            a.sin_family = AF_INET;
            a.sin_port = htons(static_cast<std::uint16_t>(port));
            ::inet_pton(AF_INET, ip.c_str(), &a.sin_addr);
            EXPECT(::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0);
            orc::sock::closeSock(fd);
        }
    }

    // The WebSocket: the state at once, an edit answered at once.
    Browser b;
    EXPECT(b.connect(port, base + "ws", me));
    const std::string first = b.message(3000);
    EXPECT(has(first, "\"t\":\"state\""));
    b.sendText(R"({"t":"rme","f":"host","v":"10.9.9.9"})");
    std::string next;
    int got = 0;
    // 10 s: a slow Windows runner once missed 3 s (13.12.2026); passing costs no wait.
    const auto end = clk::now() + std::chrono::seconds(10);
    while (clk::now() < end && !has(next, "10.9.9.9")) {
        next = b.message(200);
        if (!next.empty()) ++got;
    }
    EXPECT(has(next, "10.9.9.9"));
    EXPECT(has(file(orc::rmeConfigPath()), "10.9.9.9"));
    if (!has(next, "10.9.9.9"))
        std::printf("  %d message(s) came, the last %zu bytes, the file: %s\n", got, next.size(),
                    file(orc::rmeConfigPath()).substr(0, 200).c_str());

    // The file dialog goes to the host, on the server's thread here.
    b.sendText(R"({"t":"chooseLogo"})");
    const auto end2 = clk::now() + std::chrono::seconds(3);
    while (clk::now() < end2 && !asked) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT(asked);

    // What the platform answers comes in by post.
    set::server().post([](set::Context& c) { c.loginAvailable = true; c.loginOn = true; });
    std::string login;
    const auto end3 = clk::now() + std::chrono::seconds(3);
    while (clk::now() < end3 && !has(login, R"("loginOn":true)")) login = b.message(200);
    EXPECT(has(login, R"("loginOn":true)"));

    // A wrong token never upgrades.
    Browser wrong;
    EXPECT(!wrong.connect(port, "/s/nonsense/ws", me));

    // Nothing listens once the window has closed.
    set::server().stop();
    EXPECT(set::server().port() == 0);
    EXPECT(connectTo(port) == kNone);
    // And a new start is a new address.
    const std::string again = set::server().start(res, set::Host{});
    EXPECT(!again.empty() && again != url);
    set::server().stop();

    // ⇨ LINUX (plan 19, L3): with stopWhenIdle the server closes by itself when no
    // page is connected, and a start after that works (no thread left behind).
    set::server().stopWhenIdle(200);
    const std::string idle = set::server().start(res, set::Host{});
    EXPECT(!idle.empty() && set::server().running() && !set::server().pageConnected());
    for (int i = 0; i < 100 && set::server().running(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT(!set::server().running() && set::server().port() == 0);
    const std::string back = set::server().start(res, set::Host{});
    EXPECT(!back.empty() && set::server().running());
    set::server().stop();
    set::server().stopWhenIdle(0);
}

// Every control of the old window (the plan's list) is on the page.
// ⇨ THE EXTENSIONS (plan .local-docs/orc-extensions-plan.md, stage 2): the example
// from the source in <supportDir>/extensions, its actions as builtins in the
// picker's own category, a press reaching the script, its page and an edit on it.
// This target builds with ORC_EXTENSIONS, so the page part is sent.
static void testExtensions()
{
    namespace ex = orc::ext;
    namespace fs = std::filesystem;
    const std::string root = orc::supportDir() + "/extensions";
    std::error_code ec;
    fs::create_directories(root, ec);
    fs::copy(ORC_EXAMPLE_DIR, root + "/ch.stoersender.example", fs::copy_options::recursive, ec);
    EXPECT(!ec);
    // Stage 3: one that asks for the network waits for the user's yes (decision E1).
    {
        fs::create_directories(root + "/ch.test.netpage", ec);
        std::ofstream(root + "/ch.test.netpage/extension.json")
            << R"({"id":"ch.test.netpage","name":"Net Page","version":"1.0.0","api":1,"minOrc":"1.0.0","main":"main.luau",)"
               R"("permissions":{"net":[{"host":"user:device","ports":[80]}]}})";
        std::ofstream(root + "/ch.test.netpage/main.luau")
            << "orc.settings.schema{ { type = 'address', key = 'device', label = 'Device address' } }\n";
    }
    static ex::Host host(root, "2.0.0");
    host.startAll();
    ex::registerBuiltins(host);
    ex::Host::setCurrent(&host);

    const std::string reset = "ext:ch.stoersender.example:reset";
    const std::string freeze = "ext:ch.stoersender.example:freeze";
    const std::string show = "ext_show:ch.stoersender.example";
    EXPECT(bnd::builtinRegistered(reset) && bnd::builtinRegistered(freeze) && bnd::builtinRegistered(show));
    // Faces on the UF8 and the UF1: "all surfaces" means more than "this one".
    EXPECT(bnd::builtinRegistered("ext_show_all:ch.stoersender.example"));
    EXPECT(bnd::builtinDisplayName("ext_show_all:ch.stoersender.example") == "Show Example on all surfaces");
    EXPECT(std::string(bnd::builtinCategory(freeze)) == "Extensions");
    EXPECT(orc::offersAction(reset) && orc::offersAction(show));
    EXPECT(bnd::builtinDisplayName(reset) == "Example: All levels to 50%");
    EXPECT(bnd::builtinDisplayName(show) == "Show Example");
    EXPECT(std::string(bnd::builtinShortLabel(reset)) == "All 50%");
    EXPECT(std::string(bnd::builtinShortLabel(show)) == "Example");
    EXPECT(bnd::builtinKind(freeze) == bnd::BuiltinKind::Switch && bnd::builtinKind(reset) == bnd::BuiltinKind::Once);
    // In the keys' menu with the other actions ORC runs.
    const auto acts = set::rmeActions();
    EXPECT(std::find(acts.begin(), acts.end(), show) != acts.end());

    // A press goes to the script; the toggle's lamp comes back from its state.
    EXPECT(!bnd::builtinStateOf(freeze, 0));
    EXPECT(bnd::invokeBuiltin(freeze, 0));
    bool lit = false;
    for (int i = 0; i < 500 && !lit; ++i) {
        lit = bnd::builtinStateOf(freeze, 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT(lit);
    // Show: from no surface's thread, every surface the extension has a face on.
    std::string id;
    while (ex::takeShow(ex::kSurfaceUf8, id) || ex::takeShow(ex::kSurfaceUf1, id)) {}
    EXPECT(bnd::invokeBuiltin(show, 0));
    EXPECT(ex::takeShow(ex::kSurfaceUf8, id) && id == "ch.stoersender.example");
    EXPECT(ex::takeShow(ex::kSurfaceUf1, id) && id == "ch.stoersender.example");
    // From the UF1's thread: only the UF1, which has a face; the UF8 is left alone.
    std::thread([&] {
        ex::setInputSurface(ex::kSurfaceUf1);
        bnd::invokeBuiltin(show, 0);
    }).join();
    EXPECT(ex::takeShow(ex::kSurfaceUf1, id) && !ex::takeShow(ex::kSurfaceUf8, id));

    // The page: the extension, its fields, and an edit through it.
    set::Context c;
    std::string st = set::stateJson(c);
    EXPECT(has(st, R"("ext":[{"id":"ch.stoersender.example","name":"Example","version":"1.0.0")"));
    EXPECT(has(st, R"("state":"running")") && has(st, R"("face":true)"));
    EXPECT(has(st, R"({"type":"choice","key":"colour","label":"Colour","hint":"","value":"Blue","has":false,"options":[{"v":"Blue","l":"Blue"},{"v":"Green","l":"Green"},{"v":"Orange","l":"Orange"}]})"));
    EXPECT(has(st, R"("extDir":")"));
    set::apply(R"({"t":"extSet","id":"ch.stoersender.example","k":"colour","v":"Purple"})", c);
    EXPECT(has(c.error, "none of the options"));
    set::apply(R"({"t":"extSet","id":"ch.stoersender.example","k":"colour","v":"Green"})", c);
    EXPECT(c.error.empty());
    st = set::stateJson(c);
    EXPECT(has(st, R"("key":"colour","label":"Colour","hint":"","value":"Green","has":true)"));
    set::apply(R"({"t":"extButton","id":"ch.stoersender.example","k":"reset"})", c);
    set::apply(R"({"t":"extSet","id":"nobody.here","k":"colour","v":"Green"})", c);   // ignored
    EXPECT(c.error.empty());

    // Consent on the page.
    st = set::stateJson(c);
    EXPECT(has(st, R"("id":"ch.test.netpage")"));
    EXPECT(has(st, R"("consent":"waiting","perms":["Talks to the address you enter in \u201cDevice address\u201d, on port 80."])")
           || has(st, "\"consent\":\"waiting\",\"perms\":[\"Talks to the address you enter in \xE2\x80\x9C" "Device address" "\xE2\x80\x9D, on port 80.\"]"));
    EXPECT(has(st, R"("consent":"none")"));   // the example asks for nothing
    set::apply(R"({"t":"extAllow","id":"ch.test.netpage"})", c);
    EXPECT(c.error.empty());
    EXPECT(host.find("ch.test.netpage") && host.find("ch.test.netpage")->allowed());
    EXPECT(fs::exists(root + "/consent.json"));
    st = set::stateJson(c);
    EXPECT(has(st, R"("consent":"allowed")"));

    // ⇨ STAGE 5 M4: an .orcext from a file, shown, then put aside for the restart
    // (Frank 14.12.2026, S4). ⛔ Last in this test: requestRestart cannot be undone.
    {
        const std::string pkg = root + "/../netpage.orcext";
        const auto writePkg = [&](const std::string& version) {
            std::ofstream(pkg, std::ios::binary) << ex::writePackage({
                { "extension.json", R"({"id":"ch.test.netpage","name":"Net Page","version":")" + version
                                    + R"(","api":1,"minOrc":"1.0.0","license":"MIT","main":"main.luau","surfaces":["uf8"],)"
                                      R"("permissions":{"net":[{"host":"lan","ports":[80]}]}})" },
                { "main.luau", "print('hi')\n" } });
        };
        writePkg("1.1.0");
        EXPECT(has(set::stateJson(c), R"("extFile":null)"));
        set::extPackageChosen(pkg, c);
        EXPECT(c.error.empty());
        st = set::stateJson(c);
        EXPECT(has(st, R"("extFile":{"file":"netpage.orcext","id":"ch.test.netpage","name":"Net Page","version":"1.1.0")"));
        EXPECT(has(st, R"("installed":"1.0.0","surfaces":["uf8"],"perms":["Talks to any device in your local network, on port 80."])"));
        // A file swapped after it was checked is not installed.
        writePkg("6.6.6");
        set::apply(R"({"t":"extFileInstall"})", c);
        EXPECT(has(c.error, "changed since it was checked") && !orc::restartRequested());
        EXPECT(ex::pending(root).empty());
        set::extPackageChosen(pkg, c);
        set::apply(R"({"t":"extFileCancel"})", c);
        EXPECT(has(set::stateJson(c), R"("extFile":null)"));
        set::extPackageChosen("/no/such/file.orcext", c);
        EXPECT(!c.error.empty() && has(set::stateJson(c), R"("extFile":null)"));

        set::apply(R"({"t":"extRemove","id":"ch.stoersender.example","keep":"1"})", c);
        EXPECT(c.error.empty() && ex::pending(root)["ch.stoersender.example"] == "remove");
        ex::unstage(root, "ch.stoersender.example");
        set::extPackageChosen(pkg, c);
        set::apply(R"({"t":"extFileInstall"})", c);
        EXPECT(c.error.empty() && orc::restartRequested());
        EXPECT(ex::pending(root)["ch.test.netpage"] == "install");
        EXPECT(has(set::stateJson(c), R"("extPending":{"ch.test.netpage":"install"})"));
        EXPECT(has(set::stateJson(c), R"("extFile":null)"));
        std::vector<std::string> log;
        EXPECT(ex::applyPending(root, "2.0.0", {}, log) == "ext:ch.test.netpage");
        fs::remove(pkg, ec);

        // M8: dropped on the window, in pieces of 40000 bytes as the page sends them.
        std::string noise;
        unsigned x = 12345;
        for (int i = 0; i < 90000; ++i) { x = x * 1103515245u + 12345u; noise.push_back(static_cast<char>(x >> 16)); }
        const std::string dropped = ex::writePackage({
            { "extension.json", R"({"id":"ch.test.dropped","name":"Dropped","version":"1.0.0","api":1,"minOrc":"1.0.0","main":"main.luau"})" },
            { "main.luau", "print('hi')\n" }, { "noise.bin", noise } });
        const auto piece = [&](const std::string& id, int i, int n, const std::string& name) {
            const std::string part = dropped.substr(static_cast<std::size_t>(i) * 40000, 40000);
            set::apply("{\"t\":\"extDrop\",\"id\":\"" + id + "\",\"i\":\"" + std::to_string(i) + "\",\"n\":\""
                       + std::to_string(n) + "\",\"name\":\"" + name + "\",\"d\":\""
                       + reasixty::base64Encode(part.data(), part.size()) + "\"}", c);
        };
        const int n = static_cast<int>((dropped.size() + 39999) / 40000);
        EXPECT(n >= 3);
        // Out of order: dropped, nothing shown.
        piece("7", 0, n, "drop.orcext");
        piece("7", 2, n, "drop.orcext");
        piece("7", 1, n, "drop.orcext");
        EXPECT(has(set::stateJson(c), R"("extFile":null)"));
        for (int i = 0; i < n; ++i) piece("8", i, n, "my-drop.orcext");
        EXPECT(c.error.empty());
        EXPECT(has(set::stateJson(c), R"("extFile":{"file":"my-drop.orcext","id":"ch.test.dropped")"));
        set::apply(R"({"t":"extFileCancel"})", c);

        // M3/M7: the marketplace on the page, from its cache (no network here).
        const std::string words = "Talks to any device in your local network, on port 80.";
        fs::create_directories(root + "/.cache", ec);
        std::ofstream(root + "/.cache/index-stoersender.json", std::ios::binary)
            << R"({"version":1,"extensions":[{"id":"ch.test.netpage","name":"Net Page","author":"T","description":"d",)"
               R"("repo":"https://github.com/t/netpage","licence":"MIT","surfaces":["uf8"],"versions":[{"version":"7.0.0",)"
               R"("url":"https://github.com/t/netpage/releases/download/v2/n.orcext","sha256":")" + std::string(64, 'a')
               + R"(","minOrc":"1.0.0","api":1,"permissions":[")" + words + R"("],"permissionsKey":"k","changes":"c"}]}]})";
        {
            ex::Market mk(root, "2.0.0");
            ex::Market::setCurrent(&mk);
            st = set::stateJson(c);
            EXPECT(has(st, R"("market":{"checking":false,"checkedAt":"","auto":true,"sources":[{"key":"stoersender","name":)"));
            EXPECT(has(st, R"("id":"ch.test.netpage","name":"Net Page")") && has(st, R"("installed":"6.6.6")")
                   && has(st, R"("update":true,"more":false,"removed":"")"));
            set::apply(R"({"t":"extSourceAdd","v":"https://example.com/x"})", c);
            EXPECT(has(c.error, "GitHub repository"));
            set::apply(R"({"t":"extGet","items":"stoersender ch.nobody.here"})", c);
            EXPECT(has(c.error, "not listed"));
            ex::Market::setCurrent(nullptr);
        }
        set::apply(R"({"t":"extOnOff","id":"ch.stoersender.example","v":"0"})", c);
        EXPECT(c.error.empty());
        const auto held = ex::heldAtStart(root, {});
        EXPECT(held.count("ch.stoersender.example") && held.at("ch.stoersender.example").empty());
        EXPECT(ex::applyPending(root, "2.0.0", {}, log) == "extensions");
        set::apply(R"({"t":"extOnOff","id":"ch.stoersender.example","v":"1"})", c);
        EXPECT(ex::heldAtStart(root, {}).empty());
    }

    ex::Host::setCurrent(nullptr);
    host.stopAll();
    EXPECT(!has(set::stateJson(c), R"("ext":)"));
}

static void testPageHasEverything(const std::string& res)
{
    const std::string page = file(res + "/settings.html");
    // The tooltip at a greyed Open at login, in the platform's words.
    const std::string st = set::stateJson(set::Context{});
#if defined(_WIN32)
    EXPECT(has(st, "Only for the installed ORC."));
    EXPECT(has(st, "\"usb\":{\"devices\":["));
#else
    EXPECT(has(st, "Only for the ORC in Applications."));
    EXPECT(!has(st, "\"usb\""));
#endif
    for (const char* word : {
        // The groups and their pages (docs/orc-settings-groups-plan.md, 04.12.2026).
        "RME TotalMix", "Studio", "Surfaces", "Connection", "DynaMount",
        "General", "Soft Keys", "Colours", "MoreMe", "Setup",
        "Talk to TotalMix", "Open at login", "Host", "Send to port", "Listen on port", "Status",
        "Ask TotalMix again", "Sleep when idle", "After", "minutes",
        "Use the UF1", "Target", "Push", "Jog wheel", "Jog step", "Pot step", "V-Pot speed", "UF1 transport", "UF8 keys",
        "Use the UF8", "Show Main volume on change", "SEND/PLUG-IN", "Output", "Keys",
        "Banks", "Half", "Keys 1-4", "Keys 5-8", "Shows", "Name", "Label", "Action", "Active", "Inactive",
        "Factory set for this bank", "TotalMix snapshots", "TotalMix layouts", "OBS scenes", "TotalMix submixes",
        "Channels", "Import from REAPER", "Talk to OBS", "Port", "Password",
        "DynaMount, LAYER 3", "Fill from left", "Fill from right", "IP address", "Colour", "Detect", "Home",
        "Calibrate", "Presets", "Stands", "Go", "Store", "Clear",
        "Hue, LAYER 2", "Find bridge", "Pair", "Cancel", "Refresh lights + scenes", "Forget", "Scenes", "Key label",
        "V-Pot + FLIP", "Saturation", "Warmth", "mic name", "192.168.1.50",
        "Headphone mixes in the browser", "Address", "PIN", "Page port", "TotalMix send to port",
        "TotalMix listen on port", "Studio name", "Logo", "Choose", "Default Logo",
        "USB driver",
        // The extensions (stage 2).
        "Extensions", "Installed", "Found: ", "Use", "Log", "Show ",
        // Stage 3: the user's yes.
        "Permissions", "This extension starts once you allow it to:", "Allow", "Waiting for you",
        // Stage 5 M4: from a file, with a restart.
        "Install from a file", "Install and restart", "Remove and restart", "Keep its settings",
        "This file is not from an index.",
        // M3/M7/M9: the marketplace.
        "Discover", "Sources", "Check for updates", "Check now", "Update all", "Publish an extension",
        "Turn off and restart", "Turn on and restart", "Update and restart", "Allow, update and restart",
        "Not reviewed by Störsender Studio", "Add this source?", "Always on",
        // M10: from an imported profile.
        "From the profile, not installed here", "Show in Discover" }) {
        if (!has(page, word)) { std::printf("FAIL the page has no \"%s\"\n", word); ++g_fail; }
    }
    // ⛔ It is MoreMe (Frank 04.11.2026).
    EXPECT(page.find("Studio Control") == std::string::npos);
    EXPECT(page.find("confirm(") == std::string::npos);
    EXPECT(page.find("prompt(") == std::string::npos);
}

int main()
{
    orc::sock::startup();
    // ⛔ The scratch folder first: orc::supportDir() reads it.
    const std::string home = testscratch::makeDir("orc_settings_test");
    if (home.empty()) return 1;
    testscratch::useAsHome(home);

    bnd::Host bh;
    bh.configDir  = []() -> std::string { return orc::supportDir(); };
    bh.configFile = []() -> std::string { return "orc.json"; };
    bnd::setHost(std::move(bh));
    bnd::load();
    static rme::input::State in;
    static const rme::input::Host host{};
    rme::registerBuiltins(in, host);
    // The rows as actions: in the picker's RME group, and the lamp says which row.
    for (const char* n : { "rme_row_input", "rme_row_playback", "rme_row_output", "rme_row_fx" })
        EXPECT(std::string(bnd::builtinCategory(n)) == "RME");
    EXPECT(bnd::invokeBuiltin("rme_row_fx", 0));
    EXPECT(in.row.load() == 3);
    EXPECT(bnd::builtinStateOf("rme_row_fx", 0));
    EXPECT(!bnd::builtinStateOf("rme_row_output", 0));
    EXPECT(bnd::invokeBuiltin("rme_row_output", 0));
    EXPECT(in.row.load() == 2);
    bnd::registerBuiltin("sleep_now", bnd::BuiltinDescriptor{
        [](bool, bool, int) {}, [](int) { return false; }, "Sleep the surface now", false });
    bnd::setBuiltinKind("sleep_now", bnd::BuiltinKind::Switch);
    orc::registerBrightnessBuiltins({});
    // And the media keys (orc/OrcMedia.h), with no press behind them.
    orc::media::registerBuiltins({});

    testAllowed();
    testRmeEdits();
    testKeys();
    testMediaKeys();
    testSoftKeys();
    testModes();
    testRmeJsonWhole();
    testMoreme();
    testKeyColours();
    testProfile();
    testBackslashInFiles();
    testServer(ORC_SETTINGS_DIR);
    testPageHasEverything(ORC_SETTINGS_DIR);
    testExtensions();

    if (g_fail) { std::printf("test_orc_settings: %d failed\n", g_fail); return 1; }
    std::printf("test_orc_settings: ok\n");
    return 0;
}
