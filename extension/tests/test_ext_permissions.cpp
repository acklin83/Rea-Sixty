// ORC extensions, stage 3.1 (plan .local-docs/orc-extensions-plan.md, section 14):
// who an extension may reach. Every rule, every address class, the edges.

#include "ExtManifest.h"
#include "ExtPermit.h"

#include <cstdio>
#include <map>
#include <string>
#include <vector>

using namespace orc::ext;

static int g_fail = 0;
#define EXPECT(cond) do { if (!(cond)) { \
    std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

static bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

static IpAddr ip(const char* t)
{
    IpAddr a;
    if (!parseIp(t, a)) std::printf("FAIL cannot parse %s\n", t), ++g_fail;
    return a;
}

static std::vector<IpAddr> ips(std::initializer_list<const char*> l)
{
    std::vector<IpAddr> v;
    for (const char* t : l) v.push_back(ip(t));
    return v;
}

static void testParse()
{
    IpAddr a;
    EXPECT(parseIp("192.168.1.20", a) && !a.v6 && a.b[0] == 192 && a.b[3] == 20);
    EXPECT(!parseIp("192.168.1", a));
    EXPECT(!parseIp("192.168.1.256", a));
    EXPECT(!parseIp("192.168.01.2", a));          // leading zero: octal to some resolvers
    EXPECT(!parseIp("1.2.3.4.5", a));
    EXPECT(!parseIp("hue.local", a));
    EXPECT(!parseIp("", a));
    EXPECT(parseIp("::1", a) && a.v6 && a.b[15] == 1);
    EXPECT(parseIp("[::1]", a) && a.v6);
    EXPECT(parseIp("fe80::1%en0", a) && a.v6 && a.b[0] == 0xfe && a.b[1] == 0x80);
    EXPECT(parseIp("2001:db8::8:800:200c:417a", a) && a.b[0] == 0x20 && a.b[15] == 0x7a);
    EXPECT(parseIp("::ffff:192.168.1.1", a) && a.b[10] == 0xff && a.b[12] == 192);
    EXPECT(parseIp("1:2:3:4:5:6:7:8", a) && a.b[15] == 8);
    EXPECT(!parseIp("1:2:3:4:5:6:7:8:9", a));
    EXPECT(!parseIp("1::2::3", a));
    EXPECT(!parseIp(":1:2", a));
    EXPECT(!parseIp("1:2:", a));
    EXPECT(!parseIp("12345::", a));
    EXPECT(parseIp("::", a) && a.v6);

    EXPECT(ipText(ip("10.0.0.7")) == "10.0.0.7");
    EXPECT(ipText(ip("::1")) == "::1");
    EXPECT(ipText(ip("2001:db8:0:0:0:0:2:1")) == "2001:db8::2:1");
    EXPECT(ipText(ip("::ffff:10.1.2.3")) == "::ffff:10.1.2.3");
    EXPECT(ipText(ip("fe80::1")) == "fe80::1");
}

static void testClassify()
{
    EXPECT(classify(ip("127.0.0.1")) == AddrClass::Loopback);
    EXPECT(classify(ip("127.200.1.1")) == AddrClass::Loopback);
    EXPECT(classify(ip("::1")) == AddrClass::Loopback);
    EXPECT(classify(ip("10.1.2.3")) == AddrClass::Lan);
    EXPECT(classify(ip("172.16.0.1")) == AddrClass::Lan);
    EXPECT(classify(ip("172.31.255.255")) == AddrClass::Lan);
    EXPECT(classify(ip("172.15.0.1")) == AddrClass::Public);
    EXPECT(classify(ip("172.32.0.1")) == AddrClass::Public);
    EXPECT(classify(ip("192.168.177.3")) == AddrClass::Lan);
    EXPECT(classify(ip("192.169.0.1")) == AddrClass::Public);
    EXPECT(classify(ip("169.254.10.10")) == AddrClass::Lan);
    EXPECT(classify(ip("100.109.232.65")) == AddrClass::Lan);   // a tailnet
    EXPECT(classify(ip("100.63.0.1")) == AddrClass::Public);
    EXPECT(classify(ip("100.128.0.1")) == AddrClass::Public);
    EXPECT(classify(ip("fc00::1")) == AddrClass::Lan);
    EXPECT(classify(ip("fd12:3456::1")) == AddrClass::Lan);
    EXPECT(classify(ip("fe80::1")) == AddrClass::Lan);
    EXPECT(classify(ip("febf::1")) == AddrClass::Lan);
    EXPECT(classify(ip("fec0::1")) == AddrClass::Public);
    EXPECT(classify(ip("2a02:4780:79:6af5::1")) == AddrClass::Public);
    EXPECT(classify(ip("187.77.89.149")) == AddrClass::Public);
    EXPECT(classify(ip("0.0.0.0")) == AddrClass::Forbidden);
    EXPECT(classify(ip("0.1.2.3")) == AddrClass::Forbidden);
    EXPECT(classify(ip("::")) == AddrClass::Forbidden);
    EXPECT(classify(ip("224.0.0.251")) == AddrClass::Forbidden);
    EXPECT(classify(ip("239.255.255.250")) == AddrClass::Forbidden);
    EXPECT(classify(ip("255.255.255.255")) == AddrClass::Forbidden);
    EXPECT(classify(ip("ff02::fb")) == AddrClass::Forbidden);
    // ⛔ IPv4 inside IPv6 is judged by the IPv4 address
    EXPECT(classify(ip("::ffff:192.168.1.1")) == AddrClass::Lan);
    EXPECT(classify(ip("::ffff:127.0.0.1")) == AddrClass::Loopback);
    EXPECT(classify(ip("::ffff:8.8.8.8")) == AddrClass::Public);
}

static Permissions perms()
{
    Permissions p;
    p.net.push_back({ "user:bridge", { 443 } });
    p.net.push_back({ "discovery.meethue.com", { 443 } });
    p.net.push_back({ "lan", { 80, 5000 } });
    return p;
}

static void testAllow()
{
    std::map<std::string, std::string> fields = { { "bridge", "192.168.1.40" } };
    const FieldValue fv = [&](const std::string& f) { auto it = fields.find(f); return it == fields.end() ? std::string() : it->second; };
    const Permissions p = perms();

    // user:<field>: exactly what the user typed, on its port
    EXPECT(allowNet(p, fv, "192.168.1.40", 443, ips({ "192.168.1.40" })).ok);
    EXPECT(!allowNet(p, fv, "192.168.1.41", 443, ips({ "192.168.1.41" })).ok);
    EXPECT(allowNet(p, fv, "192.168.1.40", 80, ips({ "192.168.1.40" })).ok);   // 80 is under lan
    EXPECT(!allowNet(p, fv, "192.168.1.40", 8080, ips({ "192.168.1.40" })).ok);
    EXPECT(contains(allowNet(p, fv, "192.168.1.40", 8080, ips({ "192.168.1.40" })).why, "port 8080"));
    // the user may name this computer
    fields["bridge"] = "127.0.0.1";
    EXPECT(allowNet(p, fv, "127.0.0.1", 443, ips({ "127.0.0.1" })).ok);
    // a name in the field: the user chose it, wherever it points
    fields["bridge"] = "Hue-Bridge.local.";
    EXPECT(allowNet(p, fv, "hue-bridge.local", 443, ips({ "192.168.1.40" })).ok);
    // an empty field covers nothing
    fields["bridge"] = "";
    EXPECT(!allowNet(p, fv, "", 443, ips({ "192.168.1.40" })).ok);
    EXPECT(!mayAsk(p, fv, "192.168.1.40", 443).ok);

    // a named host: exactly that name, only public addresses (LP4)
    EXPECT(allowNet(p, fv, "discovery.meethue.com", 443, ips({ "52.29.10.1", "2a05:d014::1" })).ok);
    EXPECT(allowNet(p, fv, "Discovery.MeetHue.com.", 443, ips({ "52.29.10.1" })).ok);
    EXPECT(!allowNet(p, fv, "discovery.meethue.com", 80, ips({ "52.29.10.1" })).ok);   // lan has 80, but the address is public
    EXPECT(!allowNet(p, fv, "evil.meethue.com", 443, ips({ "52.29.10.1" })).ok);
    const Verdict rebound = allowNet(p, fv, "discovery.meethue.com", 443, ips({ "52.29.10.1", "192.168.1.1" }));
    EXPECT(!rebound.ok && contains(rebound.why, "local network"));
    const Verdict home = allowNet(p, fv, "discovery.meethue.com", 443, ips({ "127.0.0.1" }));
    EXPECT(!home.ok && contains(home.why, "this computer"));

    // lan: every address in the local network, loopback is not
    EXPECT(allowNet(p, fv, "192.168.1.77", 80, ips({ "192.168.1.77" })).ok);
    EXPECT(allowNet(p, fv, "mount1.fritz.box", 5000, ips({ "10.0.0.5" })).ok);
    EXPECT(allowNet(p, fv, "fe80::12", 80, ips({ "fe80::12" })).ok);
    EXPECT(!allowNet(p, fv, "127.0.0.1", 80, ips({ "127.0.0.1" })).ok);
    EXPECT(!allowNet(p, fv, "localhost", 80, ips({ "127.0.0.1", "::1" })).ok);
    EXPECT(!allowNet(p, fv, "8.8.8.8", 80, ips({ "8.8.8.8" })).ok);
    EXPECT(!allowNet(p, fv, "mixed.example", 80, ips({ "10.0.0.5", "8.8.8.8" })).ok);
    EXPECT(!allowNet(p, fv, "192.168.1.77", 81, ips({ "192.168.1.77" })).ok);

    // never: unspecified, multicast, broadcast, even with lan or a user field
    fields["bridge"] = "255.255.255.255";
    EXPECT(!allowNet(p, fv, "255.255.255.255", 443, ips({ "255.255.255.255" })).ok);
    EXPECT(!allowNet(p, fv, "224.0.0.251", 80, ips({ "224.0.0.251" })).ok);
    EXPECT(!allowNet(p, fv, "0.0.0.0", 80, ips({ "0.0.0.0" })).ok);
    // no address is refused
    EXPECT(!allowNet(p, fv, "192.168.1.77", 80, {}).ok);

    // no net permission at all
    Permissions none;
    const Verdict nothing = allowNet(none, fv, "192.168.1.77", 80, ips({ "192.168.1.77" }));
    EXPECT(!nothing.ok && contains(nothing.why, "no net permission"));
    EXPECT(!mayAsk(perms(), fv, "example.com", 443).ok);
    EXPECT(mayAsk(perms(), fv, "example.com", 80).ok);    // lan could still cover it: resolve and see
    EXPECT(!mayAsk(perms(), fv, "x", 0).ok);
}

static void testWords()
{
    const Permissions p = perms();
    const auto lines = describePermissions(p, [](const std::string& f) { return f == "bridge" ? std::string("Bridge address") : std::string(); });
    EXPECT(lines.size() == 3);
    EXPECT(lines.size() == 3 && contains(lines[0], "\xE2\x80\x9C" "Bridge address" "\xE2\x80\x9D") && contains(lines[0], "port 443"));
    EXPECT(lines.size() == 3 && contains(lines[1], "discovery.meethue.com") && contains(lines[1], "internet"));
    EXPECT(lines.size() == 3 && contains(lines[2], "local network") && contains(lines[2], "ports 80 and 5000"));
    Permissions q;
    q.files = true;
    q.peer = true;
    const auto more = describePermissions(q, nullptr);
    EXPECT(more.size() == 2 && contains(more[0], "own folder") && contains(more[1], "another program"));

    EXPECT(!needsConsent(Permissions{}));
    EXPECT(needsConsent(q));
    EXPECT(needsConsent(p));
}

static void testKey()
{
    Permissions a = perms();
    Permissions b;
    b.net.push_back({ "lan", { 5000, 80, 80 } });
    b.net.push_back({ "discovery.meethue.com", { 443 } });
    b.net.push_back({ "user:bridge", { 443 } });
    EXPECT(permissionsKey(a) == permissionsKey(b));
    b.files = true;
    EXPECT(permissionsKey(a) != permissionsKey(b));
    Permissions c = perms();
    c.net[2].ports.push_back(8080);
    EXPECT(permissionsKey(a) != permissionsKey(c));
    Permissions d = perms();
    d.peer = true;
    EXPECT(permissionsKey(a) != permissionsKey(d));
}

// ⇨ STAGE 4: a list's column of addresses (DynaMount), a port the user enters (OBS).
static void testListsAndPorts()
{
    std::map<std::string, std::string> fields = { { "mounts.ip", "192.168.1.50\n192.168.1.51" },
                                                  { "host", "127.0.0.1" }, { "port", "4455" } };
    const FieldValue fv = [&](const std::string& f) { auto it = fields.find(f); return it == fields.end() ? std::string() : it->second; };
    Permissions p;
    p.net.push_back({ "user:mounts.ip", { 80, 5000 } });
    NetRule obs{ "user:host", {}, "port" };
    p.net.push_back(obs);
    EXPECT(allowNet(p, fv, "192.168.1.50", 80, ips({ "192.168.1.50" })).ok);
    EXPECT(allowNet(p, fv, "192.168.1.51", 5000, ips({ "192.168.1.51" })).ok);
    EXPECT(!allowNet(p, fv, "192.168.1.52", 80, ips({ "192.168.1.52" })).ok);
    EXPECT(!allowNet(p, fv, "192.168.1.5", 80, ips({ "192.168.1.5" })).ok);       // a prefix is not a row
    EXPECT(allowNet(p, fv, "127.0.0.1", 4455, ips({ "127.0.0.1" })).ok);
    EXPECT(!allowNet(p, fv, "127.0.0.1", 4456, ips({ "127.0.0.1" })).ok);
    fields["port"] = "4456";
    EXPECT(allowNet(p, fv, "127.0.0.1", 4456, ips({ "127.0.0.1" })).ok);
    fields["port"] = "";
    EXPECT(!allowNet(p, fv, "127.0.0.1", 4455, ips({ "127.0.0.1" })).ok);
    fields["mounts.ip"] = "";
    EXPECT(!mayAsk(p, fv, "192.168.1.50", 80).ok);

    const auto lines = describePermissions(p, [](const std::string& f) {
        return f == "mounts.ip" ? std::string("IP address") : f == "host" ? std::string("Host") : f == "port" ? std::string("Port") : std::string();
    });
    EXPECT(lines.size() == 2 && contains(lines[0], "addresses you enter in") && contains(lines[0], "IP address"));
    EXPECT(lines.size() == 2 && contains(lines[1], "the port you enter in \xE2\x80\x9C" "Port"));
    // Before the script ran there are no labels: no key either ("mounts.ip"), where
    // the address comes from instead (Frank 14.12.2026).
    const auto plain = describePermissions(p, {});
    EXPECT(plain.size() == 2 && plain[0] == "Talks to the addresses you enter in a list on its page, on ports 80 and 5000.");
    EXPECT(plain.size() == 2 && plain[1] == "Talks to the address you enter on its page, on the port you enter there.");
    for (const auto& l : plain) EXPECT(!contains(l, "mounts") && !contains(l, "\xE2\x80\x9C"));
    Permissions two = p;
    NetRule other = p.net[1];
    other.host = "user:backup";
    two.net.push_back(other);   // a second address field, same ports: one line
    EXPECT(describePermissions(two, {}).size() == 2);
    Permissions q = p;
    q.net[1].portField = "other";
    EXPECT(permissionsKey(p) != permissionsKey(q));

    // The manifest: "user:<list>.<column>" and a "user:<field>" port.
    const std::string json = R"({"id":"ch.test.lists","name":"L","version":"1.0.0","api":1,"minOrc":"1.0.0","main":"main.luau",
        "permissions":{"net":[{"host":"user:mounts.ip","ports":[80,5000]},{"host":"user:host","ports":["user:port"]}]}})";
    Manifest m;
    std::string err;
    EXPECT(parseManifest(json, "9.9.9", m, err));
    EXPECT(m.permissions.net.size() == 2 && m.permissions.net[0].host == "user:mounts.ip");
    EXPECT(m.permissions.net.size() == 2 && m.permissions.net[1].portField == "port" && m.permissions.net[1].ports.empty());
    for (const char* bad : { R"("user:a.b.c")", R"("user:.ip")" }) {
        const std::string j = std::string(R"({"id":"ch.test.lists","name":"L","version":"1.0.0","api":1,"minOrc":"1.0.0","main":"main.luau","permissions":{"net":[{"host":)")
                            + bad + R"(,"ports":[80]}]}})";
        EXPECT(!parseManifest(j, "9.9.9", m, err));
    }
    const std::string twoPorts = R"({"id":"ch.test.lists","name":"L","version":"1.0.0","api":1,"minOrc":"1.0.0","main":"main.luau",
        "permissions":{"net":[{"host":"user:host","ports":["user:a","user:b"]}]}})";
    EXPECT(!parseManifest(twoPorts, "9.9.9", m, err));
}

int main()
{
    testParse();
    testListsAndPorts();
    testClassify();
    testAllow();
    testWords();
    testKey();
    if (g_fail) { std::printf("%d failure(s)\n", g_fail); return 1; }
    std::printf("ext permissions: all passed\n");
    return 0;
}
