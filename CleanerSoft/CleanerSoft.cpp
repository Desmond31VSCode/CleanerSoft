// CleanerSoft.cpp — GUI-версия (Win32 API, без сторонних библиотек)
// Сборка: /std:c++17, Подсистема: Windows (/SUBSYSTEM:WINDOWS), /utf-8
// ВАЖНО: файл должен быть сохранён в UTF-8 с BOM.
//
// Правила: кнопка «Правила» на главном экране. Своё правило = формат -> папка.
// Свои правила всегда сильнее встроенных, пока их не удалишь из списка.
// Хранятся в custom_rules.txt рядом с exe.
//
// === CLICK-NAV === Двойной клик по строке открывает папку с выделением файла.
// === VLIST === Список виртуальный (LVS_OWNERDATA): строки хранятся в g_rows.
// === SHOWALL === Во время сканирования показываются первые PREVIEW_ROWS строк,
// после завершения кнопка «Стоп» становится «Показать все: N» — открывает весь список.
// === NEW === Добавлены: порог больших файлов, поиск по маске (выпадающий список
// с редактируемым набором расширений), структура в файл, диски, Java-процессы.

#include <windows.h>
#include <commctrl.h>
#include <shobjidl.h>
#include <shlobj.h>
#include "resource.h"
#include <tlhelp32.h>
#include <psapi.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include <cwctype>

#ifdef _MSC_VER
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "psapi.lib")
#endif

namespace fs = std::filesystem;
using std::string;
using std::wstring;
using steady_clock = std::chrono::steady_clock;

// ---------- настройки ----------
static const wchar_t* DEFAULT_FOLDER = L"C:\\Users\\pokro\\Downloads";
static const wchar_t* BIG_REPORT = L"big_files_report.txt";
static const wchar_t* SETTINGS_NAME = L"detector_last.txt";
static const wchar_t* MASKS_NAME = L"my_masks.txt";   // === NEW ===

static const size_t PREVIEW_ROWS = 500;
static const int DEFAULT_BIG_MB = 1024;

static const std::set<wstring> SKIP_DIRS = {
    L"$recycle.bin", L"system volume information", L"windows",
    L"program files", L"program files (x86)", L"programdata", L"appdata",
    L".git", L"node_modules", L"__pycache__", L"venv", L".venv", L".minecraft",
    L"sorted",
};
static const std::set<wstring> SKIP_FILES = {
    L"pagefile.sys", L"hiberfil.sys", L"swapfile.sys",
};
static const std::vector<wstring> CATEGORIES = {
    L"Картинки", L"Видео", L"Музыка", L"Документы", L"Архивы", L"Установщики",
    L"Моды", L"Схематики", L"Lua", L"Код", L"Дубликаты",
};
static const std::set<wstring> SCRIPTS = {
    L"sorter.py", L"unsorter.py", L"sorter_deep.py", L"unsorter_deep.py",
};
static const wchar_t* MONTHS[] = { L"январь", L"февраль", L"март", L"апрель",
    L"май", L"июнь", L"июль", L"август", L"сентябрь", L"октябрь",
    L"ноябрь", L"декабрь" };

static const std::vector<std::pair<wstring, std::vector<wstring>>> EXT_MAP = {
    { L"Картинки",{ L".jpg", L".jpeg", L".png", L".gif", L".webp", L".bmp", L".svg" } },
    { L"Видео",{ L".mp4", L".mkv", L".avi", L".mov", L".webm" } },
    { L"Музыка",{ L".mp3", L".wav", L".flac", L".ogg", L".m4a" } },
    { L"Документы",{ L".pdf", L".docx", L".doc", L".txt", L".xlsx", L".pptx", L".csv" } },
    { L"Архивы",{ L".zip", L".rar", L".7z", L".tar", L".gz" } },
    { L"Установщики",{ L".exe", L".msi", L".apk" } },
    { L"Моды",{ L".jar", L".mcaddon", L".mcpack", L".mcworld", L".litematic" } },
    { L"Схематики",{ L".schem", L".nbt", L".schematic" } },
    { L"Lua",{ L".lua", L".luac", L".rockspec" } },
    { L"Код",{ L".py", L".js", L".html", L".css", L".json", L".java", L".c", L".cpp" } },
};

// === NEW === базовый набор масок для выпадающего списка
static const std::vector<wstring> BASE_MASKS = {
    L"jpg", L"png", L"mp4", L"mp3", L"pdf", L"zip", L"jar",
    L"lua", L"py", L"exe", L"*",
};

// ---------- идентификаторы ----------
#define IDC_BTN_DETECT 2001
#define IDC_BTN_BIG 2002
#define IDC_BTN_EMPTY 2003
#define IDC_BTN_UNSORT 2004
#define IDC_BTN_SORT 2005
#define IDC_BTN_STOP 2006
#define IDC_BTN_BROWSE 2007
#define IDC_BTN_BROWSE2 2008
#define IDC_ED_FOLDER 2009
#define IDC_ED_DAYS 2010
#define IDC_ED_ARCHIVE 2011
#define IDC_CHK_ARCHIVE 2012
#define IDC_BTN_RULES 2013
#define IDM_ABOUT 2100
#define IDM_EXIT 2101
#define IDM_RULES 2102

#define IDC_ED_BIGMB 2014
#define IDC_CB_MASK 2015
#define IDC_BTN_FIND 2016
#define IDC_BTN_STRUCT 2017
#define IDC_BTN_DRIVES 2018
#define IDC_BTN_JAVA 2019
#define IDC_BTN_KILLJAVA 2020
#define IDC_BTN_MASKS 2021

#define WM_APP_CLEAR (WM_APP + 1)
#define WM_APP_LOG (WM_APP + 2)
#define WM_APP_ROW (WM_APP + 3)
#define WM_APP_DONE (WM_APP + 4)

struct Row { wstring c1, c2, c3; wstring path; };

struct Op {
    int kind = 0;
    wstring folder;
    int days = 365;
    bool archive = false;
    wstring archivePath;
    uintmax_t bigMinBytes = (uintmax_t)DEFAULT_BIG_MB * 1024 * 1024;
    wstring mask;
};

// ---------- глобальное ----------
static HWND  g_hwnd = nullptr, g_list = nullptr, g_status = nullptr;
static HWND  g_edFolder = nullptr, g_edDays = nullptr;
static HWND  g_chkArchive = nullptr, g_edArchive = nullptr;
static HWND  g_btnStop = nullptr;
static HWND  g_edBigMb = nullptr;
static HWND  g_cbMask = nullptr;
static HWND  g_btnFind = nullptr, g_btnStruct = nullptr;
static HWND  g_btnDrives = nullptr, g_btnJava = nullptr, g_btnKillJava = nullptr;
static HWND  g_btnMasks = nullptr;

static HFONT g_font = nullptr;
static std::thread g_thread;
static std::atomic<bool> g_cancel{ false };
static std::atomic<bool> g_running{ false };
static std::wstring g_exe_dir;

// === VLIST ===
static std::vector<Row> g_rows;
static CRITICAL_SECTION g_rows_cs;
static int g_shown_rows = 0;

// === ПРАВИЛА ===
static const wchar_t* RULES_NAME = L"custom_rules.txt";
static std::vector<std::pair<wstring, wstring>> g_custom_rules;

// === NEW === свои маски
static std::vector<wstring> g_my_masks;

// ---------- утилиты ----------
static wstring lower_w(wstring s) {
    for (wchar_t& c : s) c = (wchar_t)towlower(c);
    return s;
}
static wstring trim_w(wstring s) {
    size_t a = s.find_first_not_of(L" \t\r\n\"");
    size_t b = s.find_last_not_of(L" \t\r\n\"");
    return a == wstring::npos ? L"" : s.substr(a, b - a + 1);
}
static string w2utf8(const wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(),
        nullptr, 0, nullptr, nullptr);
    string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(),
        s.data(), n, nullptr, nullptr);
    return s;
}
static wstring utf8_2w(const string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}
static wstring ec_to_w(const std::error_code& ec) {
    if (!ec) return L"";
    std::string m = ec.message();
    int n = MultiByteToWideChar(CP_ACP, 0, m.c_str(), (int)m.size(), nullptr, 0);
    wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_ACP, 0, m.c_str(), (int)m.size(), w.data(), n);
    return w;
}
static wstring fmt_size(double n) {
    const wchar_t* units[] = { L"Б", L"КБ", L"МБ", L"ГБ", L"ТБ" };
    int u = 0;
    while (n >= 1024.0 && u < 4) { n /= 1024.0; ++u; }
    wchar_t buf[64];
    if (u == 0) swprintf(buf, 64, L"%.0f %s", n, units[u]);
    else        swprintf(buf, 64, L"%.1f %s", n, units[u]);
    return buf;
}
static double unix_now() {
    return std::chrono::duration<double>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}
static std::wstring exe_dir() {
    wchar_t buf[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    wstring p = buf;
    size_t s = p.find_last_of(L"\\/");
    return s == wstring::npos ? L"." : p.substr(0, s);
}

// === ПРАВИЛА ===
static void save_rules() {
    std::ofstream out(fs::path(g_exe_dir) / RULES_NAME, std::ios::binary | std::ios::trunc);
    if (!out) return;
    for (auto& r : g_custom_rules)
        out << w2utf8(r.first) << " - " << w2utf8(r.second) << "\n";
}
static void load_rules() {
    std::ifstream in(fs::path(g_exe_dir) / RULES_NAME, std::ios::binary);
    if (!in) return;
    std::string s((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    g_custom_rules.clear();
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t eol = s.find('\n', pos);
        string line = s.substr(pos, (eol == string::npos ? s.size() : eol) - pos);
        pos = (eol == string::npos) ? s.size() + 1 : eol + 1;
        size_t dash = line.find('-');
        if (dash == string::npos) continue;
        wstring ext = trim_w(utf8_2w(line.substr(0, dash)));
        wstring cat = trim_w(utf8_2w(line.substr(dash + 1)));
        if (ext.empty() || cat.empty()) continue;
        if (ext[0] != L'.') ext = L"." + ext;
        ext = lower_w(ext);
        if (lower_w(cat) == L"дубликаты") continue;
        g_custom_rules.push_back({ ext, cat });
    }
}
static std::vector<wstring> all_categories() {
    std::vector<wstring> v = CATEGORIES;
    for (auto& r : g_custom_rules)
        if (std::find(v.begin(), v.end(), r.second) == v.end())
            v.push_back(r.second);
    return v;
}

// === NEW === маски: сохранение/загрузка
static void save_masks() {
    std::ofstream out(fs::path(g_exe_dir) / MASKS_NAME, std::ios::binary | std::ios::trunc);
    if (!out) return;
    for (auto& m : g_my_masks)
        out << w2utf8(m) << "\n";
}
static void load_masks() {
    g_my_masks.clear();
    std::ifstream in(fs::path(g_exe_dir) / MASKS_NAME, std::ios::binary);
    if (!in) return;
    std::string s((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t eol = s.find('\n', pos);
        string line = s.substr(pos, (eol == string::npos ? s.size() : eol) - pos);
        pos = (eol == string::npos) ? s.size() + 1 : eol + 1;
        wstring m = trim_w(utf8_2w(line));
        if (!m.empty()) g_my_masks.push_back(m);
    }
}
// все маски для комбобокса: базовые + свои (без дублей)
static std::vector<wstring> all_masks() {
    std::vector<wstring> v = BASE_MASKS;
    for (auto& m : g_my_masks)
        if (std::find(v.begin(), v.end(), m) == v.end())
            v.push_back(m);
    return v;
}

static double file_last_used(const fs::path& p) {
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fad)) {
        ULARGE_INTEGER ua, uw;
        ua.LowPart = fad.ftLastAccessTime.dwLowDateTime;
        ua.HighPart = fad.ftLastAccessTime.dwHighDateTime;
        uw.LowPart = fad.ftLastWriteTime.dwLowDateTime;
        uw.HighPart = fad.ftLastWriteTime.dwHighDateTime;
        uintmax_t a = ua.QuadPart, w = uw.QuadPart;
        uintmax_t m = (a > w) ? a : w;
        return (double)(m - 116444736000000000ULL) / 10000000.0;
    }
    std::error_code ec;
    auto t = fs::last_write_time(p, ec);
    if (ec) return 0.0;
    auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        t - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
    return std::chrono::duration<double>(sys.time_since_epoch()).count();
}
static std::tm write_time_tm(const fs::path& p) {
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fad)) {
        FILETIME local;
        FileTimeToLocalFileTime(&fad.ftLastWriteTime, &local);
        SYSTEMTIME st;
        FileTimeToSystemTime(&local, &st);
        std::tm tmv{};
        tmv.tm_year = st.wYear - 1900;
        tmv.tm_mon = st.wMonth - 1;
        tmv.tm_mday = st.wDay;
        return tmv;
    }
    std::error_code ec;
    auto t = fs::last_write_time(p, ec);
    auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        t - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
    time_t tt = std::chrono::system_clock::to_time_t(sys);
    std::tm tmv{};
    localtime_s(&tmv, &tt);
    return tmv;
}
static bool move_file(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    fs::rename(from, to, ec);
    if (!ec) return true;
    ec = std::error_code();
    fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
    if (ec) return false;
    ec = std::error_code();
    fs::remove(from, ec);
    return true;
}
static size_t path_depth(const fs::path& p) {
    size_t n = 0;
    for (auto it = p.begin(); it != p.end(); ++it) ++n;
    return n;
}
static fs::path unique_dest(const fs::path& dir, const fs::path& name) {
    fs::path dest = dir / name;
    int i = 1;
    while (fs::exists(dest)) {
        dest = dir / (name.stem().wstring() + L" (" + std::to_wstring(i) +
            L")" + name.extension().wstring());
        ++i;
    }
    return dest;
}
static wstring rel_str(const fs::path& p, const fs::path& root) {
    std::error_code e;
    auto r = fs::relative(p, root, e);
    return e ? p.wstring() : r.wstring();
}
static wstring detect_category(const wstring& filename) {
    size_t dot = filename.find_last_of(L'.');
    if (dot == wstring::npos) return L"";
    wstring ext = lower_w(filename.substr(dot));
    for (auto& r : g_custom_rules)
        if (r.first == ext) return r.second;
    for (auto& item : EXT_MAP)
        for (auto& e : item.second)
            if (ext == e) return item.first;
    return L"";
}

// ---------- MD5 ----------
namespace md5ns {
    inline uint32_t rol(uint32_t x, int c) { return (x << c) | (x >> (32 - c)); }
    struct MD5 {
        uint32_t a = 0x67452301, b = 0xefcdab89, c = 0x98badcfe, d = 0x10325476;
        uint64_t total = 0;
        unsigned char buf[64];
        size_t used = 0;
        MD5() { std::memset(buf, 0, sizeof buf); }
        void process(const unsigned char* p) {
            static uint32_t K[64];
            static const int S[16] = { 7,12,17,22,5,9,14,20,4,11,16,23,6,10,15,21 };
            static bool inited = false;
            if (!inited) {
                for (int i = 0; i < 64; ++i)
                    K[i] = (uint32_t)std::floor(std::fabs(std::sin(i + 1)) * 4294967296.0);
                inited = true;
            }
            uint32_t m[16];
            for (int i = 0; i < 16; ++i)
                m[i] = (uint32_t)p[i * 4] | ((uint32_t)p[i * 4 + 1] << 8) |
                ((uint32_t)p[i * 4 + 2] << 16) | ((uint32_t)p[i * 4 + 3] << 24);
            uint32_t A = a, B = b, C = c, D = d;
            for (int i = 0; i < 64; ++i) {
                uint32_t f; int g;
                if (i < 16) { f = (B & C) | (~B & D); g = i; }
                else if (i < 32) { f = (D & B) | (~D & C); g = (5 * i + 1) & 15; }
                else if (i < 48) { f = B ^ C ^ D;          g = (3 * i + 5) & 15; }
                else { f = C ^ (B | ~D);       g = (7 * i) & 15; }
                uint32_t tmp = D;
                D = C; C = B;
                B = B + rol(f + A + K[i] + m[g], S[(i / 16) * 4 + (i % 4)]);
                A = tmp;
            }
            a += A; b += B; c += C; d += D;
        }
        void update(const unsigned char* data, size_t n) {
            total += n;
            while (n) {
                size_t take = 64 - used;
                if (take > n) take = n;
                std::memcpy(buf + used, data, take);
                used += take; data += take; n -= take;
                if (used == 64) { process(buf); used = 0; }
            }
        }
        wstring final_hex() {
            uint64_t bits = total * 8;
            unsigned char pad[72];
            std::memset(pad, 0, sizeof pad);
            pad[0] = 0x80;
            size_t padlen = (used < 56) ? (56 - used) : (120 - used);
            unsigned char tail[8];
            for (int i = 0; i < 8; ++i) tail[i] = (unsigned char)(bits >> (8 * i));
            update(pad, padlen);
            update(tail, 8);
            unsigned char out[16];
            uint32_t regs[4];
            regs[0] = a; regs[1] = b; regs[2] = c; regs[3] = d;
            for (int i = 0; i < 4; ++i)
                for (int j = 0; j < 4; ++j)
                    out[i * 4 + j] = (unsigned char)(regs[i] >> (8 * j));
            static const wchar_t* hexd = L"0123456789abcdef";
            wstring s;
            s.reserve(32);
            for (int i = 0; i < 16; ++i) {
                s += hexd[out[i] >> 4];
                s += hexd[out[i] & 15];
            }
            return s;
        }
    };
}
static std::pair<uintmax_t, wstring> file_hash(const fs::path& p, uintmax_t size) {
    const uintmax_t CHUNK = 1u << 20;
    md5ns::MD5 h;
    std::ifstream in(p, std::ios::binary);
    if (!in) return std::make_pair(size, wstring());
    std::vector<char> buf((size_t)CHUNK);
    uintmax_t first = (size < CHUNK) ? size : CHUNK;
    in.read(buf.data(), (std::streamsize)first);
    h.update((const unsigned char*)buf.data(), (size_t)first);
    if (size > CHUNK * 2) {
        in.seekg(-(std::streamoff)CHUNK, std::ios::end);
        in.read(buf.data(), (std::streamsize)CHUNK);
        h.update((const unsigned char*)buf.data(), (size_t)CHUNK);
    }
    return std::make_pair(size, h.final_hex());
}

// ---------- связь потока с окном ----------
static void post_log(const wstring& s) {
    PostMessageW(g_hwnd, WM_APP_LOG, 0, (LPARAM)(new wstring(s)));
}
static void post_row(const wstring& a, const wstring& b, const wstring& c,
    const wstring& path = L"") {
    Row* r = new Row();
    r->c1 = a; r->c2 = b; r->c3 = c; r->path = path;
    PostMessageW(g_hwnd, WM_APP_ROW, 0, (LPARAM)r);
}
static void post_clear() {
    PostMessageW(g_hwnd, WM_APP_CLEAR, 0, 0);
}
static void post_done(const wstring& s) {
    PostMessageW(g_hwnd, WM_APP_DONE, 0, (LPARAM)(new wstring(s)));
}

// ---------- 1. Детектор заброшенных ----------
static void op_detector(const Op& op) {
    double thr = unix_now() - op.days * 86400.0;
    struct S { double used = 0; uintmax_t size = 0; wstring path; };
    std::vector<S> stale;
    long checked = 0;
    auto t0 = steady_clock::now(), last = t0;
    post_log(L"Сканирую: " + op.folder);
    std::error_code ec, ec2;
    fs::recursive_directory_iterator it(
        fs::path(op.folder), fs::directory_options::skip_permission_denied, ec), end;
    if (ec) { post_done(L"Нет доступа к папке."); return; }
    while (it != end) {
        if (g_cancel) break;
        try {
            const fs::path& p = it->path();
            if (it->is_directory(ec2)) {
                ec2.clear();
                if (SKIP_DIRS.count(lower_w(p.filename().wstring())))
                    it.disable_recursion_pending();
            }
            else if (it->is_regular_file(ec2)) {
                ec2.clear();
                auto nw = steady_clock::now();
                if (nw - last >= std::chrono::milliseconds(500)) {
                    post_log(L"Проверено: " + std::to_wstring(checked) +
                        L" | найдено: " + std::to_wstring(stale.size()));
                    last = nw;
                }
                double used = file_last_used(p);
                if (used < thr) {
                    uintmax_t sz = it->file_size(ec2);
                    if (ec2) { ec2.clear(); sz = 0; }
                    S s{}; s.used = used; s.size = sz; s.path = p.wstring();
                    stale.push_back(s);
                }
                ++checked;
            }
            else ec2.clear();
        }
        catch (...) {}
        it.increment(ec2);
        if (ec2) break;
    }
    if (g_cancel) { post_done(L"Остановлено."); return; }
    std::sort(stale.begin(), stale.end(),
        [](const S& x, const S& y) { return x.used < y.used; });
    uintmax_t total = 0;
    for (size_t i = 0; i < stale.size(); ++i) total += stale[i].size;
    double el = std::chrono::duration<double>(steady_clock::now() - t0).count();
    for (size_t i = 0; i < stale.size(); ++i) {
        long age = (long)((unix_now() - stale[i].used) / 86400.0);
        wstring rel = rel_str(fs::path(stale[i].path), fs::path(op.folder));
        post_row(std::to_wstring(age) + L" дн", fmt_size((double)stale[i].size),
            rel, stale[i].path);
    }
    wstring summary = L"За " + std::to_wstring((int)el) + L" сек: файлов без доступа " +
        std::to_wstring(op.days) + L"+ дней — " + std::to_wstring(stale.size()) +
        L" (" + fmt_size((double)total) + L")";
    if (stale.empty() || !op.archive) { post_done(summary); return; }
    wstring msg = L"Переместить " + std::to_wstring(stale.size()) +
        L" файлов (" + fmt_size((double)total) + L") в архив:\n" + op.archivePath +
        L"\n\nСтруктура подпапок сохранится.";
    if (MessageBoxW(g_hwnd, msg.c_str(), L"Архивировать?",
        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES || g_cancel) {
        post_done(summary + L". Ничего не перемещено.");
        return;
    }
    fs::path dest_root(op.archivePath);
    std::error_code e;
    fs::create_directories(dest_root, e);
    long moved = 0;
    for (size_t i = 0; i < stale.size(); ++i) {
        if (g_cancel) break;
        std::error_code e2;
        fs::path dest = dest_root /
            fs::relative(fs::path(stale[i].path), fs::path(op.folder), e2);
        if (e2) continue;
        fs::create_directories(dest.parent_path(), e2);
        if (fs::exists(dest)) continue;
        if (move_file(fs::path(stale[i].path), dest)) ++moved;
    }
    post_done(summary + L". Перемещено в архив: " + std::to_wstring(moved));
}

// ---------- 2. Большие файлы ----------
static void op_big(const Op& op) {
    post_log(L"Ищу файлы больше " + fmt_size((double)op.bigMinBytes) + L": " + op.folder);
    std::vector<std::pair<uintmax_t, wstring>> found;
    long done = 0;
    auto t0 = steady_clock::now();
    std::error_code ec, ec2;
    fs::recursive_directory_iterator it(
        fs::path(op.folder), fs::directory_options::skip_permission_denied, ec), end;
    if (ec) { post_done(L"Нет доступа к папке."); return; }
    while (it != end) {
        if (g_cancel) break;
        try {
            const fs::path& p = it->path();
            if (it->is_directory(ec2)) {
                ec2.clear();
                if (SKIP_DIRS.count(lower_w(p.filename().wstring())))
                    it.disable_recursion_pending();
            }
            else if (it->is_regular_file(ec2)) {
                ec2.clear();
                ++done;
                if (!SKIP_FILES.count(lower_w(p.filename().wstring()))) {
                    uintmax_t sz = it->file_size(ec2);
                    if (ec2) ec2.clear();
                    else if (sz >= op.bigMinBytes) {
                        std::pair<uintmax_t, wstring> f(sz, p.wstring());
                        found.push_back(f);
                    }
                }
                if (done % 1000 == 0)
                    post_log(L"Просмотрено: " + std::to_wstring(done) +
                        L" | найдено: " + std::to_wstring(found.size()));
            }
            else ec2.clear();
        }
        catch (...) {}
        it.increment(ec2);
        if (ec2) break;
    }
    if (g_cancel) { post_done(L"Остановлено."); return; }
    std::sort(found.begin(), found.end(),
        [](const std::pair<uintmax_t, wstring>& x,
            const std::pair<uintmax_t, wstring>& y) { return x.first > y.first; });
    uintmax_t total = 0;
    for (size_t i = 0; i < found.size(); ++i) total += found[i].first;
    for (size_t i = 0; i < found.size(); ++i)
        post_row(L"больше " + fmt_size((double)op.bigMinBytes),
            fmt_size((double)found[i].first), found[i].second, found[i].second);
    fs::path report = fs::path(g_exe_dir) / BIG_REPORT;
    {
        std::ofstream out(report, std::ios::binary);
        if (out) {
            out << "\xEF\xBB\xBF";
            out << "Отчёт: файлы больше " << w2utf8(fmt_size((double)op.bigMinBytes)) << "\n";
            out << "Где искали: " << w2utf8(op.folder) << "\n";
            time_t t = time(nullptr);
            char when[64];
            std::tm tmv;
            memset(&tmv, 0, sizeof tmv);
            localtime_s(&tmv, &t);
            strftime(when, sizeof when, "%d.%m.%Y %H:%M", &tmv);
            out << "Когда: " << when << "\n";
            out << "Найдено: " << found.size() << " файлов, всего "
                << w2utf8(fmt_size((double)total)) << "\n";
            out << std::string(80, '-') << "\n";
            for (size_t i = 0; i < found.size(); ++i)
                out << w2utf8(fmt_size((double)found[i].first)) << "  "
                << w2utf8(found[i].second) << "\n";
        }
    }
    double el = std::chrono::duration<double>(steady_clock::now() - t0).count();
    post_done(L"Готово за " + std::to_wstring((int)el) + L" сек: найдено " +
        std::to_wstring(found.size()) + L" файлов, суммарно " +
        fmt_size((double)total) + L". Отчёт: big_files_report.txt");
}

// ---------- 3. Пустые папки ----------
static bool is_empty_dir(const fs::path& dir) {
    std::error_code ec;
    fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
    if (ec) return false;
    for (; it != end; ++it) {
        std::error_code ec2;
        if (it->is_directory(ec2)) {
            if (ec2) return false;
            if (SKIP_DIRS.count(lower_w(it->path().filename().wstring()))) return false;
            if (!is_empty_dir(it->path())) return false;
        }
        else return false;
    }
    return true;
}
static void collect_empty(const fs::path& folder, std::vector<fs::path>& out) {
    std::error_code ec;
    fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end;
    if (ec) return;
    for (; it != end; ++it) {
        if (g_cancel) return;
        std::error_code ec2;
        if (!it->is_directory(ec2) || ec2) continue;
        fs::path p = it->path();
        if (SKIP_DIRS.count(lower_w(p.filename().wstring()))) continue;
        collect_empty(p, out);
        if (is_empty_dir(p)) out.push_back(p);
    }
}
static void op_empty(const Op& op) {
    post_log(L"Ищу пустые папки: " + op.folder);
    std::vector<fs::path> empties;
    collect_empty(fs::path(op.folder), empties);
    if (g_cancel) { post_done(L"Остановлено."); return; }
    if (empties.empty()) {
        post_done(L"Пустых папок не найдено — тут уже чисто.");
        return;
    }
    std::sort(empties.begin(), empties.end(),
        [](const fs::path& x, const fs::path& y) { return x.wstring() < y.wstring(); });
    for (size_t i = 0; i < empties.size(); ++i)
        post_row(L"пусто", L"", rel_str(empties[i], fs::path(op.folder)),
            empties[i].wstring());
    wstring msg = L"Найдено пустых папок: " + std::to_wstring(empties.size()) +
        L"\n\nУдалить безвозвратно (мимо корзины)?";
    if (MessageBoxW(g_hwnd, msg.c_str(), L"Удаление",
        MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES || g_cancel) {
        post_done(L"Отменено — ничего не удалено.");
        return;
    }
    std::sort(empties.begin(), empties.end(),
        [](const fs::path& x, const fs::path& y) {
            return path_depth(x) > path_depth(y);
        });
    long deleted = 0, prot = 0;
    for (size_t i = 0; i < empties.size(); ++i) {
        if (g_cancel) break;
        std::error_code ec2;
        if (!fs::exists(empties[i])) continue;
        if (SKIP_DIRS.count(lower_w(empties[i].filename().wstring()))) { ++prot; continue; }
        fs::remove_all(empties[i], ec2);
        if (!ec2) ++deleted;
        else post_log(L"Не удалось удалить: " + empties[i].wstring());
    }
    post_done(L"Удалено папок: " + std::to_wstring(deleted) +
        L", защищённых пропущено: " + std::to_wstring(prot));
}

// ---------- 4. Распаковка категорий ----------
static void collect_files(const fs::path& dir, std::vector<fs::path>& out) {
    std::error_code ec;
    fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
    if (ec) return;
    for (; it != end; ++it) {
        std::error_code ec2;
        if (it->is_directory(ec2)) collect_files(it->path(), out);
        else if (it->is_regular_file(ec2)) {
            if (!SCRIPTS.count(lower_w(it->path().filename().wstring())))
                out.push_back(it->path());
        }
    }
}
static void op_unsort(const Op& op) {
    post_log(L"Возвращаю файлы из категорий: " + op.folder);
    long moved = 0, skipped = 0;
    auto cats = all_categories();
    for (size_t ci = 0; ci < cats.size(); ++ci) {
        if (g_cancel) break;
        const wstring& cat = cats[ci];
        fs::path cat_dir = fs::path(op.folder) / cat;
        if (!fs::is_directory(cat_dir)) continue;
        std::vector<fs::path> files;
        collect_files(cat_dir, files);
        for (size_t i = 0; i < files.size(); ++i) {
            if (g_cancel) break;
            fs::path dest = unique_dest(fs::path(op.folder), files[i].filename());
            if (move_file(files[i], dest)) {
                post_row(L"возвращено", L"", rel_str(files[i], fs::path(op.folder)),
                    dest.wstring());
                ++moved;
            }
        }
        std::vector<fs::path> dirs;
        {
            std::error_code ec;
            fs::recursive_directory_iterator it(cat_dir,
                fs::directory_options::skip_permission_denied, ec), end;
            if (!ec)
                for (; it != end; ++it)
                    if (it->is_directory()) dirs.push_back(it->path());
        }
        std::sort(dirs.begin(), dirs.end(),
            [](const fs::path& x, const fs::path& y) {
                return path_depth(x) > path_depth(y);
            });
        for (size_t i = 0; i < dirs.size(); ++i) {
            std::error_code ec; fs::remove(dirs[i], ec);
        }
        { std::error_code ec; fs::remove(cat_dir, ec); }
        if (fs::exists(cat_dir)) {
            std::error_code ec;
            long rf = 0, rd = 0;
            fs::recursive_directory_iterator it(cat_dir,
                fs::directory_options::skip_permission_denied, ec), end;
            if (!ec)
                for (; it != end; ++it) {
                    if (it->is_directory()) ++rd; else ++rf;
                }
            if (rf || rd) {
                skipped += rf + rd;
                post_log(L"В " + cat + L"/ осталось: " + std::to_wstring(rf) +
                    L" файлов, " + std::to_wstring(rd) + L" папок — не трогаю");
            }
        }
    }
    if (g_cancel) { post_done(L"Остановлено."); return; }
    if (moved == 0 && skipped == 0)
        post_done(L"Возвращать нечего — всё уже на месте.");
    else
        post_done(L"Возвращено: " + std::to_wstring(moved) +
            L", оставлено нетронутым: " + std::to_wstring(skipped));
}

// ---------- 5. Глубокая сортировка ----------
static void op_sort(const Op& op) {
    post_log(L"Глубокая сортировка: " + op.folder);
    std::vector<fs::path> files;
    std::error_code ec;
    fs::directory_iterator it(fs::path(op.folder),
        fs::directory_options::skip_permission_denied, ec), end;
    if (ec) { post_done(L"Нет доступа к папке."); return; }
    for (; it != end; ++it) {
        std::error_code ec2;
        if (it->is_directory(ec2)) continue;
        if (SCRIPTS.count(lower_w(it->path().filename().wstring()))) continue;
        files.push_back(it->path());
    }
    std::sort(files.begin(), files.end(),
        [](const fs::path& x, const fs::path& y) { return x.wstring() < y.wstring(); });
    std::map<std::pair<uintmax_t, wstring>, wstring> known;
    long moved = 0, dups = 0, skipped = 0;
    for (size_t i = 0; i < files.size(); ++i) {
        if (g_cancel) break;
        fs::path f = files[i];
        uintmax_t size = 0;
        std::error_code ec2;
        size = fs::file_size(f, ec2);
        if (ec2) {
            post_row(L"ошибка чтения: " + ec_to_w(ec2), L"", f.filename().wstring(),
                f.wstring());
            ++skipped;
            continue;
        }
        wstring cat = detect_category(lower_w(f.filename().wstring()));
        if (cat.empty()) {
            wstring full = f.filename().wstring();
            size_t dot = full.find_last_of(L'.');
            wstring ext = (dot == wstring::npos) ? L"(нет расширения)" : full.substr(dot);
            post_row(L"без категории: " + ext, fmt_size((double)size), full,
                f.wstring());
            ++skipped;
            continue;
        }
        std::tm mt = write_time_tm(f);
        wstring sub = std::to_wstring(mt.tm_year + 1900) + L"-" + MONTHS[mt.tm_mon];
        std::pair<uintmax_t, wstring> key = file_hash(f, size);
        auto kt = known.find(key);
        if (kt != known.end()) {
            fs::path dup_dir = fs::path(op.folder) / L"Дубликаты";
            fs::create_directories(dup_dir, ec2);
            ec2.clear();
            fs::path dest = unique_dest(dup_dir, f.filename());
            std::error_code ec3;
            fs::rename(f, dest, ec3);
            if (ec3) {
                std::error_code ec4;
                fs::copy_file(f, dest, fs::copy_options::overwrite_existing, ec4);
                if (!ec4) {
                    std::error_code ec5;
                    fs::remove(f, ec5);
                    ec3 = ec5;
                }
            }
            if (!ec3) {
                post_row(L"Дубликаты (копия " + kt->second + L")",
                    fmt_size((double)size), f.filename().wstring(), dest.wstring());
                ++dups;
            }
            else {
                post_row(L"не удалось: " + ec_to_w(ec3),
                    fmt_size((double)size), f.filename().wstring(), f.wstring());
                ++skipped;
            }
            continue;
        }
        known[key] = f.filename().wstring();
        fs::path target_dir = fs::path(op.folder) / cat / sub;
        fs::create_directories(target_dir, ec2);
        if (ec2) {
            post_row(L"не создать папку: " + ec_to_w(ec2),
                fmt_size((double)size), target_dir.wstring(), target_dir.wstring());
            ++skipped;
            continue;
        }
        fs::path dest = unique_dest(target_dir, f.filename());
        std::error_code ec3;
        fs::rename(f, dest, ec3);
        if (ec3) {
            std::error_code ec4;
            fs::copy_file(f, dest, fs::copy_options::overwrite_existing, ec4);
            if (!ec4) {
                std::error_code ec5;
                fs::remove(f, ec5);
                ec3 = ec5;
            }
        }
        if (!ec3) {
            post_row(cat + L"/" + sub, fmt_size((double)size),
                f.filename().wstring(), dest.wstring());
            ++moved;
        }
        else {
            post_row(L"не удалось: " + ec_to_w(ec3),
                fmt_size((double)size), f.filename().wstring(), f.wstring());
            ++skipped;
        }
    }
    if (g_cancel) { post_done(L"Остановлено."); return; }
    post_done(L"Разложено: " + std::to_wstring(moved) +
        L", дубликатов: " + std::to_wstring(dups) +
        L", пропущено: " + std::to_wstring(skipped));
}

// ---------- 6. Поиск по маске ----------
static bool wildcard_match(const wchar_t* pat, const wchar_t* str) {
    while (*pat) {
        if (*pat == L'*') {
            ++pat;
            if (!*pat) return true;
            while (*str) {
                if (wildcard_match(pat, str)) return true;
                ++str;
            }
            return false;
        }
        else if (*pat == L'?') {
            if (!*str) return false;
            ++pat; ++str;
        }
        else {
            if (towlower(*pat) != towlower(*str)) return false;
            ++pat; ++str;
        }
    }
    return *str == 0;
}
// приводит ввод к маске: "jpg" -> "*.jpg", ".png" -> "*.png", "doc*" -> "doc*"
static wstring normalize_mask(wstring s) {
    s = trim_w(s);
    if (s.empty()) return s;
    bool has_wild = (s.find(L'*') != wstring::npos) ||
        (s.find(L'?') != wstring::npos);
    if (has_wild) return s;
    if (s[0] == L'.') return L"*" + s;
    if (s.find(L'.') == wstring::npos) return L"*." + s;
    return s;
}
static void op_find(const Op& op) {
    wstring mask = normalize_mask(op.mask);
    post_log(L"Ищу по маске «" + mask + L"»: " + op.folder);
    long found = 0, scanned = 0;
    auto t0 = steady_clock::now(), last = t0;
    std::error_code ec, ec2;
    fs::recursive_directory_iterator it(
        fs::path(op.folder), fs::directory_options::skip_permission_denied, ec), end;
    if (ec) { post_done(L"Нет доступа к папке."); return; }
    while (it != end) {
        if (g_cancel) break;
        try {
            const fs::path& p = it->path();
            if (it->is_directory(ec2)) {
                ec2.clear();
                if (SKIP_DIRS.count(lower_w(p.filename().wstring())))
                    it.disable_recursion_pending();
            }
            else if (it->is_regular_file(ec2)) {
                ec2.clear();
                ++scanned;
                wstring name = p.filename().wstring();
                if (wildcard_match(mask.c_str(), name.c_str())) {
                    uintmax_t sz = it->file_size(ec2);
                    if (ec2) { ec2.clear(); sz = 0; }
                    post_row(L"найдено", fmt_size((double)sz),
                        rel_str(p, fs::path(op.folder)), p.wstring());
                    ++found;
                }
                auto nw = steady_clock::now();
                if (nw - last >= std::chrono::milliseconds(500)) {
                    post_log(L"Просмотрено: " + std::to_wstring(scanned) +
                        L" | найдено: " + std::to_wstring(found));
                    last = nw;
                }
            }
            else ec2.clear();
        }
        catch (...) {}
        it.increment(ec2);
        if (ec2) break;
    }
    if (g_cancel) { post_done(L"Остановлено."); return; }
    double el = std::chrono::duration<double>(steady_clock::now() - t0).count();
    post_done(L"За " + std::to_wstring((int)el) + L" сек: просмотрено " +
        std::to_wstring(scanned) + L", найдено " + std::to_wstring(found));
}

// ---------- 7. Структура в файл ----------
static void op_structure(const Op& op) {
    post_log(L"Сохраняю структуру: " + op.folder);
    fs::path out_path = fs::path(g_exe_dir) / L"structure.txt";
    std::ofstream out(out_path, std::ios::binary | std::ios::trunc);
    if (!out) { post_done(L"Не удалось создать structure.txt"); return; }
    out << "\xEF\xBB\xBF";
    out << "Структура: " << w2utf8(op.folder) << "\n";
    out << std::string(80, '-') << "\n";
    long files = 0, dirs = 0;
    std::error_code ec, ec2;
    fs::recursive_directory_iterator it(
        fs::path(op.folder), fs::directory_options::skip_permission_denied, ec), end;
    if (ec) { post_done(L"Нет доступа к папке."); return; }
    while (it != end) {
        if (g_cancel) break;
        try {
            const fs::path& p = it->path();
            if (it->is_directory(ec2)) {
                ec2.clear();
                ++dirs;
                if (SKIP_DIRS.count(lower_w(p.filename().wstring())))
                    it.disable_recursion_pending();
                out << "[DIR]  " << w2utf8(p.wstring()) << "\n";
            }
            else if (it->is_regular_file(ec2)) {
                ec2.clear();
                ++files;
                uintmax_t sz = it->file_size(ec2);
                if (ec2) { ec2.clear(); sz = 0; }
                out << w2utf8(fmt_size((double)sz)) << "  "
                    << w2utf8(p.wstring()) << "\n";
            }
            else ec2.clear();
        }
        catch (...) {}
        it.increment(ec2);
        if (ec2) break;
    }
    out.close();
    post_done(L"Структура сохранена: structure.txt (папок: " +
        std::to_wstring(dirs) + L", файлов: " + std::to_wstring(files) + L")");
}

// ---------- 8. Диски ----------
static void op_drives(const Op&) {
    post_log(L"Смотрю диски...");
    wchar_t drives[512] = {};
    DWORD n = GetLogicalDriveStringsW(511, drives);
    if (!n) { post_done(L"Не удалось получить список дисков."); return; }
    for (wchar_t* p = drives; *p; p += wcslen(p) + 1) {
        wstring root = p;
        UINT type = GetDriveTypeW(root.c_str());
        if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE &&
            type != DRIVE_REMOTE && type != DRIVE_RAMDISK) continue;
        ULARGE_INTEGER freeAvail{}, total{}, totalFree{};
        if (!GetDiskFreeSpaceExW(root.c_str(), &freeAvail, &total, &totalFree))
            continue;
        uintmax_t used = total.QuadPart - totalFree.QuadPart;
        const wchar_t* tname = L"";
        switch (type) {
        case DRIVE_FIXED: tname = L"жёсткий"; break;
        case DRIVE_REMOVABLE: tname = L"съёмный"; break;
        case DRIVE_REMOTE: tname = L"сетевой"; break;
        case DRIVE_RAMDISK: tname = L"RAM"; break;
        }
        wstring info = fmt_size((double)total.QuadPart) + L" всего, " +
            fmt_size((double)used) + L" занято, " +
            fmt_size((double)freeAvail.QuadPart) + L" свободно";
        post_row(wstring(tname), info, root);
    }
    post_done(L"Список дисков готов.");
}

// ---------- 9. Java-процессы ----------
struct ProcInfo { DWORD pid = 0; wstring name; uintmax_t mem = 0; };
static std::vector<ProcInfo> list_java_processes() {
    std::vector<ProcInfo> out;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W pe;
    memset(&pe, 0, sizeof pe);
    pe.dwSize = sizeof pe;
    if (Process32FirstW(snap, &pe)) {
        do {
            wstring nm = lower_w(pe.szExeFile);
            if (nm == L"java.exe" || nm == L"javaw.exe") {
                ProcInfo pi;
                pi.pid = pe.th32ProcessID;
                pi.name = pe.szExeFile;
                HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pi.pid);
                if (h) {
                    PROCESS_MEMORY_COUNTERS pmc;
                    memset(&pmc, 0, sizeof pmc);
                    pmc.cb = sizeof pmc;
                    if (GetProcessMemoryInfo(h, &pmc, sizeof pmc))
                        pi.mem = pmc.WorkingSetSize;
                    CloseHandle(h);
                }
                out.push_back(pi);
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return out;
}
static void op_java(const Op&) {
    post_log(L"Ищу Java-процессы...");
    auto v = list_java_processes();
    if (v.empty()) { post_done(L"Java-процессов не найдено."); return; }
    for (auto& pi : v)
        post_row(L"PID " + std::to_wstring(pi.pid),
            fmt_size((double)pi.mem), pi.name);
    post_done(L"Найдено Java-процессов: " + std::to_wstring(v.size()) +
        L". Выдели строку и нажми «Убить Java».");
}

// ---------- поток ----------
static void worker_main(Op op) {
    switch (op.kind) {
    case 1: op_detector(op); break;
    case 2: op_big(op);      break;
    case 3: op_empty(op);    break;
    case 4: op_unsort(op);   break;
    case 5: op_sort(op);     break;
    case 6: op_find(op);     break;
    case 7: op_structure(op); break;
    case 8: op_drives(op);   break;
    case 9: op_java(op);     break;
    }
    post_done(L"");
}
static void set_buttons(bool on) {
    for (int id = IDC_BTN_DETECT; id <= IDC_BTN_SORT; ++id)
        EnableWindow(GetDlgItem(g_hwnd, id), on ? TRUE : FALSE);
    EnableWindow(g_btnFind, on ? TRUE : FALSE);
    EnableWindow(g_btnStruct, on ? TRUE : FALSE);
    EnableWindow(g_btnDrives, on ? TRUE : FALSE);
    EnableWindow(g_btnJava, on ? TRUE : FALSE);
    EnableWindow(g_btnKillJava, on ? TRUE : FALSE);
    EnableWindow(g_btnMasks, on ? TRUE : FALSE);
    EnableWindow(g_btnStop, on ? FALSE : TRUE);
}
static void start_op(int kind) {
    if (g_running) {
        MessageBoxW(g_hwnd, L"Идёт операция — нажми «Стоп» или подожди завершения.",
            L"Занято", MB_OK | MB_ICONINFORMATION);
        return;
    }
    wchar_t buf[1024];
    GetWindowTextW(g_edFolder, buf, 1024);
    wstring folder = trim_w(buf);
    if (folder.empty()) folder = DEFAULT_FOLDER;
    Op op;
    op.kind = kind;
    op.folder = folder;
    if (kind == 1) {
        wchar_t b2[64];
        GetWindowTextW(g_edDays, b2, 64);
        op.days = _wtoi(b2);
        if (op.days <= 0) op.days = 365;
        op.archive = SendMessageW(g_chkArchive, BM_GETCHECK, 0, 0) == BST_CHECKED;
        GetWindowTextW(g_edArchive, buf, 1024);
        op.archivePath = trim_w(buf);
        if (op.archive && op.archivePath.empty()) {
            MessageBoxW(g_hwnd, L"Указан архив — задай путь архива или сними галочку.",
                L"Нужен путь", MB_OK | MB_ICONWARNING);
            return;
        }
    }
    if (kind == 2) {
        wchar_t b[64];
        GetWindowTextW(g_edBigMb, b, 64);
        int mb = _wtoi(b);
        if (mb <= 0) mb = DEFAULT_BIG_MB;
        op.bigMinBytes = (uintmax_t)mb * 1024 * 1024;
    }
    if (kind == 6) {
        wchar_t b[256];
        GetWindowTextW(g_cbMask, b, 256);
        op.mask = normalize_mask(b);
        if (op.mask.empty()) {
            MessageBoxW(g_hwnd, L"Выбери или введи маску, например: jpg",
                L"Поиск", MB_OK | MB_ICONINFORMATION);
            return;
        }
    }
    if (kind != 8 && kind != 9) {
        if (!fs::is_directory(fs::path(folder))) {
            MessageBoxW(g_hwnd, (L"Такой папки нет:\n" + folder).c_str(),
                L"Ошибка", MB_OK | MB_ICONERROR);
            return;
        }
    }
    {
        std::ofstream out(fs::path(g_exe_dir) / SETTINGS_NAME,
            std::ios::binary | std::ios::trunc);
        if (out) out << w2utf8(folder);
    }
    g_cancel = false;
    g_running = true;
    set_buttons(false);
    SetWindowTextW(g_btnStop, L"Стоп");
    EnableWindow(g_btnStop, TRUE);
    post_clear();
    g_thread = std::thread(worker_main, op);
}

static wstring pick_folder(HWND parent) {
    wstring result;
    IFileDialog* fd = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
        IID_IFileDialog, (void**)&fd);
    if (SUCCEEDED(hr)) {
        DWORD opts = 0;
        fd->GetOptions(&opts);
        fd->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        fd->SetTitle(L"Выбери папку");
        if (SUCCEEDED(fd->Show(parent))) {
            IShellItem* si = nullptr;
            if (SUCCEEDED(fd->GetResult(&si))) {
                PWSTR pw = nullptr;
                if (SUCCEEDED(si->GetDisplayName(SIGDN_FILESYSPATH, &pw))) {
                    result = pw;
                    CoTaskMemFree(pw);
                }
                si->Release();
            }
        }
        fd->Release();
    }
    return result;
}
static void load_last_folder() {
    std::ifstream in(fs::path(g_exe_dir) / SETTINGS_NAME, std::ios::binary);
    if (!in) return;
    std::string s;
    std::getline(in, s);
    wstring last = trim_w(utf8_2w(s));
    if (!last.empty()) SetWindowTextW(g_edFolder, last.c_str());
}

// === CLICK-NAV ===
static void reveal_in_explorer(const wstring& path) {
    if (path.empty()) return;
    std::error_code ec;
    if (!fs::exists(fs::path(path), ec)) return;
    PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(path.c_str());
    if (!pidl) return;
    SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
    ILFree(pidl);
}

// === ПРАВИЛА === окно «Правила»
static HWND g_rules_hwnd = nullptr, g_rules_list = nullptr;
static void rules_refresh() {
    ListView_DeleteAllItems(g_rules_list);
    for (size_t i = 0; i < g_custom_rules.size(); ++i) {
        LVITEMW it;
        memset(&it, 0, sizeof it);
        it.mask = LVIF_TEXT; it.iItem = (int)i;
        it.pszText = (LPWSTR)g_custom_rules[i].first.c_str();
        ListView_InsertItem(g_rules_list, &it);
        ListView_SetItemText(g_rules_list, (int)i, 1,
            (LPWSTR)g_custom_rules[i].second.c_str());
    }
}
static void fill_builtin_list(HWND list) {
    int row = 0;
    for (auto& item : EXT_MAP) {
        wstring exts;
        for (size_t i = 0; i < item.second.size(); ++i) {
            if (i) exts += L", ";
            exts += item.second[i];
        }
        LVITEMW it;
        memset(&it, 0, sizeof it);
        it.mask = LVIF_TEXT; it.iItem = row;
        it.pszText = (LPWSTR)item.first.c_str();
        ListView_InsertItem(list, &it);
        ListView_SetItemText(list, row, 1, (LPWSTR)exts.c_str());
        ++row;
    }
}
static LRESULT CALLBACK rules_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_rules_hwnd = hwnd;
        HFONT f = (HFONT)SendMessageW(g_hwnd, WM_GETFONT, 0, 0);
        HWND l1 = CreateWindowExW(0, L"STATIC", L"Встроенные правила (справочно):",
            WS_CHILD | WS_VISIBLE, 10, 10, 340, 18, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(l1, WM_SETFONT, (WPARAM)f, TRUE);
        HWND builtin = CreateWindowExW(0, WC_LISTVIEWW, L"",
            WS_CHILD | WS_VISIBLE | WS_BORDER | LVS_REPORT | LVS_NOSORTHEADER,
            10, 32, 340, 180, hwnd, (HMENU)(INT_PTR)110, nullptr, nullptr);
        ListView_SetExtendedListViewStyle(builtin, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
        LVCOLUMNW col;
        memset(&col, 0, sizeof col);
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = (LPWSTR)L"Категория"; col.cx = 110; ListView_InsertColumn(builtin, 0, &col);
        col.pszText = (LPWSTR)L"Форматы";   col.cx = 200; ListView_InsertColumn(builtin, 1, &col);
        fill_builtin_list(builtin);
        HWND l2 = CreateWindowExW(0, L"STATIC", L"Мои правила (перекрывают встроенные):",
            WS_CHILD | WS_VISIBLE, 10, 224, 340, 18, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(l2, WM_SETFONT, (WPARAM)f, TRUE);
        g_rules_list = CreateWindowExW(0, WC_LISTVIEWW, L"",
            WS_CHILD | WS_VISIBLE | WS_BORDER | LVS_REPORT |
            LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
            10, 246, 340, 170, hwnd, (HMENU)(INT_PTR)100, nullptr, nullptr);
        ListView_SetExtendedListViewStyle(g_rules_list, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
        memset(&col, 0, sizeof col);
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = (LPWSTR)L"Формат"; col.cx = 110; ListView_InsertColumn(g_rules_list, 0, &col);
        col.pszText = (LPWSTR)L"Папка";  col.cx = 200; ListView_InsertColumn(g_rules_list, 1, &col);
        rules_refresh();
        HWND l3 = CreateWindowExW(0, L"STATIC", L"Формат файла:",
            WS_CHILD | WS_VISIBLE, 370, 32, 150, 18, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(l3, WM_SETFONT, (WPARAM)f, TRUE);
        HWND ed_ext = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL,
            370, 54, 160, 24, hwnd, (HMENU)(INT_PTR)111, nullptr, nullptr);
        SendMessageW(ed_ext, WM_SETFONT, (WPARAM)f, TRUE);
        HWND l4 = CreateWindowExW(0, L"STATIC", L"Папка категории:",
            WS_CHILD | WS_VISIBLE, 370, 88, 160, 18, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(l4, WM_SETFONT, (WPARAM)f, TRUE);
        HWND ed_cat = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL,
            370, 110, 160, 24, hwnd, (HMENU)(INT_PTR)112, nullptr, nullptr);
        SendMessageW(ed_cat, WM_SETFONT, (WPARAM)f, TRUE);
        HWND b_add = CreateWindowExW(0, L"BUTTON", L"Добавить правило",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP, 370, 150, 160, 28,
            hwnd, (HMENU)(INT_PTR)101, nullptr, nullptr);
        SendMessageW(b_add, WM_SETFONT, (WPARAM)f, TRUE);
        HWND b_del = CreateWindowExW(0, L"BUTTON", L"Удалить выбранное",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP, 370, 186, 160, 28,
            hwnd, (HMENU)(INT_PTR)102, nullptr, nullptr);
        SendMessageW(b_del, WM_SETFONT, (WPARAM)f, TRUE);
        HWND b_close = CreateWindowExW(0, L"BUTTON", L"Готово",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP, 370, 240, 160, 28,
            hwnd, (HMENU)(INT_PTR)103, nullptr, nullptr);
        SendMessageW(b_close, WM_SETFONT, (WPARAM)f, TRUE);
        HWND note = CreateWindowExW(0, L"STATIC",
            L"Точку перед форматом набирать не нужно —\n"
            L"она добавится сама (например, «png»).\n\n"
            L"Если формат уже есть во встроенных,\n"
            L"сработает моё правило — оно сильнее.\n"
            L"Удалишь правило из списка — вернётся\n"
            L"встроенная сортировка.",
            WS_CHILD | WS_VISIBLE, 370, 290, 320, 110, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(note, WM_SETFONT, (WPARAM)f, TRUE);
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == 101) {
            wchar_t buf[256];
            GetWindowTextW(GetDlgItem(hwnd, 111), buf, 256);
            wstring ext = trim_w(buf);
            GetWindowTextW(GetDlgItem(hwnd, 112), buf, 256);
            wstring cat = trim_w(buf);
            if (ext.empty() || cat.empty()) {
                MessageBoxW(hwnd, L"Заполни оба поля: формат и папку.",
                    L"Правила", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            if (ext[0] != L'.') ext = L"." + ext;
            ext = lower_w(ext);
            if (lower_w(cat) == L"дубликаты") {
                MessageBoxW(hwnd, L"«Дубликаты» — служебная папка, для правил она не подходит.",
                    L"Правила", MB_OK | MB_ICONWARNING);
                return 0;
            }
            bool replaced = false;
            for (auto& r : g_custom_rules)
                if (r.first == ext) { r.second = cat; replaced = true; break; }
            if (!replaced) g_custom_rules.push_back({ ext, cat });
            save_rules();
            rules_refresh();
        }
        else if (id == 102) {
            int sel = ListView_GetNextItem(g_rules_list, -1, LVNI_SELECTED);
            if (sel < 0 || sel >= (int)g_custom_rules.size()) return 0;
            g_custom_rules.erase(g_custom_rules.begin() + sel);
            save_rules();
            rules_refresh();
        }
        else if (id == 103) DestroyWindow(hwnd);
        return 0;
    }
    case WM_DESTROY:
        g_rules_hwnd = nullptr;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
static void open_rules_window(HWND parent) {
    if (g_rules_hwnd) { SetForegroundWindow(g_rules_hwnd); return; }
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = rules_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"CleanerSoftRules";
    RegisterClassExW(&wc);
    CreateWindowExW(0, wc.lpszClassName, L"Правила сортировки",
        WS_OVERLAPPEDWINDOW & ~WS_MAXIMIZEBOX & ~WS_THICKFRAME,
        CW_USEDEFAULT, CW_USEDEFAULT, 720, 470,
        parent, nullptr, wc.hInstance, nullptr);
    ShowWindow(g_rules_hwnd, SW_SHOW);
    UpdateWindow(g_rules_hwnd);
}

// === NEW === окно «Мои расширения»
static HWND g_masks_hwnd = nullptr, g_masks_list = nullptr;
static void masks_refresh() {
    ListView_DeleteAllItems(g_masks_list);
    for (size_t i = 0; i < g_my_masks.size(); ++i) {
        LVITEMW it;
        memset(&it, 0, sizeof it);
        it.mask = LVIF_TEXT; it.iItem = (int)i;
        it.pszText = (LPWSTR)g_my_masks[i].c_str();
        ListView_InsertItem(g_masks_list, &it);
    }
}
static void rebuild_mask_combo() {
    if (!g_cbMask) return;
    wchar_t cur[256] = {};
    GetWindowTextW(g_cbMask, cur, 256);
    SendMessageW(g_cbMask, CB_RESETCONTENT, 0, 0);
    auto v = all_masks();
    for (auto& m : v)
        SendMessageW(g_cbMask, CB_ADDSTRING, 0, (LPARAM)m.c_str());
    if (cur[0]) SetWindowTextW(g_cbMask, cur);
    else SendMessageW(g_cbMask, CB_SETCURSEL, 0, 0);
}
static LRESULT CALLBACK masks_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_masks_hwnd = hwnd;
        HFONT f = (HFONT)SendMessageW(g_hwnd, WM_GETFONT, 0, 0);
        HWND note = CreateWindowExW(0, L"STATIC",
            L"Здесь ты добавляешь свои расширения в выпадающий список\n"
            L"«Найти по маске» на главном окне.\n\n"
            L"Правила ввода:\n"
            L"  •  пиши без точки и без звёздочек:  jpg, png, mp4, docx\n"
            L"  •  «jpg» превратится в «*.jpg», «.png» — в «*.png»\n"
            L"  •  можно вводить готовую маску:  doc*, *2024*, file?.txt\n\n"
            L"Список хранится в my_masks.txt рядом с exe\n"
            L"и подхватывается при каждом запуске.",
            WS_CHILD | WS_VISIBLE, 10, 10, 420, 150, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(note, WM_SETFONT, (WPARAM)f, TRUE);

        g_masks_list = CreateWindowExW(0, WC_LISTVIEWW, L"",
            WS_CHILD | WS_VISIBLE | WS_BORDER | LVS_REPORT |
            LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
            10, 170, 260, 200, hwnd, (HMENU)(INT_PTR)200, nullptr, nullptr);
        ListView_SetExtendedListViewStyle(g_masks_list, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
        LVCOLUMNW col;
        memset(&col, 0, sizeof col);
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = (LPWSTR)L"Моё расширение / маска"; col.cx = 240;
        ListView_InsertColumn(g_masks_list, 0, &col);
        masks_refresh();

        HWND lbl = CreateWindowExW(0, L"STATIC", L"Новое расширение или маска:",
            WS_CHILD | WS_VISIBLE, 280, 170, 250, 18, hwnd, nullptr, nullptr, nullptr);
        SendMessageW(lbl, WM_SETFONT, (WPARAM)f, TRUE);
        HWND ed = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL,
            280, 192, 250, 24, hwnd, (HMENU)(INT_PTR)201, nullptr, nullptr);
        SendMessageW(ed, WM_SETFONT, (WPARAM)f, TRUE);

        HWND b_add = CreateWindowExW(0, L"BUTTON", L"Добавить",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP, 280, 226, 120, 28,
            hwnd, (HMENU)(INT_PTR)202, nullptr, nullptr);
        SendMessageW(b_add, WM_SETFONT, (WPARAM)f, TRUE);
        HWND b_del = CreateWindowExW(0, L"BUTTON", L"Удалить выбранное",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP, 410, 226, 120, 28,
            hwnd, (HMENU)(INT_PTR)203, nullptr, nullptr);
        SendMessageW(b_del, WM_SETFONT, (WPARAM)f, TRUE);
        HWND b_close = CreateWindowExW(0, L"BUTTON", L"Готово",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP, 280, 320, 250, 30,
            hwnd, (HMENU)(INT_PTR)204, nullptr, nullptr);
        SendMessageW(b_close, WM_SETFONT, (WPARAM)f, TRUE);
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == 202) {
            wchar_t buf[256];
            GetWindowTextW(GetDlgItem(hwnd, 201), buf, 256);
            wstring m = trim_w(buf);
            if (m.empty()) {
                MessageBoxW(hwnd, L"Введи расширение, например: jpg",
                    L"Мои расширения", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            if (lower_w(m) == L"*") {
                MessageBoxW(hwnd, L"«*» уже есть в списке по умолчанию.",
                    L"Мои расширения", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            for (auto& x : g_my_masks)
                if (lower_w(x) == lower_w(m)) {
                    MessageBoxW(hwnd, L"Такое расширение уже есть в списке.",
                        L"Мои расширения", MB_OK | MB_ICONINFORMATION);
                    return 0;
                }
            g_my_masks.push_back(m);
            save_masks();
            masks_refresh();
            rebuild_mask_combo();
            SetWindowTextW(GetDlgItem(hwnd, 201), L"");
        }
        else if (id == 203) {
            int sel = ListView_GetNextItem(g_masks_list, -1, LVNI_SELECTED);
            if (sel < 0 || sel >= (int)g_my_masks.size()) return 0;
            g_my_masks.erase(g_my_masks.begin() + sel);
            save_masks();
            masks_refresh();
            rebuild_mask_combo();
        }
        else if (id == 204) DestroyWindow(hwnd);
        return 0;
    }
    case WM_DESTROY:
        g_masks_hwnd = nullptr;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
static void open_masks_window(HWND parent) {
    if (g_masks_hwnd) { SetForegroundWindow(g_masks_hwnd); return; }
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = masks_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"CleanerSoftMasks";
    RegisterClassExW(&wc);
    CreateWindowExW(0, wc.lpszClassName, L"Мои расширения",
        WS_OVERLAPPEDWINDOW & ~WS_MAXIMIZEBOX & ~WS_THICKFRAME,
        CW_USEDEFAULT, CW_USEDEFAULT, 570, 420,
        parent, nullptr, wc.hInstance, nullptr);
    ShowWindow(g_masks_hwnd, SW_SHOW);
    UpdateWindow(g_masks_hwnd);
}

// ---------- интерфейс ----------
static void layout_controls(int w, int h) {
    MoveWindow(GetDlgItem(g_hwnd, IDC_ED_FOLDER), 70, 14, w - 70 - 12 - 90 - 6, 24, TRUE);
    MoveWindow(GetDlgItem(g_hwnd, IDC_BTN_BROWSE), w - 96, 12, 84, 26, TRUE);
    MoveWindow(GetDlgItem(g_hwnd, IDC_ED_DAYS), 126, 44, 60, 24, TRUE);
    MoveWindow(GetDlgItem(g_hwnd, IDC_CHK_ARCHIVE), 200, 46, 170, 20, TRUE);
    MoveWindow(GetDlgItem(g_hwnd, IDC_ED_ARCHIVE), 375, 44, w - 375 - 12 - 90 - 6, 24, TRUE);
    MoveWindow(GetDlgItem(g_hwnd, IDC_BTN_BROWSE2), w - 96, 42, 84, 26, TRUE);

    MoveWindow(GetDlgItem(g_hwnd, IDC_BTN_DETECT), 12, 78, 150, 30, TRUE);
    MoveWindow(GetDlgItem(g_hwnd, IDC_BTN_BIG), 166, 78, 130, 30, TRUE);
    MoveWindow(GetDlgItem(g_hwnd, IDC_BTN_EMPTY), 300, 78, 118, 30, TRUE);
    MoveWindow(GetDlgItem(g_hwnd, IDC_BTN_UNSORT), 422, 78, 128, 30, TRUE);
    MoveWindow(GetDlgItem(g_hwnd, IDC_BTN_SORT), 554, 78, 128, 30, TRUE);
    MoveWindow(GetDlgItem(g_hwnd, IDC_BTN_RULES), 686, 78, 96, 30, TRUE);
    MoveWindow(g_btnStop, 786, 78, 88, 30, TRUE);

    MoveWindow(g_btnFind, 12, 112, 120, 28, TRUE);
    MoveWindow(g_cbMask, 136, 114, 190, 120, TRUE);   // комбо — высота списка при раскрытии
    MoveWindow(g_btnMasks, 332, 112, 44, 28, TRUE);
    MoveWindow(g_btnStruct, 380, 112, 130, 28, TRUE);
    MoveWindow(g_btnDrives, 514, 112, 100, 28, TRUE);
    MoveWindow(g_btnJava, 618, 112, 130, 28, TRUE);
    MoveWindow(g_btnKillJava, 752, 112, 130, 28, TRUE);
    MoveWindow(g_edBigMb, 886, 114, 70, 24, TRUE);

    SendMessageW(g_status, WM_SIZE, 0, 0);
    RECT rs; GetWindowRect(g_status, &rs);
    int sbh = rs.bottom - rs.top;
    MoveWindow(g_list, 12, 148, w - 24, h - 148 - sbh - 8, TRUE);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_hwnd = hwnd;
        HMENU menu = CreateMenu();
        HMENU act = CreatePopupMenu();
        AppendMenuW(act, MF_STRING, IDC_BTN_DETECT, L"Детектор заброшенных файлов");
        AppendMenuW(act, MF_STRING, IDC_BTN_BIG, L"Большие файлы (отчёт)");
        AppendMenuW(act, MF_STRING, IDC_BTN_EMPTY, L"Чистка пустых папок");
        AppendMenuW(act, MF_STRING, IDC_BTN_UNSORT, L"Вернуть файлы обратно");
        AppendMenuW(act, MF_STRING, IDC_BTN_SORT, L"Рассортировать по категориям");
        AppendMenuW(act, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(act, MF_STRING, IDC_BTN_FIND, L"Найти по маске");
        AppendMenuW(act, MF_STRING, IDC_BTN_MASKS, L"Мои расширения...");
        AppendMenuW(act, MF_STRING, IDC_BTN_STRUCT, L"Структура в файл");
        AppendMenuW(act, MF_STRING, IDC_BTN_DRIVES, L"Диски");
        AppendMenuW(act, MF_STRING, IDC_BTN_JAVA, L"Java-процессы");
        AppendMenuW(act, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(act, MF_STRING, IDM_RULES, L"Правила форматов...");
        AppendMenuW(act, MF_STRING, IDM_EXIT, L"Выход");
        AppendMenuW(menu, MF_POPUP, (UINT_PTR)act, L"Действия");
        HMENU help = CreatePopupMenu();
        AppendMenuW(help, MF_STRING, IDM_ABOUT, L"О программе...");
        AppendMenuW(menu, MF_POPUP, (UINT_PTR)help, L"Справка");
        SetMenu(hwnd, menu);

        NONCLIENTMETRICSW ncm;
        memset(&ncm, 0, sizeof ncm);
        ncm.cbSize = sizeof(ncm);
        SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
        g_font = CreateFontIndirectW(&ncm.lfMessageFont);

        g_edFolder = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL,
            70, 14, 500, 24, hwnd, (HMENU)(INT_PTR)IDC_ED_FOLDER, nullptr, nullptr);
        HWND lbl = CreateWindowExW(0, L"STATIC", L"Папка:",
            WS_CHILD | WS_VISIBLE, 12, 17, 52, 18, hwnd, nullptr, nullptr, nullptr);
        g_edDays = CreateWindowExW(0, L"EDIT", L"365",
            WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL,
            126, 44, 60, 24, hwnd, (HMENU)(INT_PTR)IDC_ED_DAYS, nullptr, nullptr);
        HWND lbl2 = CreateWindowExW(0, L"STATIC", L"Дней без доступа:",
            WS_CHILD | WS_VISIBLE, 12, 47, 110, 18, hwnd, nullptr, nullptr, nullptr);
        g_chkArchive = CreateWindowExW(0, L"BUTTON", L"Переместить в архив",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
            200, 46, 170, 20, hwnd, (HMENU)(INT_PTR)IDC_CHK_ARCHIVE, nullptr, nullptr);
        g_edArchive = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL,
            375, 44, 300, 24, hwnd, (HMENU)(INT_PTR)IDC_ED_ARCHIVE, nullptr, nullptr);
        HWND br1 = CreateWindowExW(0, L"BUTTON", L"Обзор...",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 12, 84, 26,
            hwnd, (HMENU)(INT_PTR)IDC_BTN_BROWSE, nullptr, nullptr);
        HWND br2 = CreateWindowExW(0, L"BUTTON", L"Обзор...",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 42, 84, 26,
            hwnd, (HMENU)(INT_PTR)IDC_BTN_BROWSE2, nullptr, nullptr);

        HWND b1 = CreateWindowExW(0, L"BUTTON", L"Детектор заброшенных",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP, 12, 78, 150, 30,
            hwnd, (HMENU)(INT_PTR)IDC_BTN_DETECT, nullptr, nullptr);
        HWND b2 = CreateWindowExW(0, L"BUTTON", L"Большие файлы",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP, 166, 78, 130, 30,
            hwnd, (HMENU)(INT_PTR)IDC_BTN_BIG, nullptr, nullptr);
        HWND b3 = CreateWindowExW(0, L"BUTTON", L"Пустые папки",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP, 300, 78, 118, 30,
            hwnd, (HMENU)(INT_PTR)IDC_BTN_EMPTY, nullptr, nullptr);
        HWND b4 = CreateWindowExW(0, L"BUTTON", L"Вернуть обратно",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP, 422, 78, 128, 30,
            hwnd, (HMENU)(INT_PTR)IDC_BTN_UNSORT, nullptr, nullptr);
        HWND b5 = CreateWindowExW(0, L"BUTTON", L"Рассортировать",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP, 554, 78, 128, 30,
            hwnd, (HMENU)(INT_PTR)IDC_BTN_SORT, nullptr, nullptr);
        HWND b6 = CreateWindowExW(0, L"BUTTON", L"Правила",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP, 686, 78, 96, 30,
            hwnd, (HMENU)(INT_PTR)IDC_BTN_RULES, nullptr, nullptr);
        g_btnStop = CreateWindowExW(0, L"BUTTON", L"Стоп",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP, 786, 78, 88, 30,
            hwnd, (HMENU)(INT_PTR)IDC_BTN_STOP, nullptr, nullptr);
        EnableWindow(g_btnStop, FALSE);

        g_btnFind = CreateWindowExW(0, L"BUTTON", L"Найти по маске",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP, 12, 112, 120, 28,
            hwnd, (HMENU)(INT_PTR)IDC_BTN_FIND, nullptr, nullptr);
        // === NEW === выпадающий список масок (editable + dropdown)
        g_cbMask = CreateWindowExW(0, L"COMBOBOX", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL |
            CBS_DROPDOWN | CBS_AUTOHSCROLL,
            136, 114, 190, 120, hwnd, (HMENU)(INT_PTR)IDC_CB_MASK, nullptr, nullptr);
        SendMessageW(g_cbMask, CB_SETDROPPEDWIDTH, 190, 0);
        g_btnMasks = CreateWindowExW(0, L"BUTTON", L"…",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP, 332, 112, 44, 28,
            hwnd, (HMENU)(INT_PTR)IDC_BTN_MASKS, nullptr, nullptr);
        g_btnStruct = CreateWindowExW(0, L"BUTTON", L"Структура в файл",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP, 380, 112, 130, 28,
            hwnd, (HMENU)(INT_PTR)IDC_BTN_STRUCT, nullptr, nullptr);
        g_btnDrives = CreateWindowExW(0, L"BUTTON", L"Диски",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP, 514, 112, 100, 28,
            hwnd, (HMENU)(INT_PTR)IDC_BTN_DRIVES, nullptr, nullptr);
        g_btnJava = CreateWindowExW(0, L"BUTTON", L"Java-процессы",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP, 618, 112, 130, 28,
            hwnd, (HMENU)(INT_PTR)IDC_BTN_JAVA, nullptr, nullptr);
        g_btnKillJava = CreateWindowExW(0, L"BUTTON", L"Убить Java",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP, 752, 112, 130, 28,
            hwnd, (HMENU)(INT_PTR)IDC_BTN_KILLJAVA, nullptr, nullptr);
        g_edBigMb = CreateWindowExW(0, L"EDIT", L"1024",
            WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL | ES_NUMBER,
            886, 114, 70, 24, hwnd, (HMENU)(INT_PTR)IDC_ED_BIGMB, nullptr, nullptr);

        HWND ctl[] = { lbl, lbl2, g_edFolder, g_edDays, g_chkArchive, g_edArchive,
                       br1, br2, b1, b2, b3, b4, b5, b6, g_btnStop,
                       g_btnFind, g_cbMask, g_btnMasks, g_btnStruct, g_btnDrives,
                       g_btnJava, g_btnKillJava, g_edBigMb };
        for (int i = 0; i < (int)(sizeof(ctl) / sizeof(ctl[0])); ++i)
            SendMessageW(ctl[i], WM_SETFONT, (WPARAM)g_font, TRUE);

        rebuild_mask_combo();

        g_list = CreateWindowExW(0, WC_LISTVIEWW, L"",
            WS_CHILD | WS_VISIBLE | WS_BORDER | LVS_REPORT |
            LVS_SHOWSELALWAYS | LVS_NOSORTHEADER | LVS_OWNERDATA,
            12, 148, 760, 300, hwnd, (HMENU)(INT_PTR)3000, nullptr, nullptr);
        ListView_SetExtendedListViewStyle(g_list,
            LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_INFOTIP);
        LVCOLUMNW col;
        memset(&col, 0, sizeof col);
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = (LPWSTR)L"Инфо";   col.cx = 220; ListView_InsertColumn(g_list, 0, &col);
        col.pszText = (LPWSTR)L"Размер"; col.cx = 90;  ListView_InsertColumn(g_list, 1, &col);
        col.pszText = (LPWSTR)L"Путь";   col.cx = 420; ListView_InsertColumn(g_list, 2, &col);

        g_status = CreateWindowExW(0, STATUSCLASSNAMEW, L"Готово",
            WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd, (HMENU)(INT_PTR)3001, nullptr, nullptr);
        SendMessageW(g_status, WM_SETFONT, (WPARAM)g_font, TRUE);

        load_last_folder();
        RECT rc; GetClientRect(hwnd, &rc);
        layout_controls(rc.right, rc.bottom);
        return 0;
    }

    case WM_SIZE:
        layout_controls(LOWORD(lp), HIWORD(lp));
        return 0;

    case WM_GETMINMAXINFO: {
        MINMAXINFO* mmi = (MINMAXINFO*)lp;
        mmi->ptMinTrackSize.x = 980;
        mmi->ptMinTrackSize.y = 460;
        return 0;
    }

    case WM_NOTIFY: {
        NMHDR* nm = (NMHDR*)lp;
        if (nm->idFrom != 3000) break;
        if (nm->code == LVN_GETDISPINFO) {
            NMLVDISPINFOW* di = (NMLVDISPINFOW*)lp;
            if (!(di->item.mask & LVIF_TEXT)) return 0;
            EnterCriticalSection(&g_rows_cs);
            if (di->item.iItem >= 0 && di->item.iItem < (int)g_rows.size()) {
                const wstring* t = nullptr;
                switch (di->item.iSubItem) {
                case 0: t = &g_rows[di->item.iItem].c1; break;
                case 1: t = &g_rows[di->item.iItem].c2; break;
                case 2: t = &g_rows[di->item.iItem].c3; break;
                }
                if (t && di->item.pszText && di->item.cchTextMax > 0)
                    wcsncpy_s(di->item.pszText, di->item.cchTextMax,
                        t->c_str(), _TRUNCATE);
            }
            LeaveCriticalSection(&g_rows_cs);
            return 0;
        }
        if (nm->code == NM_DBLCLK) {
            NMITEMACTIVATE* ia = (NMITEMACTIVATE*)lp;
            if (ia->iItem >= 0) {
                wstring path;
                EnterCriticalSection(&g_rows_cs);
                if (ia->iItem < (int)g_rows.size()) path = g_rows[ia->iItem].path;
                LeaveCriticalSection(&g_rows_cs);
                reveal_in_explorer(path);
            }
            return 0;
        }
        break;
    }

    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == IDC_BTN_STOP) {
            if (g_running) g_cancel = true;
            else {
                EnterCriticalSection(&g_rows_cs);
                int total = (int)g_rows.size();
                g_shown_rows = total;
                LeaveCriticalSection(&g_rows_cs);
                ListView_SetItemCount(g_list, total);
                SetWindowTextW(g_btnStop, L"Всё показано");
                EnableWindow(g_btnStop, FALSE);
            }
            return 0;
        }
        if (id >= IDC_BTN_DETECT && id <= IDC_BTN_SORT)
            start_op(id - IDC_BTN_DETECT + 1);
        else if (id == IDC_BTN_FIND) start_op(6);
        else if (id == IDC_BTN_MASKS) open_masks_window(hwnd);
        else if (id == IDC_BTN_STRUCT) start_op(7);
        else if (id == IDC_BTN_DRIVES) start_op(8);
        else if (id == IDC_BTN_JAVA) start_op(9);
        else if (id == IDC_BTN_KILLJAVA) {
            int sel = ListView_GetNextItem(g_list, -1, LVNI_SELECTED);
            if (sel < 0) {
                MessageBoxW(hwnd, L"Выдели строку с Java-процессом в списке.",
                    L"Убить Java", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            wstring info, name;
            EnterCriticalSection(&g_rows_cs);
            if (sel < (int)g_rows.size()) {
                info = g_rows[sel].c1;
                name = g_rows[sel].c3;
            }
            LeaveCriticalSection(&g_rows_cs);
            DWORD pid = 0;
            size_t sp = info.find(L' ');
            if (sp != wstring::npos) pid = (DWORD)_wtoi(info.c_str() + sp + 1);
            if (!pid) {
                MessageBoxW(hwnd, L"Не удалось определить PID из строки.",
                    L"Убить Java", MB_OK | MB_ICONWARNING);
                return 0;
            }
            wstring q = L"Убить процесс " + name + L" (PID " + std::to_wstring(pid) + L")?";
            if (MessageBoxW(hwnd, q.c_str(), L"Подтверждение",
                MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return 0;
            HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
            if (!h) {
                MessageBoxW(hwnd, L"Не удалось открыть процесс (нет прав?).",
                    L"Убить Java", MB_OK | MB_ICONERROR);
                return 0;
            }
            BOOL ok = TerminateProcess(h, 1);
            CloseHandle(h);
            MessageBoxW(hwnd, ok ? L"Процесс завершён." : L"Не удалось завершить процесс.",
                L"Убить Java", MB_OK | (ok ? MB_ICONINFORMATION : MB_ICONERROR));
        }
        else if (id == IDC_BTN_BROWSE) {
            wstring f = pick_folder(hwnd);
            if (!f.empty()) SetWindowTextW(g_edFolder, f.c_str());
        }
        else if (id == IDC_BTN_BROWSE2) {
            wstring f = pick_folder(hwnd);
            if (!f.empty()) SetWindowTextW(g_edArchive, f.c_str());
        }
        else if (id == IDC_BTN_RULES) open_rules_window(hwnd);
        else if (id == IDM_RULES) open_rules_window(hwnd);
        else if (id == IDM_EXIT) DestroyWindow(hwnd);
        else if (id == IDM_ABOUT)
            MessageBoxW(hwnd,
                L"CleanerSoft — уборка файлов.\n\n"
                L"1. Детектор заброшенных файлов — что не открывалось N дней\n"
                L"2. Отчёт о файлах больше N МБ (порог справа внизу)\n"
                L"3. Чистка пустых папок\n"
                L"4. Вернуть файлы из категорий обратно\n"
                L"5. Рассортировать по категориям и месяцам\n"
                L"6. Найти по маске — выпадающий список + кнопка «…» для своих\n"
                L"7. Сохранить структуру папки в structure.txt\n"
                L"8. Список дисков и свободного места\n"
                L"9. Java-процессы и убийство выбранного\n\n"
                L"Двойной клик по строке — открыть папку с файлом.\n"
                L"Во время скана показаны первые 500 строк,\n"
                L"после завершения кнопка «Стоп» станет\n"
                L"«Показать все: N» — откроет весь список.\n\n"
                L"Кнопка «Стоп» прерывает операцию.",
                L"О программе", MB_OK | MB_ICONINFORMATION);
        return 0;
    }

    case WM_APP_CLEAR:
        EnterCriticalSection(&g_rows_cs);
        g_rows.clear();
        g_shown_rows = 0;
        LeaveCriticalSection(&g_rows_cs);
        ListView_SetItemCount(g_list, 0);
        SetWindowTextW(g_status, L"Работаю...");
        return 0;

    case WM_APP_LOG: {
        wstring* s = (wstring*)lp;
        SetWindowTextW(g_status, s->c_str());
        delete s;
        return 0;
    }

    case WM_APP_ROW: {
        Row* r = (Row*)lp;
        bool grew = false;
        EnterCriticalSection(&g_rows_cs);
        g_rows.push_back(*r);
        size_t total = g_rows.size();
        if (total <= PREVIEW_ROWS) {
            g_shown_rows = (int)total;
            grew = true;
        }
        LeaveCriticalSection(&g_rows_cs);
        delete r;
        if (grew)
            ListView_SetItemCountEx(g_list, g_shown_rows, LVSICF_NOINVALIDATEALL);
        return 0;
    }

    case WM_APP_DONE: {
        wstring* s = (wstring*)lp;
        if (g_thread.joinable()) g_thread.join();
        g_running = false;
        set_buttons(true);
        int hidden = 0;
        EnterCriticalSection(&g_rows_cs);
        hidden = (int)g_rows.size() - g_shown_rows;
        LeaveCriticalSection(&g_rows_cs);
        if (hidden > 0) {
            wchar_t bcap[128];
            swprintf(bcap, 128, L"Показать все: %d", hidden);
            SetWindowTextW(g_btnStop, bcap);
            EnableWindow(g_btnStop, TRUE);
        }
        if (!s->empty()) {
            SetWindowTextW(g_status, s->c_str());
            MessageBoxW(hwnd, s->c_str(), L"Готово", MB_OK | MB_ICONINFORMATION);
        }
        delete s;
        return 0;
    }

    case WM_DESTROY:
        g_cancel = true;
        if (g_thread.joinable()) g_thread.join();
        EnterCriticalSection(&g_rows_cs);
        g_rows.clear();
        g_shown_rows = 0;
        LeaveCriticalSection(&g_rows_cs);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nCmdShow) {
    InitializeCriticalSection(&g_rows_cs);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc;
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);
    g_exe_dir = exe_dir();
    load_rules();
    load_masks();   // === NEW ===

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_ICON1));
    wc.hIconSm = wc.hIcon;
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"CleanerSoftWnd";
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"CleanerSoft — уборка файлов",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1000, 600,
        nullptr, nullptr, hInst, nullptr);
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    CoUninitialize();
    DeleteCriticalSection(&g_rows_cs);
    return 0;
}