// OBS Mode's WebSocket client on socket numbers above FD_SETSIZE (1024).
//
// Inside REAPER the fd number is process-wide, and a big project pushes it past
// 1024 by itself. WsClient used select() there, and on macOS FD_SET() with such
// a number faults the process (crash reports 26.11. and 30.11.2026). It uses
// poll() now. This test fills the descriptor table up to 1100 and then:
//   1. connects to a local server, completes the handshake and reads a frame,
//   2. connects to a closed port and must fail at once, not run into the
//      deadline (a refused connect is reported as POLLERR/POLLHUP).
//
// ⚠ This test cannot tell the old select() code from the new one: whether the
// overflow faults is gated per binary, and the old build survived the same kind
// of test in August (see test_sslcore_fd_reclaim.cpp). It proves the poll()
// path works on high numbers. tools/check_no_select.py is what keeps select()
// out.
#include "WsClient.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

#define EXPECT(cond) do {                                              \
    if (!(cond)) {                                                     \
        std::fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__,   \
                     #cond);                                           \
        std::exit(1);                                                  \
    }                                                                  \
} while(0)

static constexpr int kFloor = 1100;   // every new socket lands above this

static int listenLoopback(int& port)
{
    const int s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return -1;
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in a{};
    a.sin_family      = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port        = 0;
    if (::bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) { ::close(s); return -1; }
    if (::listen(s, 4) != 0) { ::close(s); return -1; }
    socklen_t len = sizeof(a);
    getsockname(s, reinterpret_cast<sockaddr*>(&a), &len);
    port = ntohs(a.sin_port);
    return s;
}

int main()
{
    // Room for the filler plus the sockets of the test.
    rlimit rl{};
    getrlimit(RLIMIT_NOFILE, &rl);
    if (rl.rlim_cur < 2048) {
        rl.rlim_cur = (rl.rlim_max == RLIM_INFINITY || rl.rlim_max >= 2048) ? 2048 : rl.rlim_max;
        setrlimit(RLIMIT_NOFILE, &rl);
    }
    getrlimit(RLIMIT_NOFILE, &rl);
    EXPECT(rl.rlim_cur > static_cast<rlim_t>(kFloor + 16));

    std::vector<int> filler;
    const int devnull = ::open("/dev/null", O_RDONLY);
    EXPECT(devnull >= 0);
    for (;;) {
        const int fd = ::dup(devnull);
        EXPECT(fd >= 0);
        filler.push_back(fd);
        if (fd >= kFloor) break;
    }

    // 1. Handshake and one text frame, all on numbers above 1024.
    {
        int port = 0;
        const int ls = listenLoopback(port);
        EXPECT(ls > 1024);

        std::thread server([ls] {
            const int c = ::accept(ls, nullptr, nullptr);
            if (c < 0) return;
            std::string req;
            char buf[1024];
            while (req.find("\r\n\r\n") == std::string::npos) {
                const ssize_t n = ::recv(c, buf, sizeof(buf), 0);
                if (n <= 0) { ::close(c); return; }
                req.append(buf, static_cast<size_t>(n));
            }
            const std::string resp =
                "HTTP/1.1 101 Switching Protocols\r\n"
                "Upgrade: websocket\r\nConnection: Upgrade\r\n\r\n";
            ::send(c, resp.data(), resp.size(), 0);
            const unsigned char frame[] = { 0x81, 0x02, 'h', 'i' };   // FIN, text, "hi"
            ::send(c, frame, sizeof(frame), 0);
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            ::close(c);
        });

        reasixty::ws::Client cl;
        const bool ok = cl.connect("127.0.0.1", port, "/", 2000);
        if (!ok) std::fprintf(stderr, "connect: %s\n", cl.lastError().c_str());
        EXPECT(ok);

        std::string text;
        int r = 0;
        for (int i = 0; i < 20 && r == 0; ++i) r = cl.poll(text, 50);
        EXPECT(r == 1);
        EXPECT(text == "hi");

        cl.close();
        server.join();
        ::close(ls);
    }

    // 2. A closed port fails at once, well before the 2 s deadline.
    {
        int port = 0;
        const int ls = listenLoopback(port);
        EXPECT(ls > 1024);
        ::close(ls);                                   // nobody listens there now

        reasixty::ws::Client cl;
        const auto t0 = std::chrono::steady_clock::now();
        const bool ok = cl.connect("127.0.0.1", port, "/", 2000);
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - t0).count();
        EXPECT(!ok);
        EXPECT(ms < 1000);
    }

    for (int fd : filler) ::close(fd);
    ::close(devnull);
    std::printf("ws_high_fd: OK\n");
    return 0;
}
