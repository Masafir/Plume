#include "library.h"
#include "../video/bounded_mp4.h"
#include <filesystem>
#include <map>
#include <set>
#include <shobjidl.h>

namespace v0 {
std::vector<Prepared> prepared;
namespace {
std::filesystem::path Cache() {
    return std::filesystem::path(application->options.ini).parent_path() / L"cache";
}
std::wstring Index() {
    return (Cache() / L"library.ini").wstring();
}
UINT64 Join(DWORD high, DWORD low) {
    return (UINT64(high) << 32) | low;
}
bool Fingerprint(const std::wstring& path, UINT64& size, UINT64& modified) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data))
        return false;
    size = Join(data.nFileSizeHigh, data.nFileSizeLow);
    modified = Join(data.ftLastWriteTime.dwHighDateTime, data.ftLastWriteTime.dwLowDateTime);
    return true;
}
std::wstring Read(const std::wstring& section, const wchar_t* key) {
    std::vector<wchar_t> value(32768);
    GetPrivateProfileStringW(section.c_str(), key, L"", value.data(), DWORD(value.size()), Index().c_str());
    return value.data();
}
void Write(const Prepared& item) {
    auto index = Index();
    CreateUnicodeIni(index);
    auto section = std::filesystem::path(item.path).filename().wstring();
    auto set = [&](const wchar_t* key, const std::wstring& value) {
        WritePrivateProfileStringW(section.c_str(), key, value.c_str(), index.c_str());
    };
    set(L"source", item.source);
    set(L"size", std::to_wstring(item.size));
    set(L"modified", std::to_wstring(item.modified));
    set(L"fps", std::to_wstring(item.fps));
}
// Les versions précédentes ne notaient pas l'origine d'une préparation, mais FFmpeg l'écrit dans son journal.
std::wstring SourceFromLog(const std::wstring& log) {
    Handle file;
    file.value = CreateFileW(log.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file.value == INVALID_HANDLE_VALUE)
        return {};
    std::string text(65536, '\0');
    DWORD read = 0;
    if (!ReadFile(file.value, text.data(), DWORD(text.size()), &read, nullptr))
        return {};
    text.resize(read);
    const std::string before = " from '";
    auto start = text.find("Input #0");
    if (start != std::string::npos)
        start = text.find(before, start);
    if (start == std::string::npos)
        return {};
    start += before.size();
    auto end = text.find("':", start);
    if (end == std::string::npos)
        return {};
    int length = MultiByteToWideChar(CP_UTF8, 0, text.data() + start, int(end - start), nullptr, 0);
    std::wstring result(size_t(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data() + start, int(end - start), result.data(), length);
    return result;
}
bool Same(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}
std::vector<Prepared> Scan() {
    static std::set<std::wstring> rejected; // fichiers illisibles : inutile de les relire à chaque fois
    std::vector<Prepared> all;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(Cache(), ec)) {
        if (entry.path().extension() != L".mp4" || (importing && Same(importing->output, entry.path().wstring())))
            continue;
        Prepared item;
        item.path = entry.path().wstring();
        UINT64 bytes = 0;
        if (rejected.contains(item.path) || !Fingerprint(item.path, bytes, item.created))
            continue;
        auto section = entry.path().filename().wstring();
        auto fps = Read(section, L"fps");
        if (!fps.empty()) {
            item.source = Read(section, L"source");
            item.size = _wcstoui64(Read(section, L"size").c_str(), nullptr, 10);
            item.modified = _wcstoui64(Read(section, L"modified").c_str(), nullptr, 10);
            item.fps = fps == L"0" ? 0 : 30;
        } else {
            try {
                BoundedMp4 valid(item.path, 4);
                item.fps = std::abs(valid.FrameRate() - 30) < 0.01 ? 30 : 0;
            } catch (Failure) {
                rejected.insert(item.path);
                continue;
            }
            item.source = SourceFromLog(item.path + L".log");
            // Une source modifiée depuis la préparation ne doit pas être confondue avec l'ancienne.
            if (!Fingerprint(item.source, item.size, item.modified) || item.modified > item.created)
                item.size = item.modified = 0;
            Write(item);
        }
        all.push_back(std::move(item));
    }
    std::sort(all.begin(), all.end(), [](const Prepared& a, const Prepared& b) { return a.created > b.created; });
    return all;
}

// Les vignettes viennent de l'Explorateur, dans un fil séparé : une vidéo 4K peut prendre plus d'une seconde.
struct Thumbnails {
    std::mutex mutex;
    HWND window = nullptr;
    bool running = false;
    std::vector<std::wstring> queue;
    std::map<std::wstring, Pixels> ready; // image vide : demandée, ou impossible à obtenir
};
std::shared_ptr<Thumbnails> thumbnails = std::make_shared<Thumbnails>();

Pixels Extract(const std::wstring& path) {
    Pixels result;
    ComPtr<IShellItemImageFactory> factory;
    HBITMAP bitmap = nullptr;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->GetImage({320, 180}, SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK, &bitmap)))
        return result;
    BITMAP info{};
    GetObjectW(bitmap, sizeof(info), &info);
    BITMAPINFO format{};
    format.bmiHeader.biSize = sizeof(format.bmiHeader);
    format.bmiHeader.biWidth = info.bmWidth;
    format.bmiHeader.biHeight = -info.bmHeight;
    format.bmiHeader.biPlanes = 1;
    format.bmiHeader.biBitCount = 32;
    format.bmiHeader.biCompression = BI_RGB;
    result.data.resize(size_t(info.bmWidth) * size_t(info.bmHeight) * 4);
    HDC dc = GetDC(nullptr);
    if (GetDIBits(dc, bitmap, 0, UINT(info.bmHeight), result.data.data(), &format, DIB_RGB_COLORS)) {
        result.width = UINT(info.bmWidth);
        result.height = UINT(info.bmHeight);
    }
    ReleaseDC(nullptr, dc);
    DeleteObject(bitmap);
    return result;
}
void ThumbnailWorker(std::shared_ptr<Thumbnails> shared) {
    HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    for (;;) {
        std::wstring path;
        {
            std::lock_guard lock(shared->mutex);
            if (shared->queue.empty()) {
                shared->running = false;
                break;
            }
            path = shared->queue.front();
            shared->queue.erase(shared->queue.begin());
        }
        Pixels pixels;
        try {
            pixels = Extract(path);
        } catch (...) {
            pixels = {};
        }
        std::lock_guard lock(shared->mutex);
        if (shared->window) {
            shared->ready[path] = std::move(pixels);
            PostMessageW(shared->window, ThumbnailMessage, 0, 0);
        }
    }
    if (SUCCEEDED(com))
        CoUninitialize();
}
} // namespace

std::wstring Prepared::Name() const {
    return std::filesystem::path(source.empty() ? path : source).stem().wstring();
}
bool Prepared::On(const std::wstring& device) const {
    auto t = Target(device);
    return t && std::any_of(copies.begin(), copies.end(),
                            [&](const std::wstring& copy) { return Same(copy, t->options.video); });
}
bool Prepared::InUse() const {
    auto uses = [&](const std::wstring& video) {
        return std::any_of(copies.begin(), copies.end(), [&](const std::wstring& copy) { return Same(copy, video); });
    };
    if (uses(application->options.video))
        return true;
    for (auto& child : application->children)
        if (uses(child->options.video))
            return true;
    std::vector<wchar_t> keys(32768);
    GetPrivateProfileStringW(L"screens", nullptr, L"", keys.data(), DWORD(keys.size()),
                             application->options.ini.c_str());
    for (const wchar_t* key = keys.data(); *key; key += wcslen(key) + 1)
        if (uses(ReadSetting(L"screens", key)))
            return true;
    return false;
}
UINT64 DeletePrepared(const Prepared& item) {
    UINT64 freed = 0;
    for (const auto& copy : item.copies) {
        UINT64 size = 0, modified = 0;
        Fingerprint(copy, size, modified);
        if (!DeleteFileW(copy.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND)
            throw Failure{HRESULT_FROM_WIN32(GetLastError()), L"Suppression de la vidéo préparée impossible"};
        freed += size;
        DeleteFileW((copy + L".log").c_str());
        DeleteFileW((copy + L".progress").c_str());
        WritePrivateProfileStringW(std::filesystem::path(copy).filename().c_str(), nullptr, nullptr, Index().c_str());
    }
    return freed;
}

void RefreshLibrary() {
    bool wasEmpty = prepared.empty();
    prepared.clear();
    for (auto& item : Scan()) {
        auto known = std::find_if(prepared.begin(), prepared.end(), [&](const Prepared& p) {
            return item.modified && p.fps == item.fps && p.size == item.size && p.modified == item.modified;
        });
        if (known != prepared.end()) {
            known->copies.push_back(item.path);
            continue;
        }
        item.copies = {item.path};
        prepared.push_back(std::move(item));
    }
    RefreshSettings(wasEmpty != prepared.empty()); // La section apparaît ou disparaît : nouvelle mise en page.
}
void RegisterPrepared(const std::wstring& output, const std::wstring& source, UINT fps) {
    Prepared item;
    item.path = output;
    item.source = source;
    item.fps = fps;
    Fingerprint(source, item.size, item.modified);
    Write(item);
}
std::wstring FindPrepared(const std::wstring& source, UINT fps) {
    UINT64 size = 0, modified = 0;
    if (!Fingerprint(source, size, modified))
        return {};
    // Taille et date à 100 ns près suffisent : un original renommé ou déplacé reste reconnu.
    for (const auto& item : Scan())
        if (item.fps == fps && item.size == size && item.modified == modified) {
            try {
                BoundedMp4 valid(item.path, 4);
                return item.path;
            } catch (Failure) {
                // Copie abîmée : on cherche la suivante, sinon la vidéo sera préparée à nouveau.
            }
        }
    return {};
}

bool GetThumbnail(const std::wstring& path, Pixels& pixels) {
    std::lock_guard lock(thumbnails->mutex);
    thumbnails->window = panel;
    auto [found, added] = thumbnails->ready.try_emplace(path);
    if (added) {
        thumbnails->queue.push_back(path);
        if (!thumbnails->running) {
            thumbnails->running = true;
            std::thread(ThumbnailWorker, thumbnails).detach();
        }
    }
    if (!found->second.width)
        return false;
    pixels = std::move(found->second); // La surface de dessin en garde la seule copie…
    thumbnails->ready.erase(found);    // …redemandée si elle est recréée.
    return true;
}
void ReleaseThumbnails() {
    std::lock_guard lock(thumbnails->mutex);
    thumbnails->window = nullptr;
    thumbnails->queue.clear();
    thumbnails->ready.clear();
}
} // namespace v0
