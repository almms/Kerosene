// Kerosene - the update check (0.11.0): is there a newer release than this one?
//
// Once a game start, a few seconds after Kerosene is ready, a background thread asks for the latest release's tag:
// git.kerosene.gg (our Forgejo) first, then GitHub's API, then GitHub's /releases/latest page (where it redirects to, for
// when the API is rate-limited). The first answer that is a version wins. Up to date (or this build is newer, a test
// build): the version in the banner turns green. Older: a notification says which version is out, and the version turns
// red. Nothing answered: the version stays as it was, and nothing is said (offline is fine).
//
// What it does and doesn't do, so nothing mistakes it for something else: one HTTPS GET per server through Windows'
// own WinHTTP, the standard proxy settings, a User-Agent naming Kerosene and its version, a few KB read at most. It
// downloads nothing else, writes nothing, starts no process, and sends nothing about you. Settings > Advanced > Check
// for Updates switches it off (update_check=0).
//
// The thread never touches the game or the menu: it leaves its answer in an atomic, and tick() (UI fiber) reads it. It
// holds a reference to Kerosene's own module while it runs, so a ViceHook reload can't unmap the code under it, and
// gives it back with FreeLibraryAndExitThread. Every network step has a timeout (4 s to connect, 6 s for the answer),
// so it ends within about half a minute at worst; the game never waits for it.
#include "kerosene.h"

#include <atomic>
#include <cctype>
#include <cstdlib>
#include <cstring>

#if defined(_WIN32) && defined(_MSC_VER)
#include <winhttp.h>
#pragma comment(lib, "winhttp.lib")
#endif

namespace updates {
namespace {
constexpr double kDelay = 6.0;  // seconds after start: after the ready notification, off the start's busiest frames

enum class Run { Idle, Busy, Done };
std::atomic<int> g_run{int(Run::Idle)};
char g_tag[64] = {};        // the latest release's tag (the thread writes it before g_run turns Done)
char g_from[48] = {};       // which server answered
bool g_enabled = true;
bool g_told = false;        // the notification, once a start
bool g_read = false;        // this check's answer has been read (tick)
double g_startAt = -1.0;
State g_state = State::Unknown;

// ---- versions -------------------------------------------------------------------------------------------------------
struct Version {
    int major = 0, minor = 0, patch = 0;
    std::string pre;  // "alpha", "beta.2", "" for a release
};

// "v0.11.0-alpha", "0.10.2", "V1.2.3-rc.1+build": false for anything else (a page, an error, an empty answer).
bool parse(const std::string& in, Version* v) {
    std::string s = util::trim(in);
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s.erase(0, 1);
    if (s.empty() || !std::isdigit((unsigned char)s[0])) return false;
    const size_t plus = s.find('+');
    if (plus != std::string::npos) s.erase(plus);
    const size_t dash = s.find('-');
    const std::string core = s.substr(0, dash);
    v->pre = dash == std::string::npos ? std::string() : s.substr(dash + 1);
    int parts[3] = {0, 0, 0}, n = 0;
    size_t i = 0;
    while (i < core.size() && n < 3) {
        if (!std::isdigit((unsigned char)core[i])) return false;
        long x = 0;
        while (i < core.size() && std::isdigit((unsigned char)core[i])) {
            x = x * 10 + (core[i++] - '0');
            if (x > 100000) return false;
        }
        parts[n++] = int(x);
        if (i < core.size()) {
            if (core[i] != '.') return false;
            ++i;
        }
    }
    if (n < 2 || i < core.size()) return false;  // at least MAJOR.MINOR, nothing left over
    for (char c : v->pre)
        if (!std::isalnum((unsigned char)c) && c != '.' && c != '-') return false;
    v->major = parts[0];
    v->minor = parts[1];
    v->patch = parts[2];
    return true;
}

// Semantic versioning's order: the numbers, then a pre-release below its release (0.11.0-alpha < 0.11.0), and
// pre-releases by their dot-separated parts (alpha < alpha.2 < beta < rc).
int compare(const Version& a, const Version& b) {
    if (a.major != b.major) return a.major < b.major ? -1 : 1;
    if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
    if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
    if (a.pre == b.pre) return 0;
    if (a.pre.empty()) return 1;
    if (b.pre.empty()) return -1;
    const std::vector<std::string> pa = util::split(a.pre, '.'), pb = util::split(b.pre, '.');
    for (size_t i = 0; i < pa.size() && i < pb.size(); ++i) {
        const bool na = !pa[i].empty() && pa[i].find_first_not_of("0123456789") == std::string::npos;
        const bool nb = !pb[i].empty() && pb[i].find_first_not_of("0123456789") == std::string::npos;
        if (na && nb) {
            const long x = std::atol(pa[i].c_str()), y = std::atol(pb[i].c_str());
            if (x != y) return x < y ? -1 : 1;
        } else if (na != nb) {
            return na ? -1 : 1;  // numbers sort before words
        } else if (pa[i] != pb[i]) {
            return pa[i] < pb[i] ? -1 : 1;
        }
    }
    return pa.size() == pb.size() ? 0 : pa.size() < pb.size() ? -1 : 1;
}

// The "tag_name" of a release in JSON (Forgejo and GitHub both use it).
std::string tagFromJson(const std::string& body) {
    const size_t k = body.find("\"tag_name\"");
    if (k == std::string::npos) return {};
    size_t i = body.find(':', k + 10);
    if (i == std::string::npos) return {};
    i = body.find('"', i);
    if (i == std::string::npos) return {};
    const size_t e = body.find('"', i + 1);
    if (e == std::string::npos || e - i - 1 > 40) return {};
    return body.substr(i + 1, e - i - 1);
}

// The tag at the end of a GitHub /releases/tag/<tag> address.
std::string tagFromLocation(const std::string& loc) {
    const size_t k = loc.find("/releases/tag/");
    if (k == std::string::npos) return {};
    std::string t = loc.substr(k + 14);
    const size_t q = t.find_first_of("?#/");
    if (q != std::string::npos) t.erase(q);
    return t.size() <= 40 ? t : std::string();
}

#if defined(_WIN32) && defined(_MSC_VER)
// ---- the network (background thread only) ---------------------------------------------------------------------------
struct Answer { int status = 0; std::string body, location; };

// One HTTPS GET. Redirects aren't followed (the third source reads where it would go). False: no answer at all.
bool get(const wchar_t* host, const wchar_t* path, Answer* out) {
    static const std::wstring agent = util::toWide("Kerosene/" KEROSENE_VERSION_STRING " (update check; https://kerosene.gg)");
    HINTERNET s = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) s = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);  // before Windows 8.1
    if (!s) return false;
    WinHttpSetTimeouts(s, 4000, 4000, 4000, 6000);
    bool ok = false;
    HINTERNET c = WinHttpConnect(s, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    if (r) {
        DWORD noRedirect = WINHTTP_DISABLE_REDIRECTS;
        WinHttpSetOption(r, WINHTTP_OPTION_DISABLE_FEATURE, &noRedirect, sizeof noRedirect);
        if (WinHttpSendRequest(r, L"Accept: application/json\r\n", DWORD(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(r, nullptr)) {
            DWORD code = 0, size = sizeof code;
            WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX);
            out->status = int(code);
            wchar_t loc[512] = {};
            DWORD locSize = sizeof loc;
            if (WinHttpQueryHeaders(r, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, loc, &locSize, WINHTTP_NO_HEADER_INDEX))
                out->location = util::toUtf8(loc);
            char buf[4096];
            for (;;) {  // a release's JSON is a few KB; the tag is near its start: 64 KB at most
                DWORD got = 0;
                if (!WinHttpReadData(r, buf, sizeof buf, &got) || got == 0) break;
                out->body.append(buf, got);
                if (out->body.size() > 65536) break;
            }
            ok = true;
        }
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return ok;
}

HMODULE g_self = nullptr;

DWORD WINAPI worker(void*) {
    struct Source { const wchar_t* host; const wchar_t* path; const char* name; bool redirect; };
    static const Source kSources[] = {
        {L"git.kerosene.gg", L"/api/v1/repos/ACDevKit/Kerosene/releases/latest", "git.kerosene.gg", false},
        {L"api.github.com", L"/repos/ACDevkit/Kerosene/releases/latest", "GitHub", false},
        {L"github.com", L"/ACDevkit/Kerosene/releases/latest", "GitHub (release page)", true},
    };
    for (const Source& src : kSources) {
        Answer a;
        if (!get(src.host, src.path, &a)) continue;
        const std::string tag = src.redirect ? (a.status >= 300 && a.status < 400 ? tagFromLocation(a.location) : std::string())
                                             : (a.status == 200 ? tagFromJson(a.body) : std::string());
        Version v;
        if (tag.empty() || !parse(tag, &v)) continue;
        strncpy_s(g_tag, tag.c_str(), _TRUNCATE);
        strncpy_s(g_from, src.name, _TRUNCATE);
        break;
    }
    g_run.store(int(Run::Done), std::memory_order_release);
    FreeLibraryAndExitThread(g_self, 0);  // the reference start() took
}

bool launch() {
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&worker), &g_self)) return false;
    HANDLE t = CreateThread(nullptr, 64 * 1024, worker, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!t) {
        FreeLibrary(g_self);
        return false;
    }
    SetThreadPriority(t, THREAD_PRIORITY_BELOW_NORMAL);
    CloseHandle(t);
    return true;
}
#else
// The simulator: KEROSENE_SIM_LATEST is the tag the servers "answer" (unset or empty: nobody answers).
bool launch() {
    const char* t = getenv("KEROSENE_SIM_LATEST");
    if (t && *t) {
        Version v;
        if (parse(t, &v)) {
            snprintf(g_tag, sizeof g_tag, "%s", t);
            snprintf(g_from, sizeof g_from, "%s", "the simulator");
        }
    }
    g_run.store(int(Run::Done), std::memory_order_release);
    return true;
}
#endif

void finish() {
    Version cur, latest;
    if (!g_tag[0] || !parse(KEROSENE_VERSION_STRING, &cur) || !parse(g_tag, &latest)) {
        g_state = State::Unknown;
        util::log("updates: no release version could be read (offline, or the servers didn't answer); nothing said");
        return;
    }
    const int c = compare(latest, cur);
    g_state = c > 0 ? State::Outdated : State::UpToDate;
    util::log("updates: the latest release is %s (from %s), this is v%s: %s", g_tag, g_from, KEROSENE_VERSION_STRING,
              c > 0 ? "an update is out" : c == 0 ? "up to date" : "this build is newer");
    if (g_state == State::Outdated && !g_told) {
        g_told = true;
        util::notify(i18n::tr("Kerosene %s is out (you have v%s): kerosene.gg/download, or update.bat in the Kerosene folder").c_str(),
                     latestText().c_str(), KEROSENE_VERSION_STRING);
    }
}
}  // namespace

bool& enabled() { return g_enabled; }
State state() { return g_state; }
std::string latestText() {
    if (!g_tag[0]) return {};
    return (g_tag[0] == 'v' || g_tag[0] == 'V') ? std::string(g_tag) : "v" + std::string(g_tag);
}
std::string status() {
    switch (g_state) {
        case State::UpToDate: return latestText() + " " + i18n::tr("(up to date)");
        case State::Outdated: return latestText() + " " + i18n::tr("(update out)");
        default: break;
    }
    if (!g_enabled) return i18n::tr("off");
    if (g_run.load() == int(Run::Busy)) return i18n::tr("checking...");
    if (g_run.load() == int(Run::Done)) return i18n::tr("couldn't check");
    return i18n::tr("soon");
}

void tick(double now) {
    if (g_startAt < 0.0) g_startAt = now + kDelay;
    const int run = g_run.load(std::memory_order_acquire);
    if (run == int(Run::Idle) && g_enabled && now >= g_startAt) {
        g_read = false;
        g_run.store(int(Run::Busy));
        if (!launch()) {
            g_run.store(int(Run::Done));
            util::log("updates: couldn't start the check");
        }
    } else if (run == int(Run::Done) && !g_read) {
        g_read = true;
        finish();
    }
    ui::settings.versionState = g_enabled ? int(g_state) : 0;
}

void checkNow() {
    if (g_run.load() == int(Run::Busy)) return;
    g_tag[0] = 0;
    g_from[0] = 0;
    g_state = State::Unknown;
    g_startAt = util::now();
    g_run.store(int(Run::Idle));
}

bool newer(const std::string& a, const std::string& b) {
    Version x, y;
    return parse(a, &x) && parse(b, &y) && compare(x, y) > 0;
}
bool valid(const std::string& tag) {
    Version v;
    return parse(tag, &v);
}
}  // namespace updates
