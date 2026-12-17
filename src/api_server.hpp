// A tiny read-only HTTP server for scripts and dashboards. It listens on 127.0.0.1 only, answers GET, and refuses requests whose Host
// header is not a loopback name (which blocks DNS-rebinding from web pages). The socket code lives in api_server.cpp so that
// winsock.h never meets raylib.h.
#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>

struct ApiResponse {
    int status = 200;
    std::string contentType = "application/json";
    std::string body;
};

class ApiServer {
public:
    using Handler = std::function<ApiResponse(const std::string& path)>;
    ApiServer() = default;
    ~ApiServer() { stop(); }
    ApiServer(const ApiServer&) = delete;
    ApiServer& operator=(const ApiServer&) = delete;

    // Returns the port actually bound (0 asks for any free port), or 0 on failure.
    int start(int port, Handler handler);
    void stop();
    bool running() const { return running_; }

    // Exposed for tests: is this Host header value a loopback name?
    static bool loopbackHost(const std::string& host);

private:
    void loop();
    std::thread th_;
    std::atomic<bool> running_{ false }, quit_{ false };
    long long sock_ = -1;
    Handler handler_;
};
