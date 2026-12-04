// daw_sim: a DAW that is not one, for ORC's DAW bridge (plan
// .local-docs/orc-daw-bridge-plan.md, block L).
//
// It connects to ORC's bridge on loopback, says hello, and plays a session of
// 24 tracks: names, colours, faders, pan, SOLO / CUT / SEL, moving meters. What
// the UF8 sends back (a fader, a pan, a key, the window) it takes on like a DAW
// would and echoes, so the surface shows the round trip. It is also the first
// client of the protocol and the reference for anyone writing a real one.
//
//   daw_sim [--port 49910] [--slot 1-3] [--name Sim] [--tracks 24]
//
// Ends on Ctrl-C or when ORC closes the connection.

#include "OrcSock.h"   // ⛔ first: before anything that brings windows.h in

#include "DawJson.h"   // the one string escaper; the client builds its own lines

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

struct Track {
    std::string name;
    unsigned    rgb = 0;
    double      fader = 0.75, pan = 0.5;
    bool        mute = false, solo = false, sel = false;
};

std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof(b), "%.3f", v);
    return b;
}

// What a DAW would print under the fader: dB from a simple law, 0.75 = 0 dB.
std::string faderText(double f)
{
    if (f <= 0.001) return "-inf";
    const double db = 40.0 * std::log10(f / 0.75);
    char b[16];
    std::snprintf(b, sizeof(b), "%.1f", db);
    return b;
}
std::string panText(double p)
{
    const int v = static_cast<int>(std::lround((p - 0.5) * 200.0));
    if (v == 0) return "C";
    char b[8];
    std::snprintf(b, sizeof(b), "%d%c", std::abs(v), v < 0 ? 'L' : 'R');
    return b;
}

// A value from one of ORC's lines, without a JSON library: the lines are ORC's
// own and flat, so the text after "key": is the value.
std::string field(const std::string& line, const char* key)
{
    const std::string k = std::string("\"") + key + "\":";
    const auto at = line.find(k);
    if (at == std::string::npos) return {};
    std::size_t i = at + k.size();
    if (i < line.size() && line[i] == '"') {
        const auto end = line.find('"', i + 1);
        return line.substr(i + 1, end == std::string::npos ? std::string::npos : end - i - 1);
    }
    std::size_t end = i;
    while (end < line.size() && line[end] != ',' && line[end] != '}') ++end;
    return line.substr(i, end - i);
}

} // namespace

int main(int argc, char** argv)
{
    int port = 49910, slot = 0, tracks = 24;
    std::string name = "Sim";
    for (int i = 1; i + 1 < argc; i += 2) {
        if (!std::strcmp(argv[i], "--port"))        port   = std::atoi(argv[i + 1]);
        else if (!std::strcmp(argv[i], "--slot"))   slot   = std::atoi(argv[i + 1]);
        else if (!std::strcmp(argv[i], "--name"))   name   = argv[i + 1];
        else if (!std::strcmp(argv[i], "--tracks")) tracks = std::atoi(argv[i + 1]);
    }
    if (tracks < 1) tracks = 1;

    static const char* kNames[] = { "Kick In", "Kick Out", "Snare T", "Snare B", "Hi-Hat", "Tom 1",
                                    "Tom 2", "Floor", "OH L", "OH R", "Room L", "Room R",
                                    "Bass DI", "Bass Amp", "Gtr L", "Gtr R", "Keys L", "Keys R",
                                    "Lead Voc", "BV 1", "BV 2", "FX Verb", "FX Delay", "Mix Bus" };
    static const unsigned kColours[] = { 0xC8321E, 0xE07B1A, 0xD4B21C, 0x4CAF50, 0x1E88E5, 0x8E24AA };
    std::vector<Track> t(static_cast<std::size_t>(tracks));
    for (int i = 0; i < tracks; ++i) {
        t[static_cast<std::size_t>(i)].name = i < 24 ? kNames[i] : "Track " + std::to_string(i + 1);
        t[static_cast<std::size_t>(i)].rgb  = kColours[(i / 4) % 6];
    }

    orc::sock::startup();
    const orc::sock::sock_t fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family      = AF_INET;
    a.sin_port        = htons(static_cast<std::uint16_t>(port));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (fd == orc::sock::kNone || ::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
        std::fprintf(stderr, "daw_sim: nothing listens on 127.0.0.1:%d (DAW bridge on in ORC?)\n", port);
        return 1;
    }
    auto send = [fd](const std::string& line) {
        const std::string l = line + "\n";
        std::size_t done = 0;
        while (done < l.size()) {
            const long n = orc::sock::sendSome(fd, l.data() + done, l.size() - done);
            if (n <= 0) return false;
            done += static_cast<std::size_t>(n);
        }
        return true;
    };

    int first = 0;
    auto strip = [&](int s) {
        const int i = first + s;
        if (i >= tracks) return send("{\"ev\":\"clear\",\"strip\":" + std::to_string(s) + "}");
        const Track& k = t[static_cast<std::size_t>(i)];
        char rgb[8];
        std::snprintf(rgb, sizeof(rgb), "%06X", k.rgb);
        return send("{\"ev\":\"ch\",\"strip\":" + std::to_string(s) + ",\"id\":\"t" + std::to_string(i)
                    + "\",\"name\":" + orc::daw::jsonString(k.name) + ",\"rgb\":\"" + rgb
                    + "\",\"fader\":" + num(k.fader) + ",\"ft\":\"" + faderText(k.fader)
                    + "\",\"pan\":" + num(k.pan) + ",\"pt\":\"" + panText(k.pan)
                    + "\",\"mute\":" + (k.mute ? "true" : "false") + ",\"solo\":" + (k.solo ? "true" : "false")
                    + ",\"sel\":" + (k.sel ? "true" : "false") + "}");
    };
    auto window = [&] { for (int s = 0; s < 8; ++s) strip(s); };

    send("{\"ev\":\"hello\",\"proto\":1,\"daw\":" + orc::daw::jsonString(name) + ",\"ver\":\"1.0\""
         + (slot > 0 ? ",\"slot\":" + std::to_string(slot) : std::string()) + "}");
    send("{\"ev\":\"total\",\"n\":" + std::to_string(tracks) + "}");
    std::printf("daw_sim: connected to 127.0.0.1:%d as \"%s\", %d tracks\n", port, name.c_str(), tracks);

    std::string in;
    const auto t0 = std::chrono::steady_clock::now();
    for (;;) {
        std::vector<pollfd> p{ pollfd{ fd, POLLIN, 0 } };
        if (orc::sock::pollAll(p, 50) > 0 && (p[0].revents & (POLLIN | POLLHUP | POLLERR))) {
            char b[4096];
            const long n = orc::sock::recvSome(fd, b, sizeof(b));
            if (n <= 0) { std::printf("daw_sim: ORC closed the connection\n"); break; }
            in.append(b, static_cast<std::size_t>(n));
        }
        for (std::size_t nl; (nl = in.find('\n')) != std::string::npos;) {
            const std::string l = in.substr(0, nl);
            in.erase(0, nl + 1);
            const std::string ev = field(l, "ev");
            if (ev == "hello" || ev == "window") {
                if (!field(l, "first").empty()) first = std::atoi(field(l, "first").c_str());
                std::printf("daw_sim: %s, window from %d\n", ev.c_str(), first + 1);
                window();
            } else if (ev == "set" || ev == "key") {
                const int s = std::atoi(field(l, "strip").c_str());
                const int i = first + s;
                if (s < 0 || i >= tracks) continue;
                Track& k = t[static_cast<std::size_t>(i)];
                const std::string f = field(l, ev == "set" ? "f" : "k");
                const double v = std::atof(field(l, "v").c_str());
                if (f == "fader") k.fader = v;
                else if (f == "pan") k.pan = v;
                else if (f == "mute") k.mute = !k.mute;
                else if (f == "solo") k.solo = !k.solo;
                else if (f == "sel") { for (auto& o : t) o.sel = false; k.sel = true; window(); continue; }
                strip(s);
            } else if (ev == "error") {
                std::printf("daw_sim: ORC says: %s\n", field(l, "msg").c_str());
            }
        }
        // Meters: a slow wave per strip, louder where the fader is up.
        const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::string m = "{\"ev\":\"m\",\"v\":[";
        for (int s = 0; s < 8; ++s) {
            const int i = first + s;
            double db = -150.0;
            if (i < tracks && !t[static_cast<std::size_t>(i)].mute) {
                const double wave = 0.5 + 0.5 * std::sin(sec * 2.0 + i);
                db = -40.0 + 34.0 * wave * t[static_cast<std::size_t>(i)].fader / 0.75;
            }
            m += (s ? "," : "") + num(db) + "," + num(db - 2.0);
        }
        if (!send(m + "]}")) break;
    }
    orc::sock::closeSock(fd);
    return 0;
}
