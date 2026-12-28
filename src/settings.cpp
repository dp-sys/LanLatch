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
    s.folder = read(path, L"Folder");
    s.adapter = read(path, L"Adapter"); s.ip = read(path, L"IP");
    s.username = read(path, L"Username", L"user"); s.password = decrypt(read(path, L"Password"));
    unsigned long port = wcstoul(read(path, L"Port", L"2121").c_str(), nullptr, 10);
    if (port > 0 && port <= 65535) s.port = (unsigned short)port;
    s.read = read(path, L"Read", L"1") == L"1";
    s.write = read(path, L"Write", L"0") == L"1";
    s.anonymous = read(path, L"Anonymous", L"1") == L"1";
    return s;
}
bool saveSettings(const Settings& s) {
    auto path = iniPath(); if (path.empty()) return false;
    std::wstring encrypted = encrypt(s.password);
    if (!s.password.empty() && encrypted.empty()) return false;
    // Initialize as UTF-16 so the Windows profile API preserves arbitrary folder names.
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) { WORD bom = 0xfeff; DWORD n; WriteFile(file, &bom, sizeof(bom), &n, nullptr); CloseHandle(file); }
    bool ok = put(path, L"Folder", s.folder) && put(path, L"Adapter", s.adapter) && put(path, L"IP", s.ip) &&
        put(path, L"Username", s.username) && put(path, L"Password", encrypted) && put(path, L"Port", std::to_wstring(s.port)) &&
        put(path, L"Read", s.read ? L"1" : L"0") && put(path, L"Write", s.write ? L"1" : L"0") && put(path, L"Anonymous", s.anonymous ? L"1" : L"0");
    return ok;
}
