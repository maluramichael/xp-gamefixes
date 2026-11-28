#include "core/log.h"

#include "core/module.h"

#include <windows.h>
#include <cstdarg>
#include <cstdio>

namespace core::log {

namespace {
HANDLE g_file = INVALID_HANDLE_VALUE;
CRITICAL_SECTION g_lock;
bool g_lockReady = false;
}  // namespace

bool open(const char* fileName) {
    if (!g_lockReady) {
        InitializeCriticalSection(&g_lock);
        g_lockReady = true;
    }
    EnterCriticalSection(&g_lock);
    if (g_file == INVALID_HANDLE_VALUE) {
        std::string path = selfPathWithExtension(".log");
        if (fileName != nullptr) {
            path = modulePath(selfModule());
            path = path.substr(0, path.find_last_of("\\/") + 1) + fileName;
        }
        g_file = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
        if (g_file != INVALID_HANDLE_VALUE) {
            // Texte sind UTF-8 (/utf-8). Mit BOM zeigt auch Notepad auf XP die Umlaute richtig.
            static const char bom[] = "\xEF\xBB\xBF";
            DWORD written = 0;
            WriteFile(g_file, bom, 3, &written, nullptr);
        }
    }
    bool ok = g_file != INVALID_HANDLE_VALUE;
    LeaveCriticalSection(&g_lock);
    return ok;
}

void write(const char* format, ...) {
    if (!g_lockReady) {
        return;
    }
    char line[2048];
    SYSTEMTIME t;
    GetLocalTime(&t);
    int n = _snprintf(line, sizeof(line), "%02u:%02u:%02u.%03u ", t.wHour, t.wMinute, t.wSecond,
                      t.wMilliseconds);
    if (n < 0) {
        n = 0;
    }
    va_list args;
    va_start(args, format);
    int m = _vsnprintf(line + n, sizeof(line) - n - 3, format, args);
    va_end(args);
    if (m < 0) {
        n = static_cast<int>(sizeof(line)) - 3;  // abgeschnitten
    } else {
        n += m;
    }
    line[n++] = '\r';
    line[n++] = '\n';

    EnterCriticalSection(&g_lock);
    if (g_file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(g_file, line, static_cast<DWORD>(n), &written, nullptr);
    }
    LeaveCriticalSection(&g_lock);
}

namespace {
std::string toUtf8(const wchar_t* text, int length) {
    int n = WideCharToMultiByte(CP_UTF8, 0, text, length, nullptr, 0, nullptr, nullptr);
    if (n <= 0) {
        return std::string();
    }
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, length, &out[0], n, nullptr, nullptr);
    return out;
}
}  // namespace

std::string ansi(const std::string& text) {
    if (text.empty()) {
        return text;
    }
    int n = MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (n <= 0) {
        return text;
    }
    std::wstring wide(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<int>(text.size()), &wide[0], n);
    return toUtf8(wide.data(), n);
}

std::string errorText(unsigned long error) {
    wchar_t buffer[512] = {};
    DWORD n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, error, 0, buffer,
                             sizeof(buffer) / sizeof(buffer[0]), nullptr);
    while (n > 0 && (buffer[n - 1] == L'\r' || buffer[n - 1] == L'\n' || buffer[n - 1] == L' ')) {
        --n;
    }
    return toUtf8(buffer, static_cast<int>(n));
}

void close() {
    if (!g_lockReady) {
        return;
    }
    EnterCriticalSection(&g_lock);
    if (g_file != INVALID_HANDLE_VALUE) {
        CloseHandle(g_file);
        g_file = INVALID_HANDLE_VALUE;
    }
    LeaveCriticalSection(&g_lock);
}

}  // namespace core::log
