#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <string>
#include <atomic>
#include <mutex>
#include <thread>
#include <condition_variable>
#include <unordered_map>

struct Settings {
    std::wstring folder, adapter, ip, username = L"user", password;
    unsigned short port = 2121;
    bool read = true, write = false, anonymous = true;
};
std::string utf8(const std::wstring& value);
std::wstring wide(const std::string& value);

class FtpServer {
public:
    ~FtpServer() { stop(); }
    bool start(const Settings& settings, unsigned prefix, std::wstring& error);
    void stop();
    bool running() const { return active.load(); }
    unsigned clients() const { return count.load(); }
private:
    void acceptLoop();
    void session(SOCKET control, ULONG peer);
    bool allowed(ULONG peer) const;
    bool login(ULONG peer, bool valid);
    Settings config;
    std::wstring root;
    HANDLE rootHandle = INVALID_HANDLE_VALUE;
    SOCKET listener = INVALID_SOCKET;
    SOCKET passivePorts[10]{};
    bool passiveUsed[10]{};
    int acquirePassive();
    void releasePassive(int index);
    ULONG address = 0, mask = 0;
    std::atomic<bool> active{false};
    std::atomic<unsigned> count{0};
    std::thread acceptThread;
    std::mutex mutex;
    std::condition_variable finished;
    struct Failure { unsigned count; ULONGLONG expiry; };
    std::unordered_map<ULONG, Failure> failures;
};
