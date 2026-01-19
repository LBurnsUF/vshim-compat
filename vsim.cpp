/**
 * Author: Logan Burns
 * Course: EEL3701C
 * Description: A compatibility shim for Questa/ModelSim.
 * Purpose:
 * Newer versions of Questa (2021+) deprecated the '-novopt' flag.
 * Older Quartus projects still hardcode this flag, causing simulations to crash.
 * This shim intercepts the call, removes the offending flag, and ensures the
 * most recent version of the simulator is used.
 */

// NOTE: Ensure Quartus points to this shim directory, NOT to the simulator directly.
#include <windows.h>
#include <string>
#include <vector>
#include <sstream>
#include <fstream>
#include <algorithm>
#include <cctype>


// -------------------- Structs ----------------------
struct Version {
    int major = -1;
    int minor = -1;

    bool valid() const { return major >= 0; }

    bool operator<(const Version& o) const {
        if (major != o.major) return major < o.major;
        if (minor != o.minor) return minor < o.minor;
        return false;
    }

    std::wstring str() const {
        std::wstringstream ss;
        ss << major;
        if (minor >= 0) ss << L"." << minor;
        return ss.str();
    }
};

struct Candidate {
    std::wstring binDir;
    std::wstring vsimPath;
    std::wstring lower;
    Version ver;
    int score = 0;
};

// ----------------------- Helpers ---------------------------
static std::wstring trimQuotesSpaces(std::wstring s) {
    auto isTrim = [](wchar_t c) { return c == L' ' || c == L'\t' || c == L'"'; };
    while (!s.empty() && isTrim(s.front())) s.erase(s.begin());
    while (!s.empty() && isTrim(s.back()))  s.pop_back();
    return s;
}

static std::vector<std::wstring> split(const std::wstring& s, wchar_t delim) {
    std::vector<std::wstring> out;
    std::wstringstream ss(s);
    std::wstring item;
    while (std::getline(ss, item, delim)) out.push_back(item);
    return out;
}

static bool fileExists(const std::wstring& path) {
    DWORD a = GetFileAttributesW(path.c_str());
    return (a != INVALID_FILE_ATTRIBUTES) && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static std::string narrow(const std::wstring& ws) {
    std::string s;
    s.reserve(ws.size());
    for (wchar_t c : ws) s.push_back((c <= 0x7F) ? (char)c : '?');
    return s;
}

static bool hasArg(int argc, wchar_t** argv, const wchar_t* needle) {
    for (int i = 1; i < argc; ++i) {
        if (_wcsicmp(argv[i], needle) == 0) return true;
    }
    return false;
}

static std::wstring quoteArg(const std::wstring& arg) {
    if (arg.find_first_of(L" \t\"") == std::wstring::npos) return arg;
    std::wstring q = L"\"";
    for (wchar_t c : arg) {
        if (c == L'"') q += L"\\\"";
        else q += c;
    }
    q += L"\"";
    return q;
}

static std::wstring toLower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(),
        [](wchar_t c) { return (wchar_t)towlower(c); });
    return s;
}

// ---------------------------- Path parsing ---------------------------
static std::wstring joinPath(const std::wstring& dir, const std::wstring& leaf) {
    if (dir.empty()) return leaf;
    if (dir.back() == L'\\' || dir.back() == L'/') return dir + leaf;
    return dir + L"\\" + leaf;
}

static std::wstring getSelfPath() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        DWORD n = GetModuleFileNameW(nullptr, buf.data(), (DWORD)buf.size());
        if (n == 0) return L"";
        if (n < buf.size() - 1) { buf.resize(n); return buf; }
        buf.resize(buf.size() * 2);
    }
}

// ---------------------------- Directory parsing ---------------------------
static std::wstring getDirName(const std::wstring& fullPath) {
    auto pos = fullPath.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return L"";
    return fullPath.substr(0, pos);
}

static std::wstring getCwd() {
    DWORD need = GetCurrentDirectoryW(0, nullptr);
    if (!need) return L"";
    std::wstring buf(need, L'\0');
    GetCurrentDirectoryW(need, buf.data());
    if (!buf.empty() && buf.back() == L'\0') buf.pop_back();
    return buf;
}

static std::wstring baseName(const std::wstring& p) {
    auto pos = p.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return p;
    return p.substr(pos + 1);
}

static std::wstring dirName(const std::wstring& p) {
    auto pos = p.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return L".";
    return p.substr(0, pos);
}

// ---------------------------- ENV parsing ---------------------------
static std::wstring getEnv(const wchar_t* name) {
    DWORD need = GetEnvironmentVariableW(name, nullptr, 0);
    if (need == 0) return L"";
    std::wstring val(need, L'\0');
    GetEnvironmentVariableW(name, val.data(), need);
    if (!val.empty() && val.back() == L'\0') val.pop_back();
    return val;
}

static void setEnv(const wchar_t* name, const std::wstring& value) {
    SetEnvironmentVariableW(name, value.c_str());
}

// ------------------- Version preference ------------------
static Version parseBestVersionFromPath(const std::wstring& pathLower) {
    Version best;

    for (size_t i = 0; i < pathLower.size(); ++i) {
        if (!iswdigit(pathLower[i])) continue;

        // major
        size_t j = i;
        int major = 0;
        while (j < pathLower.size() && iswdigit(pathLower[j])) {
            major = major * 10 + (pathLower[j] - L'0');
            ++j;
        }
        if (j >= pathLower.size() || pathLower[j] != L'.') continue;
        ++j;

        // minor
        if (j >= pathLower.size() || !iswdigit(pathLower[j])) continue;
        int minor = 0;
        while (j < pathLower.size() && iswdigit(pathLower[j])) {
            minor = minor * 10 + (pathLower[j] - L'0');
            ++j;
        }

        Version v{ major, minor};
        if (!best.valid() || best < v) best = v;
    }

    return best;
}

static int containsScore(const std::wstring& hayLower, const std::wstring& needleLower) {
    return (hayLower.find(needleLower) != std::wstring::npos) ? 1 : 0;
}

static std::vector<Candidate> findAllVsimsOnPath(const std::wstring& selfDir) {
    std::vector<Candidate> out;

    std::wstring path = getEnv(L"PATH");
    if (path.empty()) return out;

    auto entries = split(path, L';');
    for (auto& e : entries) {
        std::wstring dir = trimQuotesSpaces(e);
        if (dir.empty()) continue;

        // exclude shim dir
        if (!selfDir.empty() && _wcsicmp(dir.c_str(), selfDir.c_str()) == 0) continue;

        std::wstring cand = joinPath(dir, L"vsim.exe");
        if (!fileExists(cand)) continue;

        Candidate c;
        c.binDir = dir;
        c.vsimPath = cand;
        c.lower = toLower(dir);
        c.ver = parseBestVersionFromPath(c.lower);

        // prefers 64-bit over 32-bit, Questa over ModelSim. Some entries are for redundancy (I dont know if naming schemes may change in the future).
        int s = 0;
        s += 600 * containsScore(c.lower, L"questa");
        s += 600 * containsScore(c.lower, L"questa_fse");
        s += 300 * containsScore(c.lower, L"altera");
        s += 250 * containsScore(c.lower, L"modelsim");
        s -= 200 * containsScore(c.lower, L"modelsim_ase");
        s += 200 * containsScore(c.lower, L"intel");
        s += 250 * containsScore(c.lower, L"win64");
        s -= 250 * containsScore(c.lower, L"win32");

        c.score = s;
        out.push_back(std::move(c));
    }

    return out;
}

static bool pickBestCandidate(const std::vector<Candidate>& cands, Candidate* outBest) {
    if (cands.empty() || !outBest) return false;

    auto bestIt = std::max_element(cands.begin(), cands.end(),
        [](const Candidate& a, const Candidate& b) {
            if (a.score != b.score) return a.score < b.score;

            if (a.ver.valid() != b.ver.valid())
                return !a.ver.valid();

            if (a.ver.valid() && b.ver.valid() && a.ver < b.ver)
                return true;

            return a.binDir.size() < b.binDir.size();
        });

    *outBest = *bestIt;
    return true;
}

// ------------------- .do patching -------------------
static bool getDoFileFromArgs(int argc, wchar_t** argv, std::wstring* outDo) {
    if (!outDo) return false;
    for (int i = 1; i < argc - 1; ++i) {
        if (_wcsicmp(argv[i], L"-do") == 0) {
            *outDo = argv[i + 1];
            return true;
        }
    }
    return false;
}

static bool readTextFile(const std::wstring& path, std::wstring* out) {
    if (!out) return false;
    std::wifstream f(path);
    f.imbue(std::locale("")); // best effort
    if (!f) return false;
    std::wstringstream ss;
    ss << f.rdbuf();
    *out = ss.str();
    return true;
}

static bool writeTextFile(const std::wstring& path, const std::wstring& content) {
    std::wofstream f(path, std::ios::trunc);
    f.imbue(std::locale(""));
    if (!f) return false;
    f << content;
    return true;
}

// This Tcl script is injected into the .do file. 
// It redefines the 'vsim' command within the simulator's Tcl interpreter.
// Even if the .do file calls 'vsim -novopt' internally, our redefined procedure (proc)
// will catch it and strip the flag before passing it to the real engine.
static std::wstring injectVsimStripperTcl() {
    return
        L"if {[llength [info commands vsim]]} {\n"
        L"  rename vsim __vsim_orig\n"
        L"  proc vsim {args} {\n"
        L"    set filtered {}\n"
        L"    foreach a $args {\n"
        L"      if {$a ne \"-novopt\"} { lappend filtered $a }\n"
        L"    }\n"
        L"    uplevel 1 [list __vsim_orig {*}$filtered]\n"
        L"  }\n"
        L"}\n\n";
}

static std::wstring makePatchedDoPath(const std::wstring& origDo) {
    std::wstring d = dirName(origDo);
    std::wstring b = baseName(origDo);
    return joinPath(d, b + L".patched.do");
}

static std::wstring patchDoIfPresent(int argc, wchar_t** argv, std::ofstream& log) {
    std::wstring doFile;
    if (!getDoFileFromArgs(argc, argv, &doFile)) {
        log << "doPatch: no -do argument present\n";
        return L"";
    }

    log << "doPatch: found doFile=" << narrow(doFile) << "\n";

    std::wstring content;
    if (!readTextFile(doFile, &content)) {
        log << "doPatch: WARN failed to read .do, using original\n";
        return L"";
    }

    const std::wstring patchedDo = makePatchedDoPath(doFile);
    const std::wstring patchedContent = injectVsimStripperTcl() + content;

    if (!writeTextFile(patchedDo, patchedContent)) {
        log << "doPatch: WARN failed to write patched .do, using original\n";
        return L"";
    }

    log << "doPatch: wrote patchedDo=" << narrow(patchedDo) << "\n";
    log << "doPatch: injected Tcl stripper header\n";
    return patchedDo;
}


// ------------ main ----------------

int static wmain(int argc, wchar_t** argv) {
    const std::wstring selfPath = getSelfPath();
    const std::wstring selfDir = getDirName(selfPath);

    const std::wstring logPath = joinPath(selfDir, L"vsim_wrap.log");
    std::ofstream log(narrow(logPath), std::ios::app);
    log << "----- vsim_wrap invoked -----\n";
    log << "selfPath: " << narrow(selfPath) << "\n";
    log << "cwd:      " << narrow(getCwd()) << "\n";

    auto cands = findAllVsimsOnPath(selfDir);
    log << "PATH candidates: " << (unsigned long)cands.size() << "\n";
    for (const auto& c : cands) {
        log << "  cand: " << narrow(c.vsimPath)
            << " | score=" << c.score
            << " | ver=" << narrow(c.ver.valid() ? c.ver.str() : L"(none)")
            << "\n";
    }

    Candidate best;
    if (!pickBestCandidate(cands, &best)) {
        log << "ERROR: Could not locate any real vsim.exe on PATH (excluding shim dir)\n";
        log.flush();
        return 1;
    }

    const std::wstring realVsim = best.vsimPath;
    const std::wstring realBinDir = best.binDir;

    log << "realVsim: " << narrow(realVsim) << "\n";
    log << "realBin:  " << narrow(realBinDir) << "\n";

    const std::wstring patchedDo = patchDoIfPresent(argc, argv, log);

    // Prepends the real simulator's bin directory to the PATH. ensures that when the real vsim.exe starts, it finds its own DLLs and support binaries in its local folder first.
    std::wstring oldPath = getEnv(L"PATH");
    setEnv(L"PATH", realBinDir + L";" + oldPath);

    // Reconstruct the command line, skipping the '-novopt' flag, redirecting any '-do' scripts to our patched version.
    std::wstring cmd = quoteArg(realVsim);
    for (int i = 1; i < argc; ++i) {
        if (_wcsicmp(argv[i], L"-novopt") == 0) continue;

        if (_wcsicmp(argv[i], L"-do") == 0 && i + 1 < argc && !patchedDo.empty()) {
            cmd += L" -do ";
            cmd += quoteArg(patchedDo);
            ++i;
            continue;
        }

        cmd += L" ";
        cmd += quoteArg(argv[i]);
    }

    if (!hasArg(argc, argv, L"-onfinish")) {
        cmd += L" -onfinish exit";
    }

    log << "cmd: " << narrow(cmd) << "\n";
    log.flush();

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};

    std::vector<wchar_t> mutableCmd(cmd.begin(), cmd.end());
    mutableCmd.push_back(L'\0');

    BOOL ok = CreateProcessW(
        nullptr,
        mutableCmd.data(),
        nullptr, nullptr,
        TRUE,
        0,
        nullptr,
        nullptr,
        &si,
        &pi
    );

    if (!ok) {
        DWORD e = GetLastError();
        log << "ERROR: CreateProcessW failed, err=" << (unsigned long)e << "\n";
        log.flush();
        return 2;
    }

    WaitForSingleObject(pi.hProcess, INFINITE);

    DWORD exitCode = 0;
    GetExitCodeProcess(pi.hProcess, &exitCode);

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    log << "exitCode: " << (unsigned long)exitCode << "\n";
    log << "----- end -----\n";
    log.flush();

    return (int)exitCode;
}
