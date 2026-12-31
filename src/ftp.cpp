#include "ftp.h"
#include <algorithm>
#include <vector>
#include <sstream>
#include <cstdio>
#include <cwctype>

std::string utf8(const std::wstring& s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    if (n) WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), (int)s.size(), out.data(), n, nullptr, nullptr);
    return out;
}
std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0);
    std::wstring out(n, L'\0');
    if (n) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), out.data(), n);
    return out;
}

namespace {
struct Handle {
    HANDLE h = INVALID_HANDLE_VALUE;
    explicit Handle(HANDLE value = INVALID_HANDLE_VALUE) : h(value) {}
    ~Handle() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& x) noexcept : h(x.h) { x.h = INVALID_HANDLE_VALUE; }
    bool valid() const { return h != INVALID_HANDLE_VALUE; }
};
struct Socket {
    SOCKET s = INVALID_SOCKET;
    explicit Socket(SOCKET value = INVALID_SOCKET) : s(value) {}
    ~Socket() { reset(); }
    void reset(SOCKET value = INVALID_SOCKET) { if (s != INVALID_SOCKET) closesocket(s); s = value; }
};
bool sendAll(SOCKET s, const char* p, size_t len) {
    while (len) {
        int n = send(s, p, (int)std::min<size_t>(len, 65536), 0);
        if (n <= 0) return false;
        p += n; len -= n;
    }
    return true;
}
bool sendText(SOCKET s, const std::string& str) { return sendAll(s, str.data(), str.size()); }
bool readable(SOCKET s, int seconds) {
    fd_set set; FD_ZERO(&set); FD_SET(s, &set);
    timeval tv{seconds, 0};
    return select(0, &set, nullptr, nullptr, &tv) > 0;
}
void timeouts(SOCKET s) {
    DWORD ms = 3000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char*)&ms, sizeof(ms));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (char*)&ms, sizeof(ms));
}
std::wstring finalPath(HANDLE h, DWORD volume = VOLUME_NAME_DOS) {
    DWORD n = GetFinalPathNameByHandleW(h, nullptr, 0, FILE_NAME_NORMALIZED | volume);
    if (!n) return {};
    std::wstring path(n, L'\0');
    DWORD result = GetFinalPathNameByHandleW(h, path.data(), n, FILE_NAME_NORMALIZED | volume);
    if (!result || result >= n) return {};
    path.resize(result);
    return path;
}
bool safeName(const std::wstring& name) {
    if (name.empty() || name.back() == L'.' || name.back() == L' ') return false;
    for (wchar_t c : name) if (c < 32 || wcschr(L"\\:*?\"<>|", c)) return false;
    std::wstring base = name.substr(0, name.find(L'.'));
    for (auto& c : base) c = towupper(c);
    if (base == L"CON" || base == L"PRN" || base == L"AUX" || base == L"NUL" ||
        base == L"CONIN$" || base == L"CONOUT$") return false;
    if (base.size() == 4 && (base.substr(0, 3) == L"COM" || base.substr(0, 3) == L"LPT") &&
        (iswdigit(base[3]) || base[3] == 0x00b9 || base[3] == 0x00b2 || base[3] == 0x00b3)) return false;
    return true;
}
bool equalName(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.data(), (int)a.size(), b.data(), (int)b.size(), TRUE) == CSTR_EQUAL;
}
bool startsWithName(const std::wstring& value, const std::wstring& prefix) {
    return value.size() >= prefix.size() &&
        CompareStringOrdinal(value.data(), (int)prefix.size(), prefix.data(), (int)prefix.size(), TRUE) == CSTR_EQUAL;
}
bool containsPath(const std::wstring& parent, const std::wstring& child) {
    return child.size() >= parent.size() &&
        CompareStringOrdinal(parent.data(), (int)parent.size(), child.data(), (int)parent.size(), TRUE) == CSTR_EQUAL &&
        (child.size() == parent.size() || child[parent.size()] == L'\\');
}
std::wstring folderAlias(std::wstring path) {
    while (!path.empty() && (path.back() == L'\\' || path.back() == L'/')) path.pop_back();
    auto index = path.find_last_of(L"\\/");
    std::wstring name = path.substr(index == std::wstring::npos ? 0 : index + 1);
    if (name.size() == 2 && name[1] == L':') name = name.substr(0, 1) + L" Drive";
    if (name.size() > 220) {
        name.resize(220);
        if (name.back() >= 0xd800 && name.back() <= 0xdbff) name.pop_back();
    }
    return safeName(name) ? name : L"Share";
}
using Path = std::vector<std::wstring>;
bool drivePath(const std::wstring& path) {
    return path.size() >= 3 && ((path[0] >= L'A' && path[0] <= L'Z') ||
        (path[0] >= L'a' && path[0] <= L'z')) && path[1] == L':' && path[2] == L'\\';
}
std::wstring ordinaryPath(std::wstring path) {
    std::replace(path.begin(),path.end(),L'/',L'\\');
    if (startsWithName(path,L"\\\\?\\UNC\\")) return L"\\\\" + path.substr(8);
    if (startsWithName(path,L"\\\\?\\") && drivePath(path.substr(4))) return path.substr(4);
    return path;
}
bool uncPath(const std::wstring& path) {
    return startsWithName(path,L"\\\\") && !startsWithName(path,L"\\\\?\\") && !startsWithName(path,L"\\\\.\\");
}
struct VaultMount {
    std::wstring deviceRoot, uncRoot;
    Path parts;
};
bool cryptomatorMount(wchar_t letter, VaultMount& mount) {
    wchar_t drive[] = {letter,L':',L'\0'};
    std::wstring target(32768,L'\0');
    if (!QueryDosDeviceW(drive,target.data(),(DWORD)target.size())) return false;
    target.resize(wcslen(target.c_str()));
    const std::wstring prefix = L"\\Device\\Volume{";
    if (!startsWithName(target,prefix)) return false;
    size_t end = target.find(L'}',prefix.size());
    if (end != prefix.size() + 36) return false;
    for (size_t i=0;i<36;++i) {
        wchar_t c=target[prefix.size()+i];
        if (i==8 || i==13 || i==18 || i==23) { if (c!=L'-') return false; }
        else if (!iswxdigit(c)) return false;
    }
    if (!startsWithName(target.substr(end+1),L"\\cryptomator-vault\\")) return false;
    while (target.back()==L'\\') target.pop_back();
    // Use the local WinFsp volume object. An ordinary SMB mapping cannot supply
    // this device path, and a later drive-letter remap cannot redirect file IO.
    mount.deviceRoot = L"\\\\?\\GLOBALROOT" + target;
    mount.uncRoot = L"\\\\" + target.substr(end+2);
    return true;
}
bool findVaultMount(const std::wstring& path, VaultMount& mount) {
    std::wstring relative;
    if (drivePath(path)) {
        if (!cryptomatorMount(towupper(path[0]),mount)) return false;
        relative=path.substr(3);
    } else if (uncPath(path)) {
        DWORD drives=GetLogicalDrives();
        bool found=false;
        for (wchar_t letter=L'A';letter<=L'Z';++letter) {
            if (!(drives & (1u << (letter-L'A')))) continue;
            VaultMount candidate;
            if (cryptomatorMount(letter,candidate) && containsPath(candidate.uncRoot,path)) {
                mount=std::move(candidate);
                relative=path.substr(mount.uncRoot.size());
                found=true; break;
            }
        }
        if (!found) return false;
    } else return false;
    mount.parts={L"Vault"};
    size_t pos=0;
    while (pos<relative.size()) {
        size_t end=relative.find(L'\\',pos);
        auto part=relative.substr(pos,end==std::wstring::npos ? end : end-pos);
        if (!part.empty()) {
            if (!safeName(part)) return false;
            mount.parts.push_back(std::move(part));
        }
        if (end==std::wstring::npos) break;
        pos=end+1;
    }
    return true;
}
bool parsePath(const Path& cwd, const std::string& arg, Path& result) {
    std::wstring input = wide(arg);
    if (!arg.empty() && input.empty()) return false;
    result = (!input.empty() && input.front() == L'/') ? Path{} : cwd;
    size_t pos = 0;
    while (pos < input.size()) {
        size_t end = input.find(L'/', pos);
        std::wstring name = input.substr(pos, end == std::wstring::npos ? end : end - pos);
        if (name == L"..") { if (result.empty()) return false; result.pop_back(); }
        else if (!name.empty() && name != L".") {
            if (!safeName(name)) return false;
            result.push_back(name);
        }
        if (end == std::wstring::npos) break;
        pos = end + 1;
    }
    return true;
}
std::string ftpPath(const Path& path) {
    std::string out = "/";
    for (size_t i = 0; i < path.size(); ++i) {
        if (i) out += "/";
        out += utf8(path[i]);
    }
    return out;
}
struct LockedPath {
    std::wstring path;
    std::vector<Handle> parents;
    Handle item;
    DWORD attributes = 0;
    explicit LockedPath(const std::wstring& root) : path(root) {}
    bool append(const std::wstring& segment) { if (path.size() + segment.size() + 2 > 32760) return false; if (path.back() != L'\\') path += L'\\'; path += segment; return true; }
    // The first virtual path component identifies the root and never becomes a disk path.
    bool open(const Path& parts, DWORD access, DWORD disposition = OPEN_EXISTING, bool parentOnly = false) {
        if (parts.empty() || (parentOnly && parts.size() < 2)) return false;
        const size_t limit = parentOnly ? parts.size() - 1 : parts.size();
        for (size_t i = 1; i < limit; ++i) {
            if (!append(parts[i])) return false;
            bool last = i + 1 == limit && !parentOnly;
            Handle h(CreateFileW(path.c_str(), last ? access | FILE_READ_ATTRIBUTES : FILE_READ_ATTRIBUTES,
                last ? FILE_SHARE_READ | FILE_SHARE_WRITE : FILE_SHARE_READ, nullptr, last ? disposition : OPEN_EXISTING,
                FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
            if (!h.valid()) return false;
            BY_HANDLE_FILE_INFORMATION info{};
            if (!GetFileInformationByHandle(h.h, &info) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
            if (!last && !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return false;
            if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && info.nNumberOfLinks > 1) return false;
            if (last) {
                attributes = info.dwFileAttributes;
                item.h = h.h; h.h = INVALID_HANDLE_VALUE;
            } else parents.push_back(std::move(h));
        }
        if (parentOnly) return append(parts.back());
        if (parts.size() == 1) {
            item.h = CreateFileW(path.c_str(), access | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            BY_HANDLE_FILE_INFORMATION info{};
            if (!item.valid() || !GetFileInformationByHandle(item.h, &info) ||
                (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
            attributes = info.dwFileAttributes;
            return directory();
        }
        return true;
    }
    bool directory() const { return (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0; }
};
std::string dateText(const FILETIME& ft, bool machine) {
    SYSTEMTIME t{}; FileTimeToSystemTime(&ft, &t);
    char buf[64];
    if (machine) snprintf(buf, sizeof(buf), "%04u%02u%02u%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    else {
        const char* months[] = {"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};
        snprintf(buf, sizeof(buf), "%s %02u %04u", months[t.wMonth >= 1 && t.wMonth <= 12 ? t.wMonth - 1 : 0], t.wDay, t.wYear);
    }
    return buf;
}
std::string listLine(const WIN32_FIND_DATAW& info, const std::string& command, bool writable) {
    std::string name = utf8(info.cFileName);
    bool dir = (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    auto size = (static_cast<unsigned long long>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    if (command == "NLST") return name + "\r\n";
    if (command == "MLSD") return std::string("type=") + (dir ? "dir" : "file") + ";size=" + std::to_string(size) + ";modify=" + dateText(info.ftLastWriteTime, true) + "; " + name + "\r\n";
    return std::string(dir ? (writable ? "drwxr-xr-x" : "dr-xr-xr-x") : (writable ? "-rw-r--r--" : "-r--r--r--")) +
        " 1 owner group " + std::to_string(size) + " " + dateText(info.ftLastWriteTime, false) + " " + name + "\r\n";
}
bool parseOffset(const std::string& s, LONGLONG& value) {
    if (s.empty()) return false;
    value = 0;
    for (char c : s) {
        if (c < '0' || c > '9' || value > (LLONG_MAX - (c - '0')) / 10) return false;
        value = value * 10 + c - '0';
    }
    return true;
}
}

bool FtpServer::resolveFolders(const std::vector<SharedFolder>& folders, std::vector<Root>& output, std::wstring& error) {
    if (folders.empty()) { error = L"Choose at least one folder to share."; return false; }
    for (const auto& folder : folders) {
        Root root;
        std::wstring selected = ordinaryPath(folder.path);
        VaultMount vault;
        if (findVaultMount(selected,vault)) {
            LockedPath target(vault.deviceRoot + L"\\");
            if (!target.open(vault.parts,0) || !target.directory()) {
                error=L"Vault folder unavailable: " + folder.path; return false;
            }
            wchar_t filesystem[64]{};
            auto canonical = ordinaryPath(finalPath(target.item.h));
            if (!GetVolumeInformationByHandleW(target.item.h,nullptr,0,nullptr,nullptr,nullptr,filesystem,64) ||
                !equalName(filesystem,L"cryptoFs") || !containsPath(vault.uncRoot,canonical)) {
                error=L"Cannot verify local Cryptomator vault: " + folder.path; return false;
            }
            auto relative=canonical.substr(vault.uncRoot.size());
            root.path=vault.deviceRoot + (relative.empty() ? L"\\" : relative);
            root.identity=root.path;
            root.handle=target.item.h; target.item.h=INVALID_HANDLE_VALUE;
        } else {
            if (uncPath(selected) || (drivePath(selected) && GetDriveTypeW(selected.substr(0,3).c_str())==DRIVE_REMOTE)) {
                error=L"Choose a local folder or unlocked Cryptomator vault: " + folder.path; return false;
            }
            root.handle = CreateFileW(folder.path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ, nullptr,
                OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
            BY_HANDLE_FILE_INFORMATION info{};
            if (root.handle == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(root.handle, &info) ||
                !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                error = L"Folder unavailable: " + folder.path; return false;
            }
            root.path = finalPath(root.handle);
            root.identity = finalPath(root.handle, VOLUME_NAME_GUID);
            if (root.path.empty() || root.identity.empty() || startsWithName(root.path,L"\\\\?\\UNC\\")) {
                error = L"Choose a local folder: " + folder.path; return false;
            }
        }
        while (!root.identity.empty() && root.identity.back() == L'\\') root.identity.pop_back();
        for (const auto& other : output) {
            if (containsPath(root.identity, other.identity) || containsPath(other.identity, root.identity)) {
                error = L"Duplicate or overlapping folder: " + folder.path; return false;
            }
        }
        std::wstring base = folderAlias(folder.path);
        root.alias = base;
        unsigned suffix = 2;
        while (std::any_of(output.begin(), output.end(), [&](const Root& other) { return equalName(other.alias, root.alias); }))
            root.alias = base + L" (" + std::to_wstring(suffix++) + L")";
        root.write = folder.write;
        output.push_back(std::move(root));
    }
    return true;
}
bool FtpServer::validateFolders(const std::vector<SharedFolder>& folders, std::wstring& error) {
    std::vector<Root> opened;
    return resolveFolders(folders, opened, error);
}
bool FtpServer::start(const Settings& settings, unsigned prefix, std::wstring& error) {
    if (active) return false;
    config = settings;
    IN_ADDR ip{};
    if (InetPtonW(AF_INET, config.ip.c_str(), &ip) != 1 || prefix > 32 || prefix == 0 ||
        !ip.S_un.S_addr || config.port == 0 || (config.port >= 50000 && config.port <= 50009)) {
        error = L"Invalid IPv4 address, subnet or port (50000-50009 reserved)."; return false;
    }
    address = ip.S_un.S_addr;
    mask = htonl(0xffffffffu << (32 - prefix));
    std::vector<Root> opened;
    if (!resolveFolders(config.folders, opened, error)) return false;
    Socket sock(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    BOOL exclusive = TRUE;
    if (sock.s == INVALID_SOCKET || setsockopt(sock.s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (char*)&exclusive, sizeof(exclusive)) != 0) {
        error = L"Cannot create listening socket."; return false;
    }
    sockaddr_in endpoint{}; endpoint.sin_family = AF_INET; endpoint.sin_addr.S_un.S_addr = address; endpoint.sin_port = htons(config.port);
    if (bind(sock.s, (sockaddr*)&endpoint, sizeof(endpoint)) || listen(sock.s, SOMAXCONN)) {
        error = L"Cannot bind selected IP and port. Check availability."; return false;
    }
    listener = sock.s; sock.s = INVALID_SOCKET;
    for (unsigned i = 0; i < 10; ++i) {
        Socket port(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
        passivePorts[i] = INVALID_SOCKET;
        passiveUsed[i] = false;
        endpoint.sin_port = htons((u_short)(50000 + i));
        if (port.s != INVALID_SOCKET && !setsockopt(port.s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (char*)&exclusive, sizeof(exclusive)) &&
            !bind(port.s, (sockaddr*)&endpoint, sizeof(endpoint)) && !listen(port.s, 4)) {
            passivePorts[i] = port.s; port.s = INVALID_SOCKET;
        }
    }
    if (std::all_of(std::begin(passivePorts), std::end(passivePorts), [](SOCKET s) { return s == INVALID_SOCKET; })) {
        closesocket(listener); listener = INVALID_SOCKET;
        error = L"No passive ports available (50000-50009)."; return false;
    }
    roots = std::move(opened);
    active = true;
    acceptThread = std::thread(&FtpServer::acceptLoop, this);
    return true;
}
void FtpServer::stop() {
    active = false;
    if (acceptThread.joinable()) acceptThread.join();
    if (listener != INVALID_SOCKET) { closesocket(listener); listener = INVALID_SOCKET; }
    std::unique_lock<std::mutex> lock(mutex);
    finished.wait(lock, [this] { return count == 0; });
    roots.clear();
    for (auto& port : passivePorts) {
        if (port != INVALID_SOCKET && port != 0) closesocket(port);
        port = INVALID_SOCKET;
    }
    failures.clear();
    SecureZeroMemory(config.password.data(), config.password.size() * sizeof(wchar_t));
    config.password.clear();
}
bool FtpServer::allowed(ULONG peer) const { return (peer & mask) == (address & mask); }
bool FtpServer::login(ULONG peer, bool valid) {
    std::lock_guard<std::mutex> lock(mutex);
    ULONGLONG now = GetTickCount64();
    for (auto i = failures.begin(); i != failures.end();) {
        if (i->second.expiry <= now) i = failures.erase(i); else ++i;
    }
    auto i = failures.find(peer);
    if (i != failures.end() && i->second.count >= 5) return false;
    if (valid) { failures.erase(peer); return true; }
    if (failures.size() >= 1024 && i == failures.end()) return false;
    auto& f = failures[peer]; ++f.count; f.expiry = now + 60000;
    return false;
}
void FtpServer::acceptLoop() {
    while (active) {
        if (!readable(listener, 1)) continue;
        sockaddr_in addr{}; int size = sizeof(addr);
        SOCKET client = accept(listener, (sockaddr*)&addr, &size);
        if (client == INVALID_SOCKET) continue;
        if (!active || !allowed(addr.sin_addr.S_un.S_addr) || count >= 16) {
            sendText(client, "421 Connection refused.\r\n"); closesocket(client); continue;
        }
        ++count;
        try {
            std::thread([this, client, peer = addr.sin_addr.S_un.S_addr] {
                try { session(client, peer); } catch (...) {}
                std::lock_guard<std::mutex> lock(mutex);
                --count; finished.notify_all();
            }).detach();
        } catch (...) { closesocket(client); std::lock_guard<std::mutex> lock(mutex); --count; finished.notify_all(); }
    }
}

int FtpServer::acquirePassive() {
    std::lock_guard<std::mutex> lock(mutex);
    for (int i = 0; i < 10; ++i) {
        if (passivePorts[i] == INVALID_SOCKET || passiveUsed[i]) continue;
        for (int queued = 0; queued < 16; ++queued) {
            fd_set set; FD_ZERO(&set); FD_SET(passivePorts[i], &set);
            timeval tv{};
            if (select(0, &set, nullptr, nullptr, &tv) <= 0) break;
            SOCKET stale = accept(passivePorts[i], nullptr, nullptr);
            if (stale == INVALID_SOCKET) break;
            closesocket(stale);
        }
        passiveUsed[i] = true;
        return i;
    }
    return -1;
}
void FtpServer::releasePassive(int index) {
    if (index < 0) return;
    std::lock_guard<std::mutex> lock(mutex);
    for (int queued = 0; queued < 16; ++queued) {
        fd_set set; FD_ZERO(&set); FD_SET(passivePorts[index], &set);
        timeval tv{};
        if (select(0, &set, nullptr, nullptr, &tv) <= 0) break;
        SOCKET stale = accept(passivePorts[index], nullptr, nullptr);
        if (stale == INVALID_SOCKET) break;
        closesocket(stale);
    }
    passiveUsed[index] = false;
}
void FtpServer::session(SOCKET control, ULONG peer) {
    Socket controlSocket(control);
    int passive = -1;
    auto resetPassive = [&] { releasePassive(passive); passive = -1; };
    struct Cleanup { decltype(resetPassive)& reset; ~Cleanup() { reset(); } } cleanup{resetPassive};
    timeouts(control);
    auto reply = [&](const std::string& text) { return sendText(control, text + "\r\n"); };
    bool logged = false, userOK = false, userSent = false;
    Path cwd, renameFrom;
    bool renamePending = false;
    auto findRoot = [&](Path& parts) -> const Root* {
        if (parts.empty()) return nullptr;
        for (const auto& root : roots) {
            if (equalName(parts.front(), root.alias)) {
                parts.front() = root.alias;
                return &root;
            }
        }
        return nullptr;
    };
    LONGLONG offset = 0;
    std::string pending;
    ULONGLONG last = GetTickCount64();
    auto dataConnection = [&]() -> SOCKET {
        if (passive < 0) { reply("425 Use PASV or EPSV first."); return INVALID_SOCKET; }
        reply("150 Opening data connection.");
        SOCKET data = INVALID_SOCKET;
        for (int tries = 0; tries < 10 && active; ++tries) {
            if (!readable(passivePorts[passive], 1)) continue;
            sockaddr_in addr{}; int len = sizeof(addr);
            data = accept(passivePorts[passive], (sockaddr*)&addr, &len);
            if (data != INVALID_SOCKET && addr.sin_addr.S_un.S_addr == peer && allowed(peer)) break;
            if (data != INVALID_SOCKET) closesocket(data);
            data = INVALID_SOCKET;
        }
        resetPassive();
        if (data == INVALID_SOCKET) reply("425 Data connection unavailable.");
        else timeouts(data);
        return data;
    };
    reply("220 LanLatch FTP ready.");
    while (active) {
        size_t eol = pending.find('\n');
        if (eol == std::string::npos) {
            if (GetTickCount64() - last > 300000) break;
            if (!readable(control, 1)) continue;
            char buf[2048]; int n = recv(control, buf, sizeof(buf), 0);
            if (n <= 0) break;
            pending.append(buf, n);
            if (pending.size() > 16384) break;
            continue;
        }
        last = GetTickCount64();
        std::string line = pending.substr(0, eol);
        pending.erase(0, eol + 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.find('\0') != std::string::npos) { reply("500 Invalid command."); continue; }
        size_t space = line.find(' ');
        std::string cmd = line.substr(0, space);
        std::string arg = space == std::string::npos ? "" : line.substr(space + 1);
        for (auto& c : cmd) if (c >= 'a' && c <= 'z') c -= 32;
        if (cmd == "QUIT") { reply("221 Goodbye."); break; }
        if (cmd == "FEAT") { reply("211-Features\r\n UTF8\r\n EPSV\r\n PASV\r\n SIZE\r\n MDTM\r\n REST STREAM\r\n MLST type*;size*;modify*;\r\n211 End"); continue; }
        if (cmd == "OPTS" && (_stricmp(arg.c_str(), "UTF8 ON") == 0 || arg.rfind("MLST", 0) == 0)) { reply("200 OK."); continue; }
        if (cmd == "USER") {
            logged = false; userSent = true; cwd.clear(); renamePending = false; offset = 0; resetPassive();
            userOK = config.anonymous ? (_stricmp(arg.c_str(), "anonymous") == 0 || _stricmp(arg.c_str(), "ftp") == 0) : arg == utf8(config.username);
            reply("331 Password required."); continue;
        }
        if (cmd == "PASS") {
            if (!userSent) { reply("503 Send USER first."); continue; }
            logged = login(peer, userOK && (config.anonymous || arg == utf8(config.password)));
            SecureZeroMemory(arg.data(), arg.size());
            reply(logged ? "230 Logged in." : "530 Login incorrect or temporarily limited.");
            if (!logged) Sleep(500);
            continue;
        }
        if (!logged) { reply("530 Login required."); continue; }
        if (cmd == "SYST") { reply("215 UNIX Type: L8"); continue; }
        if (cmd == "NOOP" || cmd == "TYPE" || cmd == "MODE" || cmd == "STRU" || cmd == "CLNT") { reply("200 OK."); continue; }
        if (cmd == "ABOR") { resetPassive(); reply("226 Aborted."); continue; }
        if (cmd == "PWD" || cmd == "XPWD") { reply("257 \"" + ftpPath(cwd) + "\""); continue; }
        if (cmd == "EPSV" && _stricmp(arg.c_str(), "ALL") == 0) { reply("200 EPSV only."); continue; }
        if (cmd == "PASV" || cmd == "EPSV") {
            resetPassive();
            passive = acquirePassive();
            unsigned port = passive < 0 ? 0 : 50000 + passive;
            if (!port) reply("425 Passive ports busy.");
            else if (cmd == "EPSV") reply("229 Entering Extended Passive Mode (|||" + std::to_string(port) + "|)");
            else {
                ULONG a = ntohl(address);
                char buf[128]; snprintf(buf, sizeof(buf), "227 Entering Passive Mode (%lu,%lu,%lu,%lu,%u,%u)", a >> 24, (a >> 16)&255, (a >> 8)&255, a&255, port/256, port%256);
                reply(buf);
            }
            continue;
        }
        if (cmd == "REST") { if (parseOffset(arg, offset)) reply("350 Restart position accepted."); else { offset = 0; reply("501 Invalid restart position."); } continue; }
        if (cmd == "CDUP" || cmd == "XCUP") { if (!cwd.empty()) cwd.pop_back(); reply("250 Directory changed."); continue; }
        if (cmd == "CWD" || cmd == "XCWD") {
            Path parts;
            if (!parsePath(cwd, arg, parts)) { reply("550 Directory unavailable."); continue; }
            const Root* root = findRoot(parts);
            if (!parts.empty()) {
                if (!root) { reply("550 Directory unavailable."); continue; }
                LockedPath target(root->path);
                if (!target.open(parts, 0) || !target.directory()) { reply("550 Directory unavailable."); continue; }
            }
            cwd = parts; reply("250 Directory changed.");
            continue;
        }
        if (cmd == "LIST" || cmd == "NLST" || cmd == "MLSD") {
            if (arg == "-a" || arg == "-l" || arg == "-al" || arg == "-la") arg.clear();
            Path parts;
            if (!parsePath(cwd, arg, parts)) { reply("550 Directory unavailable."); continue; }
            if (parts.empty()) {
                Socket data(dataConnection()); if (data.s == INVALID_SOCKET) continue;
                bool ok = true;
                for (const auto& root : roots) {
                    WIN32_FIND_DATAW fd{};
                    fd.dwFileAttributes = FILE_ATTRIBUTE_DIRECTORY;
                    wcscpy_s(fd.cFileName, root.alias.c_str());
                    GetFileTime(root.handle, nullptr, nullptr, &fd.ftLastWriteTime);
                    if (!active || !sendText(data.s, listLine(fd, cmd, root.write))) { ok = false; break; }
                }
                data.reset(); reply(ok ? "226 Transfer complete." : "426 Transfer failed."); continue;
            }
            const Root* root = findRoot(parts);
            if (!root) { reply("550 Directory unavailable."); continue; }
            LockedPath target(root->path);
            if (!target.open(parts, 0) || !target.directory()) { reply("550 Directory unavailable."); continue; }
            Socket data(dataConnection()); if (data.s == INVALID_SOCKET) continue;
            WIN32_FIND_DATAW fd{};
            std::wstring pattern = target.path + (target.path.back() == L'\\' ? L"*" : L"\\*");
            HANDLE find = FindFirstFileW(pattern.c_str(), &fd);
            bool ok = find != INVALID_HANDLE_VALUE || GetLastError() == ERROR_FILE_NOT_FOUND;
            if (find != INVALID_HANDLE_VALUE) {
                do {
                    if (!active) { ok = false; break; }
                    if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0 || (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || !safeName(fd.cFileName)) continue;
                    if (!sendText(data.s, listLine(fd, cmd, root->write))) { ok = false; break; }
                } while (FindNextFileW(find, &fd));
                FindClose(find);
            }
            data.reset(); reply(ok ? "226 Transfer complete." : "426 Transfer failed."); continue;
        }
        if (cmd == "SIZE" || cmd == "MDTM" || cmd == "MLST") {
            Path parts; BY_HANDLE_FILE_INFORMATION info{};
            if (!parsePath(cwd, arg, parts)) { reply("550 File unavailable."); continue; }
            if (parts.empty()) {
                info.dwFileAttributes = FILE_ATTRIBUTE_DIRECTORY;
                GetSystemTimeAsFileTime(&info.ftLastWriteTime);
            } else {
                const Root* root = findRoot(parts);
                if (!root) { reply("550 File unavailable."); continue; }
                LockedPath target(root->path);
                if (!target.open(parts, 0) || !GetFileInformationByHandle(target.item.h, &info)) { reply("550 File unavailable."); continue; }
            }
            bool directory = (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            auto size = (static_cast<unsigned long long>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
            if (cmd == "SIZE" && !directory) reply("213 " + std::to_string(size));
            else if (cmd == "MDTM") reply("213 " + dateText(info.ftLastWriteTime, true));
            else if (cmd == "MLST") reply("250-Listing\r\n type=" + std::string(directory ? "dir" : "file") + ";size=" + std::to_string(size) + ";modify=" + dateText(info.ftLastWriteTime, true) + "; " + ftpPath(parts) + "\r\n250 End");
            else reply("550 Not a file.");
            continue;
        }
        if (cmd == "RETR" || cmd == "STOR" || cmd == "APPE") {
            bool read = cmd == "RETR";
            LONGLONG restart = offset; offset = 0;
            Path parts;
            if (!parsePath(cwd, arg, parts) || parts.size() < 2) { reply("550 File unavailable."); continue; }
            const Root* root = findRoot(parts);
            if (!root) { reply("550 File unavailable."); continue; }
            if (!read && !root->write) { reply("550 Write access disabled for this folder."); continue; }
            LockedPath target(root->path);
            DWORD disposition = read ? OPEN_EXISTING : (restart ? OPEN_EXISTING : OPEN_ALWAYS);
            if (passive < 0) { reply("425 Use PASV or EPSV first."); continue; }
            if (!target.open(parts, read ? GENERIC_READ : GENERIC_WRITE, disposition) || target.directory()) { reply("550 File unavailable."); continue; }
            LARGE_INTEGER position{}, length{}; position.QuadPart = cmd == "APPE" ? 0 : restart;
            if (!GetFileSizeEx(target.item.h, &length) || (restart > length.QuadPart) ||
                !SetFilePointerEx(target.item.h, position, nullptr, cmd == "APPE" ? FILE_END : FILE_BEGIN)) { reply("550 Invalid file position."); continue; }
            Socket data(dataConnection()); if (data.s == INVALID_SOCKET) continue;
            bool ok = true;
            if (cmd == "STOR" && !restart) ok = SetEndOfFile(target.item.h) != 0;
            char buffer[65536];
            while (ok && active) {
                if (read) {
                    DWORD got = 0;
                    if (!ReadFile(target.item.h, buffer, sizeof(buffer), &got, nullptr)) { ok = false; break; }
                    if (!got) break;
                    ok = sendAll(data.s, buffer, got);
                } else {
                    int got = recv(data.s, buffer, sizeof(buffer), 0);
                    if (!got) break;
                    if (got < 0) { ok = false; break; }
                    DWORD wrote = 0; ok = WriteFile(target.item.h, buffer, got, &wrote, nullptr) && wrote == (DWORD)got;
                }
            }
            if (ok && active && cmd == "STOR" && restart) ok = SetEndOfFile(target.item.h) != 0;
            data.reset(); reply(ok && active ? "226 Transfer complete." : "426 Transfer failed."); continue;
        }
        if (cmd == "MKD" || cmd == "XMKD" || cmd == "RMD" || cmd == "XRMD" || cmd == "DELE" || cmd == "RNFR" || cmd == "RNTO") {
            bool hadRename = renamePending;
            renamePending = false;
            Path parts;
            if (!parsePath(cwd, arg, parts) || parts.size() < 2) { reply("550 Invalid path."); continue; }
            const Root* root = findRoot(parts);
            if (!root || !root->write) { reply("550 Write access disabled for this folder."); continue; }
            LockedPath target(root->path);
            if (cmd == "MKD" || cmd == "XMKD") {
                if (target.open(parts, 0, OPEN_EXISTING, true) && CreateDirectoryW(target.path.c_str(), nullptr)) reply("257 \"" + ftpPath(parts) + "\" created.");
                else reply("550 Cannot create directory.");
            } else if (cmd == "RNFR") {
                renamePending = target.open(parts, DELETE); renameFrom = parts;
                reply(renamePending ? "350 Send RNTO." : "550 File unavailable.");
            } else if (cmd == "RNTO") {
                if (!hadRename) { reply("503 Send RNFR first."); continue; }
                if (!equalName(renameFrom.front(), root->alias)) { reply("550 Renaming across shares is disabled."); continue; }
                LockedPath source(root->path);
                if (!source.open(renameFrom, DELETE) || !target.open(parts, 0, OPEN_EXISTING, true)) { reply("550 Invalid rename."); continue; }
                size_t bytes = target.path.size() * sizeof(wchar_t);
                std::vector<unsigned char> buffer(sizeof(FILE_RENAME_INFO) + bytes);
                auto* rename = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
                rename->ReplaceIfExists = FALSE; rename->RootDirectory = nullptr; rename->FileNameLength = (DWORD)bytes;
                memcpy(rename->FileName, target.path.data(), bytes);
                reply(SetFileInformationByHandle(source.item.h, FileRenameInfo, rename, (DWORD)buffer.size()) ? "250 Renamed." : "550 Rename failed.");
            } else {
                if (!target.open(parts, DELETE) || (cmd == "DELE") == target.directory()) { reply("550 File unavailable."); continue; }
                FILE_DISPOSITION_INFO remove{TRUE};
                reply(SetFileInformationByHandle(target.item.h, FileDispositionInfo, &remove, sizeof(remove)) ? "250 Deleted." : "550 Delete failed.");
            }
            continue;
        }
        reply("502 Command not implemented.");
    }
}
