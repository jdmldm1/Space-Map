#include "api_server.hpp"

#include <cctype>
#include <cstring>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
static const sock_t kBad = INVALID_SOCKET;
static void closeSock(sock_t s) { closesocket(s); }
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
typedef int sock_t;
static const sock_t kBad = -1;
static void closeSock(sock_t s) { close(s); }
#endif

bool ApiServer::loopbackHost(const std::string& hostHeader) {
    std::string h;
    for (char c : hostHeader) h += (char)std::tolower((unsigned char)c);
    while (!h.empty() && (h.back() == ' ' || h.back() == '\r')) h.pop_back();
    while (!h.empty() && h.front() == ' ') h.erase(h.begin());
    if (h.empty()) return false;
    if (h.front() == '[') { const size_t e = h.find(']'); h = e == std::string::npos ? h : h.substr(0, e + 1); }
    else { const size_t c = h.find(':'); if (c != std::string::npos) h = h.substr(0, c); }
    return h == "127.0.0.1" || h == "localhost" || h == "[::1]";
}

int ApiServer::start(int port, Handler handler) {
    if (running_) return 0;
#ifdef _WIN32
    WSADATA wd;
    if (WSAStartup(MAKEWORD(2, 2), &wd) != 0) return 0;
#endif
    sock_t s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == kBad) return 0;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);  // never the network
    a.sin_port = htons((unsigned short)port);
    if (bind(s, (sockaddr*)&a, sizeof a) != 0 || listen(s, 8) != 0) { closeSock(s); return 0; }
    socklen_t len = sizeof a;
    getsockname(s, (sockaddr*)&a, &len);
    sock_ = (long long)s;
    handler_ = std::move(handler);
    quit_ = false; running_ = true;
    th_ = std::thread([this] { loop(); });
    return ntohs(a.sin_port);
}

void ApiServer::stop() {
    if (!running_) return;
    quit_ = true;
    if (th_.joinable()) th_.join();
    closeSock((sock_t)sock_);
    running_ = false;
}

void ApiServer::loop() {
    const sock_t ls = (sock_t)sock_;
    while (!quit_) {
        fd_set fds; FD_ZERO(&fds); FD_SET(ls, &fds);
        timeval tv{ 0, 200000 };
        if (select((int)ls + 1, &fds, nullptr, nullptr, &tv) <= 0) continue;
        sock_t c = accept(ls, nullptr, nullptr);
        if (c == kBad) continue;
#ifdef _WIN32
        DWORD to = 2000; setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, (const char*)&to, sizeof to);
#else
        timeval to{ 2, 0 }; setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof to);
#endif
        std::string req;
        char buf[1024];
        while (req.size() < 8192 && req.find("\r\n\r\n") == std::string::npos) {
            const int n = (int)recv(c, buf, sizeof buf, 0);
            if (n <= 0) break;
            req.append(buf, (size_t)n);
        }
        ApiResponse r;
        const size_t eol = req.find("\r\n");
        const std::string line = eol == std::string::npos ? "" : req.substr(0, eol);
        std::string host;
        { const size_t h = req.find("\r\nHost:"); if (h != std::string::npos) { const size_t e = req.find("\r\n", h + 2); host = req.substr(h + 7, e - h - 7); } }
        if (line.compare(0, 4, "GET ") != 0) { r.status = 405; r.body = "{\"error\":\"GET only\"}"; }
        else if (!loopbackHost(host)) { r.status = 403; r.body = "{\"error\":\"loopback host required\"}"; }
        else {
            const size_t e = line.find(' ', 4);
            std::string path = line.substr(4, e == std::string::npos ? std::string::npos : e - 4);
            const size_t q = path.find('?'); if (q != std::string::npos) path.resize(q);
            r = handler_(path);
        }
        const char* reason = r.status == 200 ? "OK" : r.status == 404 ? "Not Found" : r.status == 403 ? "Forbidden" : r.status == 405 ? "Method Not Allowed" : "Error";
        std::string out = "HTTP/1.1 " + std::to_string(r.status) + " " + reason + "\r\nContent-Type: " + r.contentType + "\r\nContent-Length: " + std::to_string(r.body.size()) + "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n" + r.body;
        size_t sent = 0;
        while (sent < out.size()) {
            const int n = (int)send(c, out.data() + sent, (int)std::min<size_t>(out.size() - sent, 65536), 0);
            if (n <= 0) break;
            sent += (size_t)n;
        }
        closeSock(c);
    }
}
