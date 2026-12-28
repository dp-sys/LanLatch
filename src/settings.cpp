#include "settings.h"
#include <shlobj.h>
#include <wincrypt.h>
#include <vector>

namespace {
std::wstring iniPath() {
    PWSTR appData = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, KF_FLAG_CREATE, nullptr, &appData))) return {};
    std::wstring path = std::wstring(appData) + L"\\LanLatch";
    CoTaskMemFree(appData);
    CreateDirectoryW(path.c_str(), nullptr);
    return path + L"\\settings.ini";
}
std::wstring read(const std::wstring& path, const wchar_t* key, const wchar_t* fallback = L"") {
    std::wstring result(32768, L'\0');
    DWORD n = GetPrivateProfileStringW(L"LanLatch", key, fallback, result.data(), (DWORD)result.size(), path.c_str());
    result.resize(n); return result;
}
bool put(const std::wstring& path, const wchar_t* key, const std::wstring& val) {
    return WritePrivateProfileStringW(L"LanLatch", key, val.c_str(), path.c_str()) != 0;
}
std::wstring encrypt(const std::wstring& value) {
    if (value.empty()) return {};
    DATA_BLOB in{(DWORD)(value.size() * sizeof(wchar_t)), (BYTE*)value.data()}, out{};
    if (!CryptProtectData(&in, L"LanLatch", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    const wchar_t* digits = L"0123456789ABCDEF";
    std::wstring hex;
    for (DWORD i = 0; i < out.cbData; ++i) { hex += digits[out.pbData[i] >> 4]; hex += digits[out.pbData[i] & 15]; }
    LocalFree(out.pbData); return hex;
}
std::wstring decrypt(const std::wstring& value) {
    if (value.empty() || value.size() % 2) return {};
    auto digit = [](wchar_t c) -> int { if (c >= L'0' && c <= L'9') return c - L'0'; if (c >= L'A' && c <= L'F') return c - L'A' + 10; return -1; };
    std::vector<BYTE> bytes;
    for (size_t i = 0; i < value.size(); i += 2) {
        int a = digit(value[i]), b = digit(value[i + 1]); if (a < 0 || b < 0) return {};
        bytes.push_back((BYTE)((a << 4) | b));
    }
    DATA_BLOB in{(DWORD)bytes.size(), bytes.data()}, out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    std::wstring password;
    if (out.cbData % sizeof(wchar_t) == 0) password.assign(reinterpret_cast<wchar_t*>(out.pbData), out.cbData / sizeof(wchar_t));
    SecureZeroMemory(out.pbData, out.cbData); LocalFree(out.pbData); return password;
}
}
Settings loadSettings() {
    Settings s; auto path = iniPath(); if (path.empty()) return s;
    auto countText = read(path, L"FolderCount");
    if (countText.empty()) {
        // Migrate the single-folder settings from older versions.
        auto folder = read(path, L"Folder");
        if (!folder.empty()) s.folders.push_back({folder, read(path, L"Write", L"0") == L"1"});
    } else {
        wchar_t* end = nullptr;
        auto count = wcstoull(countText.c_str(), &end, 10);
        if (end && !*end) for (unsigned long long i = 0; i < count; ++i) {
            auto key = std::to_wstring(i);
            auto folder = read(path, (L"Folder" + key).c_str());
            if (folder.empty()) break;
            s.folders.push_back({folder, read(path, (L"Write" + key).c_str(), L"0") == L"1"});
        }
    }
    s.adapter = read(path, L"Adapter"); s.ip = read(path, L"IP");
    s.username = read(path, L"Username", L"user"); s.password = decrypt(read(path, L"Password"));
    unsigned long port = wcstoul(read(path, L"Port", L"2121").c_str(), nullptr, 10);
    if (port > 0 && port <= 65535) s.port = (unsigned short)port;
    s.anonymous = read(path, L"Anonymous", L"1") == L"1";
    return s;
}
bool saveSettings(const Settings& s) {
    auto path = iniPath(); if (path.empty()) return false;
    std::wstring encrypted = encrypt(s.password);
    if (!s.password.empty() && encrypted.empty()) return false;
    // Write a complete UTF-16 settings file, then replace the old one.
    std::wstring temp = path + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    WORD bom = 0xfeff; DWORD n = 0;
    bool ok = WriteFile(file, &bom, sizeof(bom), &n, nullptr) && n == sizeof(bom);
    CloseHandle(file);
    ok = ok && put(temp, L"FolderCount", std::to_wstring(s.folders.size())) &&
        put(temp, L"Adapter", s.adapter) && put(temp, L"IP", s.ip) &&
        put(temp, L"Username", s.username) && put(temp, L"Password", encrypted) && put(temp, L"Port", std::to_wstring(s.port)) &&
        put(temp, L"Anonymous", s.anonymous ? L"1" : L"0");
    for (size_t i = 0; ok && i < s.folders.size(); ++i) {
        auto key = std::to_wstring(i);
        ok = put(temp, (L"Folder" + key).c_str(), s.folders[i].path) &&
            put(temp, (L"Write" + key).c_str(), s.folders[i].write ? L"1" : L"0");
    }
    WritePrivateProfileStringW(nullptr, nullptr, nullptr, temp.c_str());
    if (ok) ok = MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    if (!ok) DeleteFileW(temp.c_str());
    return ok;
}
