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
#include <vector>
#include <utility>

struct SharedFolder {
    std::wstring path;
    bool write = false;
};
struct Settings {
    std::vector<SharedFolder> folders;
    std::wstring adapter, ip, username = L"user", password;
    unsigned short port = 2121;
    bool anonymous = true;
};
std::string utf8(const std::wstring& value);
std::wstring wide(const std::string& value);

class FtpServer {
public:
    ~FtpServer() { stop(); }
    bool start(const Settings& settings, unsigned prefix, std::wstring& error);
    static bool validateFolders(const std::vector<SharedFolder>& folders, std::wstring& error);
    void stop();
    bool running() const { return active.load(); }
    unsigned clients() const { return count.load(); }
private:
    void acceptLoop();
    void session(SOCKET control, ULONG peer);
    bool allowed(ULONG peer) const;
    bool login(ULONG peer, bool valid);
    struct Root {
        std::wstring path, identity, alias;
        bool write = false;
        HANDLE handle = INVALID_HANDLE_VALUE;
        Root() = default;
        Root(const Root&) = delete;
        Root& operator=(const Root&) = delete;
        Root(Root&& other) noexcept : path(std::move(other.path)), identity(std::move(other.identity)),
            alias(std::move(other.alias)), write(other.write), handle(other.handle) {
            other.handle = INVALID_HANDLE_VALUE;
        }
        ~Root() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    };
    static bool resolveFolders(const std::vector<SharedFolder>& folders, std::vector<Root>& output, std::wstring& error);
    Settings config;
    std::vector<Root> roots;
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
