#include "update.h"

#include <bcrypt.h>
#include <commctrl.h>
#include <shellapi.h>
#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#pragma comment(lib, "winhttp")
#pragma comment(lib, "bcrypt")
#pragma comment(lib, "comctl32")
#pragma comment(lib, "shell32")
#pragma comment(lib, "advapi32")

namespace update {
namespace {

#ifdef UPDATE_TEST // serveur local, seulement dans le programme d'essai
constexpr wchar_t kApi[] = L"http://127.0.0.1:8765/api/", kSite[] = L"http://127.0.0.1:8765/site/";
constexpr bool kHttps = false;
#else
constexpr wchar_t kApi[] = L"https://api.github.com/repos/Masafir/", kSite[] = L"https://github.com/Masafir/";
constexpr bool kHttps = true;
#endif
constexpr uint64_t kMaxSetup = 200u << 20;

struct Internet {
    HINTERNET h = nullptr;
    explicit Internet(HINTERNET handle) : h(handle) {}
    ~Internet() {
        if (h)
            WinHttpCloseHandle(h);
    }
    Internet(const Internet&) = delete;
    Internet& operator=(const Internet&) = delete;
};

std::wstring Wide(std::string_view s) {
    std::wstring out(size_t(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), out.data(), int(out.size()));
    return out;
}

// Juste assez de JSON pour lire la réponse de GitHub.
struct Json {
    std::wstring text; // chaîne, ou nombre tel quel
    std::vector<std::pair<std::wstring, Json>> fields;
    std::vector<Json> items;

    const Json& operator[](std::wstring_view name) const {
        static const Json none;
        for (const auto& [key, value] : fields)
            if (key == name)
                return value;
        return none;
    }
};

class Reader {
public:
    explicit Reader(std::wstring_view s) : s_(s) {}
    bool Read(Json& out) { return Value(out, 0) && (Space(), at_ == s_.size()); }

private:
    void Space() {
        while (at_ < s_.size() && (s_[at_] == L' ' || (s_[at_] >= 9 && s_[at_] <= 13)))
            ++at_;
    }
    bool Eat(wchar_t c) {
        Space();
        return at_ < s_.size() && s_[at_] == c && ++at_;
    }
    bool String(std::wstring& out) {
        if (!Eat(L'"'))
            return false;
        while (at_ < s_.size()) {
            wchar_t c = s_[at_++];
            if (c == L'"')
                return true;
            if (c == L'\\') {
                if (at_ >= s_.size())
                    return false;
                c = s_[at_++];
                if (c == L'u') {
                    if (at_ + 4 > s_.size())
                        return false;
                    c = wchar_t(wcstoul(std::wstring(s_.substr(at_, 4)).c_str(), nullptr, 16));
                    at_ += 4;
                } else if (c == L'n' || c == L'r' || c == L't') {
                    c = c == L'n' ? L'\n' : c == L'r' ? L'\r' : L'\t';
                } else if (c == L'b' || c == L'f') {
                    c = L' ';
                }
            }
            out += c;
        }
        return false;
    }
    bool Value(Json& out, int depth) {
        Space();
        if (depth > 32 || at_ >= s_.size())
            return false;
        if (s_[at_] == L'"')
            return String(out.text);
        if (Eat(L'{')) {
            if (Eat(L'}'))
                return true;
            do {
                std::pair<std::wstring, Json> field;
                if (!String(field.first) || !Eat(L':') || !Value(field.second, depth + 1))
                    return false;
                out.fields.push_back(std::move(field));
            } while (Eat(L','));
            return Eat(L'}');
        }
        if (Eat(L'[')) {
            if (Eat(L']'))
                return true;
            do {
                out.items.emplace_back();
                if (!Value(out.items.back(), depth + 1))
                    return false;
            } while (Eat(L','));
            return Eat(L']');
        }
        const size_t start = at_;
        while (at_ < s_.size() && (iswalnum(s_[at_]) || wcschr(L"+-.", s_[at_])))
            ++at_;
        out.text = s_.substr(start, at_ - start);
        return at_ > start;
    }

    std::wstring_view s_;
    size_t at_ = 0;
};

bool ParseVersion(std::wstring_view s, int (&out)[3]) {
    if (!s.empty() && s[0] == L'v')
        s.remove_prefix(1);
    int part = 0, digits = 0;
    out[0] = out[1] = out[2] = 0;
    for (wchar_t c : s) {
        if (c >= L'0' && c <= L'9' && ++digits <= 6) {
            out[part] = out[part] * 10 + (c - L'0');
        } else if (c == L'.' && digits && part < 2) {
            ++part;
            digits = 0;
        } else {
            return false;
        }
    }
    return digits > 0 && part == 2;
}

bool Newer(std::wstring_view candidate, std::wstring_view current) {
    int a[3], b[3];
    return ParseVersion(candidate, a) && ParseVersion(current, b) && std::lexicographical_compare(b, b + 3, a, a + 3);
}

// Les notes sont en Markdown ; le paragraphe d'installation ne sert à rien ici.
std::wstring Notes(std::wstring_view body) {
    std::wstring out;
    int lines = 0;
    while (!body.empty()) {
        const size_t end = body.find(L'\n');
        std::wstring line(body.substr(0, end));
        body.remove_prefix(end == body.npos ? body.size() : end + 1);
        std::erase_if(line, [](wchar_t c) { return c == L'\r' || c == L'*' || c == L'`'; });
        const bool heading = line.starts_with(L"#");
        line.erase(0, std::min(line.find_first_not_of(L"# "), line.size()));
        if (line.starts_with(L"Install") || line.starts_with(L"Téléchargement"))
            break;
        if (line.empty() || (heading && out.empty()))
            continue;
        if (++lines > 9 || out.size() + line.size() > 900)
            return out + L"\n…";
        if (line.starts_with(L"- "))
            line.replace(0, 1, L"•");
        out += (out.empty() ? L"" : L"\n") + line;
    }
    return out;
}

// Lit une adresse ; `sink` renvoie faux pour arrêter. Rend le code HTTP, ou 0 sans réponse complète.
DWORD Get(const std::wstring& url, const std::function<bool(const char*, DWORD)>& sink) {
    wchar_t host[256], path[4096];
    URL_COMPONENTS u{sizeof(u)};
    u.lpszHostName = host;
    u.dwHostNameLength = ARRAYSIZE(host);
    u.lpszUrlPath = path;
    u.dwUrlPathLength = ARRAYSIZE(path);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &u) || (kHttps && u.nScheme != INTERNET_SCHEME_HTTPS))
        return 0;
    // GitHub demande un nom de programme ; rien d'autre n'est envoyé.
    Internet session(WinHttpOpen(L"update-check", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0));
    if (!session.h)
        return 0;
    WinHttpSetTimeouts(session.h, 10000, 10000, 15000, 15000);
    Internet connection(WinHttpConnect(session.h, host, u.nPort, 0));
    if (!connection.h)
        return 0;
    Internet request(WinHttpOpenRequest(connection.h, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                        kHttps ? WINHTTP_FLAG_SECURE : 0));
    DWORD noCookies = WINHTTP_DISABLE_COOKIES;
    if (!request.h || !WinHttpSetOption(request.h, WINHTTP_OPTION_DISABLE_FEATURE, &noCookies, sizeof(noCookies)) ||
        !WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.h, nullptr))
        return 0;
    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &size, nullptr);
    if (status != 200)
        return status;
    std::vector<char> buffer(64 * 1024);
    for (;;) {
        DWORD got = 0;
        if (!WinHttpReadData(request.h, buffer.data(), DWORD(buffer.size()), &got))
            return 0;
        if (!got)
            return status;
        if (!sink(buffer.data(), got))
            return 0;
    }
}

std::wstring Sha256(HANDLE file) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::wstring out;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return out;
    if (BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0) {
        std::vector<UCHAR> buffer(64 * 1024);
        DWORD got = 0;
        bool ok = true;
        while ((ok = ReadFile(file, buffer.data(), DWORD(buffer.size()), &got, nullptr) != FALSE) && got)
            BCryptHashData(hash, buffer.data(), got, 0);
        UCHAR digest[32];
        if (ok && BCryptFinishHash(hash, digest, sizeof(digest), 0) >= 0)
            for (UCHAR b : digest) {
                out += L"0123456789abcdef"[b >> 4];
                out += L"0123456789abcdef"[b & 15];
            }
        BCryptDestroyHash(hash);
    }
    BCryptCloseAlgorithmProvider(algorithm, 0);
    return out;
}

struct Release {
    std::wstring version, notes, url, sha256;
    uint64_t size = 0;
};

// Ce que l'application retient entre deux lancements.
std::wstring Key(const std::wstring& repo) {
    return L"Software\\Masafir\\Updates\\" + repo;
}

uint64_t LoadNumber(const std::wstring& repo, const wchar_t* name, uint64_t missing) {
    uint64_t value = 0;
    DWORD size = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, Key(repo).c_str(), name, RRF_RT_REG_QWORD, nullptr, &value, &size) ? missing : value;
}

void SaveNumber(const std::wstring& repo, const wchar_t* name, uint64_t value) {
    RegSetKeyValueW(HKEY_CURRENT_USER, Key(repo).c_str(), name, REG_QWORD, &value, sizeof(value));
}

std::wstring LoadLatest(const std::wstring& repo) {
    wchar_t text[32];
    DWORD size = sizeof(text);
    return RegGetValueW(HKEY_CURRENT_USER, Key(repo).c_str(), L"Latest", RRF_RT_REG_SZ, nullptr, text, &size) ? L"" : text;
}

uint64_t Now() { // en secondes
    FILETIME t;
    GetSystemTimeAsFileTime(&t);
    return ((uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime) / 10'000'000;
}

struct Watcher {
    std::mutex mutex;
    std::wstring repo, version, available;
    HWND window = nullptr;
    UINT message = 0;
    HANDLE wake = nullptr;
};
Watcher& TheWatcher() { // jamais détruit : son fil peut encore tourner quand le programme se termine
    static Watcher& w = *new Watcher;
    return w;
}

void Refresh() {
    Watcher& w = TheWatcher();
    {
        std::lock_guard lock(w.mutex);
        if (!w.window)
            return;
        const std::wstring latest = LoadLatest(w.repo);
        w.available = LoadNumber(w.repo, L"Daily", 1) && Newer(latest, w.version) ? latest : L"";
    }
    PostMessageW(w.window, w.message, 0, 0);
}

// Une version sans installateur (publication en cours) n'est pas annoncée.
void Remember(const std::wstring& repo, const Release& r) {
    const std::wstring latest = r.url.empty() ? L"" : r.version;
    RegSetKeyValueW(HKEY_CURRENT_USER, Key(repo).c_str(), L"Latest", REG_SZ, latest.c_str(), DWORD((latest.size() + 1) * sizeof(wchar_t)));
    SaveNumber(repo, L"Checked", Now());
}

// Prises seulement dans le dossier de Windows, même si un fichier du même nom traîne à côté de l'exe.
void LoadSystemLibraries() {
    for (const wchar_t* dll : {L"winhttp.dll", L"bcrypt.dll"})
        LoadLibraryExW(dll, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
}

constexpr wchar_t kNoNetwork[] = L"GitHub est injoignable. Vérifiez votre connexion à Internet, puis réessayez.";

std::wstring FindLatest(const std::wstring& repo, Release& out) { // vide, ou l'erreur à afficher
    std::string body;
    const DWORD status = Get(kApi + repo + L"/releases/latest", [&](const char* data, DWORD size) {
        body.append(data, size);
        return body.size() < (4u << 20);
    });
    if (status == 403 || status == 429)
        return L"GitHub limite le nombre de recherches par heure. Réessayez un peu plus tard.";
    if (status == 0)
        return kNoNetwork;
    Json json;
    int parts[3];
    if (status != 200 || !Reader(Wide(body)).Read(json) || !ParseVersion(json[L"tag_name"].text, parts))
        return L"GitHub n'a pas donné de réponse utilisable. Réessayez un peu plus tard.";
    // Reconstruit depuis les nombres lus : la version sert ensuite de nom de fichier.
    out.version = std::to_wstring(parts[0]) + L"." + std::to_wstring(parts[1]) + L"." + std::to_wstring(parts[2]);
    out.notes = Notes(json[L"body"].text);
    const std::wstring file = repo + L"-" + out.version + L"-Setup.exe";
    for (const Json& asset : json[L"assets"].items) {
        const std::wstring& digest = asset[L"digest"].text;
        const std::wstring& url = asset[L"browser_download_url"].text;
        if (asset[L"name"].text == file && digest.starts_with(L"sha256:") && digest.size() == 7 + 64 &&
            url.starts_with(kSite + repo + L"/releases/download/")) {
            out.url = url;
            out.sha256 = digest.substr(7);
            out.size = wcstoull(asset[L"size"].text.c_str(), nullptr, 10);
        }
    }
    return {};
}

std::wstring TempFolder(const std::wstring& repo) {
    wchar_t temp[MAX_PATH + 1];
    if (!GetTempPathW(ARRAYSIZE(temp), temp))
        return {};
    return temp + (L"Masafir-" + repo + L"-maj-");
}

void RemoveOld(const std::wstring& repo) { // un installateur ne peut pas effacer son propre fichier
    const std::wstring prefix = TempFolder(repo);
    if (prefix.empty())
        return;
    const std::wstring parent = prefix.substr(0, prefix.find_last_of(L'\\') + 1);
    WIN32_FIND_DATAW found;
    HANDLE h = FindFirstFileW((prefix + L"*").c_str(), &found);
    if (h == INVALID_HANDLE_VALUE)
        return;
    do {
        const std::wstring dir = parent + found.cFileName + L"\\";
        WIN32_FIND_DATAW setup;
        HANDLE f = FindFirstFileW((dir + repo + L"-*-Setup.exe").c_str(), &setup);
        if (f != INVALID_HANDLE_VALUE) {
            DeleteFileW((dir + setup.cFileName).c_str());
            FindClose(f);
        }
        RemoveDirectoryW(dir.c_str()); // seulement s'il est vide
    } while (FindNextFileW(h, &found));
    FindClose(h);
}

struct Ready {
    std::wstring path;
    HANDLE file = INVALID_HANDLE_VALUE; // gardé ouvert : personne ne peut remplacer le fichier vérifié
    void Drop() {
        if (file == INVALID_HANDLE_VALUE)
            return;
        CloseHandle(file);
        file = INVALID_HANDLE_VALUE;
        DeleteFileW(path.c_str());
        RemoveDirectoryW(path.substr(0, path.find_last_of(L'\\')).c_str());
    }
};

struct Work { // partagé avec le fil de travail, qui peut survivre à la fenêtre
    std::atomic<bool> done = false, cancel = false;
    std::atomic<int> percent = 0;
    std::wstring error;
    Release release;
    Ready ready;
    ~Work() { ready.Drop(); }
};

std::wstring Download(const std::wstring& repo, Work& work) {
    const Release& r = work.release;
    if (!r.size || r.size > kMaxSetup)
        return L"L'installateur annoncé n'a pas une taille normale.";
    const std::wstring dir = TempFolder(repo) + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    const std::wstring path = dir + L"\\" + repo + L"-" + r.version + L"-Setup.exe";
    HANDLE file = CreateDirectoryW(dir.c_str(), nullptr)
                      ? CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)
                      : INVALID_HANDLE_VALUE;
    if (file == INVALID_HANDLE_VALUE)
        return L"Impossible d'écrire dans le dossier temporaire.";
    uint64_t total = 0;
    bool written = true;
    Get(r.url, [&](const char* data, DWORD size) {
        total += size;
        DWORD done = 0;
        written = WriteFile(file, data, size, &done, nullptr) && done == size;
        work.percent = int(std::min<uint64_t>(100, total * 100 / r.size));
        return written && total <= r.size && !work.cancel;
    });
    CloseHandle(file);
    work.ready = {path, CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr)};
    if (!written)
        return L"Impossible d'enregistrer l'installateur : le disque est peut-être plein.";
    if (total < r.size)
        return L"Le téléchargement s'est interrompu. Réessayez.";
    if (total != r.size || Sha256(work.ready.file) != r.sha256)
        return L"Le fichier reçu ne correspond pas à celui qui a été publié. Il a été supprimé et rien n'a été installé.";
    return {};
}

std::wstring OwnFolder() {
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), DWORD(path.size())));
    return path.substr(0, path.find_last_of(L'\\'));
}

bool Installed() { // la version portable n'a pas de désinstallateur à côté d'elle
    return GetFileAttributesW((OwnFolder() + L"\\unins000.exe").c_str()) != INVALID_FILE_ATTRIBUTES;
}

enum : int { kInstall = 100, kPage };

struct Dialog {
    Product product;
    std::shared_ptr<Work> work = std::make_shared<Work>();
    bool downloading = false, ready = false;
    std::wstring title, main, text, extra;
    TASKDIALOG_BUTTON buttons[1]{};
};

HRESULT CALLBACK OnDialog(HWND hwnd, UINT message, WPARAM wp, LPARAM, LONG_PTR data);

TASKDIALOGCONFIG Page(Dialog& d, HWND owner) {
    TASKDIALOGCONFIG c{sizeof(c)};
    c.hwndParent = owner;
    c.hInstance = GetModuleHandleW(nullptr);
    c.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | (owner ? TDF_POSITION_RELATIVE_TO_WINDOW : 0);
    c.pszWindowTitle = d.title.c_str();
    c.pszMainInstruction = d.main.c_str();
    c.pszContent = d.text.c_str();
    c.pfCallback = OnDialog;
    c.lpCallbackData = reinterpret_cast<LONG_PTR>(&d);
    return c;
}

void Show(HWND hwnd, TASKDIALOGCONFIG& page) {
    SendMessageW(hwnd, TDM_NAVIGATE_PAGE, 0, reinterpret_cast<LPARAM>(&page));
}

void ShowMessage(HWND hwnd, Dialog& d, std::wstring main, std::wstring text) {
    d.main = std::move(main);
    d.text = std::move(text);
    TASKDIALOGCONFIG page = Page(d, GetWindow(hwnd, GW_OWNER));
    page.dwCommonButtons = TDCBF_CLOSE_BUTTON;
    Show(hwnd, page);
}

void ShowFound(HWND hwnd, Dialog& d) {
    const Release& r = d.work->release;
    Remember(d.product.repo, r);
    Refresh();
    const std::wstring name = d.product.name;
    if (!Newer(r.version, d.product.version)) {
        ShowMessage(hwnd, d, name + L" est à jour", L"Vous avez la version " + std::wstring(d.product.version) + L", la plus récente.");
        return;
    }
    const bool install = Installed() && !r.url.empty();
    d.main = name + L" " + r.version + L" est disponible";
    d.text = L"Vous avez la version " + std::wstring(d.product.version) + L"." + (r.notes.empty() ? L"" : L"\n\n" + r.notes);
    d.extra = install ? name + L" se fermera, puis se rouvrira une fois à jour."
              : Installed() ? L"Téléchargez l'installateur, puis lancez-le."
                      : L"Cette copie n'a pas été installée : téléchargez la nouvelle version, puis remplacez l'ancienne.";
    d.buttons[0] = {install ? kInstall : kPage, install ? L"Installer" : L"Ouvrir la page de téléchargement"};
    TASKDIALOGCONFIG page = Page(d, GetWindow(hwnd, GW_OWNER));
    page.pButtons = d.buttons;
    page.cButtons = 1;
    page.nDefaultButton = d.buttons[0].nButtonID;
    page.dwCommonButtons = TDCBF_CLOSE_BUTTON;
    page.pszFooter = d.extra.c_str();
    page.pszFooterIcon = TD_INFORMATION_ICON;
    Show(hwnd, page);
}

void StartDownload(HWND hwnd, Dialog& d) {
    auto next = std::make_shared<Work>();
    next->release = d.work->release;
    d.work = next;
    d.downloading = true;
    d.main = L"Téléchargement de " + std::wstring(d.product.name) + L" " + next->release.version + L"…";
    d.text.clear();
    TASKDIALOGCONFIG page = Page(d, GetWindow(hwnd, GW_OWNER));
    page.dwFlags |= TDF_SHOW_PROGRESS_BAR | TDF_CALLBACK_TIMER;
    page.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    Show(hwnd, page);
    std::thread([next, repo = std::wstring(d.product.repo)] {
        next->error = Download(repo, *next);
        next->done = true;
    }).detach();
}

HRESULT CALLBACK OnDialog(HWND hwnd, UINT message, WPARAM wp, LPARAM, LONG_PTR data) {
    Dialog& d = *reinterpret_cast<Dialog*>(data);
    if (message == TDN_CREATED) {
        SendMessageW(hwnd, TDM_SET_PROGRESS_BAR_MARQUEE, TRUE, 0);
        if (!GetWindow(hwnd, GW_OWNER))
            SetForegroundWindow(hwnd);
    } else if (message == TDN_TIMER) {
        if (d.downloading)
            SendMessageW(hwnd, TDM_SET_PROGRESS_BAR_POS, WPARAM(d.work->percent.load()), 0);
        if (!d.work->done.exchange(false)) // une seule fois
            return S_OK;
        if (!d.work->error.empty()) {
            ShowMessage(hwnd, d, d.downloading ? L"La mise à jour n'a pas pu être téléchargée" : L"La recherche n'a pas abouti", d.work->error);
        } else if (d.downloading) {
            d.ready = true;
            SendMessageW(hwnd, TDM_CLICK_BUTTON, IDCANCEL, 0);
        } else {
            ShowFound(hwnd, d);
        }
    } else if (message == TDN_BUTTON_CLICKED) {
        if (wp == kInstall) {
            StartDownload(hwnd, d);
            return S_FALSE;
        }
        if (wp == kPage)
            ShellExecuteW(hwnd, L"open", (std::wstring(kSite) + d.product.repo + L"/releases/latest").c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    return S_OK;
}

Ready pending;
bool wanted = false;

void WatchLoop() {
    constexpr uint64_t kDay = 24 * 60 * 60;
    Watcher& w = TheWatcher();
    WaitForSingleObject(w.wake, 4000); // laisse l'application s'ouvrir
    for (;;) {
        const uint64_t now = Now(), checked = LoadNumber(w.repo, L"Checked", 0);
        // Une date dans le futur (horloge corrigée) ne doit pas bloquer la recherche.
        if (LoadNumber(w.repo, L"Daily", 1) && (now >= checked + kDay || checked > now)) {
            LoadSystemLibraries();
            Release release;
            const std::wstring error = FindLatest(w.repo, release);
            if (error.empty())
                Remember(w.repo, release);
            else if (error != kNoNetwork) // sans réseau, nouvel essai plus tard ; sinon GitHub a répondu : demain
                SaveNumber(w.repo, L"Checked", Now());
            Refresh();
        }
        WaitForSingleObject(w.wake, 30 * 60 * 1000);
    }
}

} // namespace

void Watch(HWND window, UINT message, const Product& product) {
    Watcher& w = TheWatcher();
    if (w.window)
        return;
    w.repo = product.repo;
    w.version = product.version;
    w.message = message;
    w.wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!w.wake)
        return;
    w.window = window;
    Refresh(); // ce qu'on savait déjà
    std::thread(WatchLoop).detach();
}

std::wstring Available() {
    Watcher& w = TheWatcher();
    std::lock_guard lock(w.mutex);
    return w.available;
}

bool Daily(const Product& product) {
    return LoadNumber(product.repo, L"Daily", 1) != 0;
}

void SetDaily(const Product& product, bool on) {
    SaveNumber(product.repo, L"Daily", on);
    Refresh();
    if (on && TheWatcher().wake)
        SetEvent(TheWatcher().wake);
}

void AddToMenu(HMENU menu, UINT check, UINT daily, const Product& product, bool enabled) {
    const std::wstring version = Available();
    AppendMenuW(menu, MF_STRING | (enabled ? 0 : MF_GRAYED), check,
                version.empty() ? L"Rechercher une mise à jour…" : (L"Installer la mise à jour " + version + L"…").c_str());
    AppendMenuW(menu, MF_STRING | (Daily(product) ? MF_CHECKED : 0), daily, L"Vérifier les mises à jour une fois par jour");
}

bool Check(HWND owner, const Product& product) {
    static bool open = false;
    if (open)
        return false;
    open = true;
    LoadSystemLibraries();
    pending.Drop();
    wanted = false;
    RemoveOld(product.repo);

    Dialog d;
    d.product = product;
    d.title = product.name;
    d.main = L"Recherche d'une mise à jour…";
    std::thread([work = d.work, repo = std::wstring(product.repo)] {
        work->error = FindLatest(repo, work->release);
        work->done = true;
    }).detach();
    TASKDIALOGCONFIG page = Page(d, owner && IsWindowVisible(owner) ? owner : nullptr);
    page.dwFlags |= TDF_SHOW_MARQUEE_PROGRESS_BAR | TDF_CALLBACK_TIMER;
    page.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    TaskDialogIndirect(&page, nullptr, nullptr, nullptr);
    d.work->cancel = true;
    if (d.ready)
        pending = std::exchange(d.work->ready, {});
    open = false;
    return d.ready;
}

void InstallOnExit() {
    wanted = pending.file != INVALID_HANDLE_VALUE;
}

void LaunchInstaller() {
    if (wanted) {
        // /relaunch : l'installateur rouvre l'application à la fin (voir packaging).
        std::wstring command = L"\"" + pending.path + L"\" /SILENT /NORESTART /relaunch=1 /DIR=\"" + OwnFolder() + L"\"";
        STARTUPINFOW start{sizeof(start)};
        PROCESS_INFORMATION process{};
        if (CreateProcessW(pending.path.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &start, &process)) {
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
            return; // Windows ferme le fichier avec le processus
        }
        MessageBoxW(nullptr, L"L'installateur n'a pas pu démarrer. L'application n'a pas été modifiée.", L"Mise à jour",
                    MB_ICONWARNING | MB_SETFOREGROUND);
    }
    pending.Drop();
}

} // namespace update
