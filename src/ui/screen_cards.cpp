#include "settings_state.h"
#include "update.h"
#include "library.h"
#include <filesystem>
#include <map>

// Dessin de la fenêtre de réglages : Direct2D et DirectWrite, comme Nid, Mue et Encre.
// Les ressources graphiques n'existent que tant que la fenêtre est ouverte : fermée, Plume
// ne garde que les lecteurs vidéo en mémoire.
namespace v0 {
std::vector<Card> cards;
std::vector<Hit> hits;
Action hoverAction = Action::None;
int hoverIndex = 0;
bool dark = false;
Theme theme{};

namespace {
ComPtr<ID2D1Factory> factory;
ComPtr<ID2D1HwndRenderTarget> target;
ComPtr<ID2D1SolidColorBrush> brush;
ComPtr<IDWriteFactory> write;
ComPtr<IDWriteTextFormat> titleFormat, bodyFormat, bodyBold, captionFormat, iconFormat;

constexpr float Pad = 24, Gap = 16, HeaderH = 84, CardHead = 58, CardFoot = 92, FooterH = 150;
// Le choix « Sur batterie » n'a de sens que sur un portable.
bool HasBattery() {
    static const bool has = [] {
        SYSTEM_POWER_STATUS power{};
        return GetSystemPowerStatus(&power) && power.BatteryFlag != 255 && !(power.BatteryFlag & 128);
    }();
    return has;
}
float FooterHeight() {
    return FooterH + (HasBattery() ? 44.f : 0.f);
}
constexpr float LibraryHead = 62, TileGap = 12, TileFoot = 64;

// Bibliothèque : une ligne de vidéos déjà préparées, paginée.
float libraryTop = 0, tileW = 0, thumbH = 0;
int tilesPerPage = 1, libraryPage = 0;
std::map<std::wstring, ComPtr<ID2D1Bitmap>> thumbnailBitmaps;

int LibraryPages() {
    return std::max(1, (int(prepared.size()) + tilesPerPage - 1) / tilesPerPage);
}

D2D1_COLOR_F Hex(UINT32 rgb, float a = 1.f) {
    return D2D1::ColorF(((rgb >> 16) & 255) / 255.f, ((rgb >> 8) & 255) / 255.f, (rgb & 255) / 255.f, a);
}
D2D1_RECT_F Rect(float l, float t, float r, float b) {
    return D2D1::RectF(l, t, r, b);
}
bool Contains(const D2D1_RECT_F& r, D2D1_POINT_2F p) {
    return p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom;
}
void Fill(const D2D1_RECT_F& r, float radius, D2D1_COLOR_F c) {
    brush->SetColor(c);
    target->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), brush.Get());
}
void Stroke(const D2D1_RECT_F& r, float radius, D2D1_COLOR_F c, float width = 1.f) {
    brush->SetColor(c);
    auto inset = Rect(r.left + width / 2, r.top + width / 2, r.right - width / 2, r.bottom - width / 2);
    target->DrawRoundedRectangle(D2D1::RoundedRect(inset, radius, radius), brush.Get(), width);
}
void Text(const std::wstring& s, IDWriteTextFormat* f, const D2D1_RECT_F& r, D2D1_COLOR_F c,
          DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING, bool wrap = false) {
    f->SetTextAlignment(align);
    f->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    ComPtr<IDWriteInlineObject> ellipsis;
    write->CreateEllipsisTrimmingSign(f, &ellipsis);
    f->SetTrimming(&trim, ellipsis.Get());
    brush->SetColor(c);
    target->DrawTextW(s.c_str(), UINT32(s.size()), f, r, brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
float TextWidth(const std::wstring& s, IDWriteTextFormat* f) {
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(write->CreateTextLayout(s.c_str(), UINT32(s.size()), f, 4000, 100, &layout)))
        return 0;
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    return m.widthIncludingTrailingWhitespace;
}
bool IsHovered(Action a, int index) {
    return hoverAction == a && hoverIndex == index;
}
// Bouton : principal (plein, accentué) ou secondaire (contour).
void Button(const D2D1_RECT_F& r, const std::wstring& label, Action a, int index, bool primary, bool enabled = true,
            const wchar_t* icon = nullptr) {
    hits.push_back({r, a, index, enabled});
    bool hot = enabled && IsHovered(a, index);
    if (primary) {
        Fill(r, 8, !enabled ? theme.hover : hot ? theme.accentHover : theme.accent);
    } else {
        Fill(r, 8, hot ? theme.hover : theme.surface);
        Stroke(r, 8, theme.border);
    }
    D2D1_COLOR_F ink = !enabled ? theme.faint : primary ? theme.accentInk : theme.ink;
    float w = TextWidth(label, bodyBold.Get()) + (icon ? 24 : 0);
    float x = (r.left + r.right - w) / 2;
    if (icon) {
        Text(icon, iconFormat.Get(), Rect(x, r.top, x + 18, r.bottom), ink);
        x += 24;
    }
    Text(label, bodyBold.Get(), Rect(x, r.top, r.right, r.bottom), ink);
}
// Choix segmenté : deux options côte à côte, celle qui est active est mise en avant.
void Segmented(float x, float y, const std::wstring& title, const std::wstring& a, const std::wstring& b,
               bool firstActive, Action action) {
    Text(title, bodyFormat.Get(), Rect(x, y, x + 200, y + 36), theme.muted);
    float left = x + 200, wa = TextWidth(a, bodyFormat.Get()) + 32, wb = TextWidth(b, bodyFormat.Get()) + 32;
    auto whole = Rect(left, y, left + wa + wb + 8, y + 36);
    Fill(whole, 10, theme.hover);
    auto ra = Rect(left + 4, y + 4, left + 4 + wa, y + 32), rb = Rect(ra.right, y + 4, ra.right + wb, y + 32);
    for (int i = 0; i < 2; ++i) {
        const auto& r = i == 0 ? ra : rb;
        bool on = (i == 0) == firstActive;
        hits.push_back({r, action, i == 0 ? 1 : 0, true});
        if (on) {
            Fill(r, 7, theme.surface);
            Stroke(r, 7, theme.border);
        } else if (IsHovered(action, i == 0 ? 1 : 0)) {
            Fill(r, 7, Hex(dark ? 0xFFFFFF : 0x000000, 0.04f));
        }
        Text(i == 0 ? a : b, on ? bodyBold.Get() : bodyFormat.Get(), r, on ? theme.ink : theme.muted,
             DWRITE_TEXT_ALIGNMENT_CENTER);
    }
}
bool SystemDark() {
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    return light == 0;
}
void CreateGraphics() {
    if (!factory)
        Check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()), L"Direct2D");
    if (!write) {
        Check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                  reinterpret_cast<IUnknown**>(write.GetAddressOf())),
              L"DirectWrite");
        auto format = [&](const wchar_t* family, float size, DWRITE_FONT_WEIGHT weight,
                          ComPtr<IDWriteTextFormat>& out) {
            if (FAILED(write->CreateTextFormat(family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                               DWRITE_FONT_STRETCH_NORMAL, size, L"fr-FR", &out)))
                write->CreateTextFormat(L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                        DWRITE_FONT_STRETCH_NORMAL, size, L"fr-FR", &out);
            out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        };
        format(L"Segoe UI Variable Display", 24, DWRITE_FONT_WEIGHT_SEMI_BOLD, titleFormat);
        format(L"Segoe UI Variable Text", 14, DWRITE_FONT_WEIGHT_NORMAL, bodyFormat);
        format(L"Segoe UI Variable Text", 14, DWRITE_FONT_WEIGHT_SEMI_BOLD, bodyBold);
        format(L"Segoe UI Variable Text", 12.5f, DWRITE_FONT_WEIGHT_NORMAL, captionFormat);
        BOOL exists = FALSE;
        UINT32 index = 0;
        ComPtr<IDWriteFontCollection> fonts;
        write->GetSystemFontCollection(&fonts);
        fonts->FindFamilyName(L"Segoe Fluent Icons", &index, &exists);
        format(exists ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets", 14, DWRITE_FONT_WEIGHT_NORMAL, iconFormat);
    }
    if (!target) {
        RECT rc{};
        GetClientRect(panel, &rc);
        auto props = D2D1::RenderTargetProperties();
        props.dpiX = props.dpiY = float(dpi);
        Check(factory->CreateHwndRenderTarget(props, D2D1::HwndRenderTargetProperties(
                                                         panel, D2D1::SizeU(UINT(rc.right), UINT(rc.bottom))),
                                              &target),
              L"Surface de dessin");
        target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
        target->CreateSolidColorBrush(theme.ink, &brush);
    }
}
void Thumbnail(const std::wstring& path, const D2D1_RECT_F& r) {
    auto& bitmap = thumbnailBitmaps[path];
    if (!bitmap) {
        Pixels pixels;
        if (GetThumbnail(path, pixels))
            target->CreateBitmap(D2D1::SizeU(pixels.width, pixels.height), pixels.data.data(), pixels.width * 4,
                                 D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                                                          D2D1_ALPHA_MODE_IGNORE)),
                                 &bitmap);
    }
    Fill(r, 6, theme.previewBg);
    if (!bitmap)
        return;
    // Recadrée au centre, sans déformation.
    auto size = bitmap->GetSize();
    float w = r.right - r.left, h = r.bottom - r.top, scale = std::max(w / size.width, h / size.height);
    float cw = w / scale, ch = h / scale;
    auto from = Rect((size.width - cw) / 2, (size.height - ch) / 2, (size.width + cw) / 2, (size.height + ch) / 2);
    target->DrawBitmap(bitmap.Get(), r, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, from);
}
void PaintLibrary(float width) {
    if (prepared.empty())
        return;
    libraryPage = std::clamp(libraryPage, 0, LibraryPages() - 1);
    float top = libraryTop;
    Text(L"Vidéos préparées", bodyBold.Get(), Rect(Pad, top, width - Pad, top + 28), theme.ink);
    float tx = Pad + TextWidth(L"Vidéos préparées", bodyBold.Get()) + 10;
    Text(std::to_wstring(prepared.size()) + L" · choisissez l’écran, le changement est immédiat",
         captionFormat.Get(), Rect(tx, top, width - Pad - 130, top + 28), theme.muted);
    if (LibraryPages() > 1) {
        float right = width - Pad;
        Button(Rect(right - 32, top, right, top + 28), L"", Action::LibraryPage, 1, false,
               libraryPage + 1 < LibraryPages(), L"\xE76C");
        Text(std::to_wstring(libraryPage + 1) + L" / " + std::to_wstring(LibraryPages()), captionFormat.Get(),
             Rect(right - 84, top, right - 32, top + 28), theme.muted, DWRITE_TEXT_ALIGNMENT_CENTER);
        Button(Rect(right - 116, top, right - 84, top + 28), L"", Action::LibraryPage, -1, false, libraryPage > 0,
               L"\xE76B");
    }
    int first = libraryPage * tilesPerPage;
    for (int i = first; i < std::min(first + tilesPerPage, int(prepared.size())); ++i) {
        const auto& item = prepared[size_t(i)];
        float x = Pad + float(i - first) * (tileW + TileGap), y = top + 36;
        auto tile = Rect(x, y, x + tileW, y + 8 + thumbH + TileFoot);
        Fill(tile, 10, theme.surface);
        Stroke(tile, 10, theme.border);
        if (thumbH > 0)
            Thumbnail(item.path, Rect(x + 8, y + 8, x + tileW - 8, y + 8 + thumbH));
        // Deux préparations d'une même vidéo ne diffèrent que par leur cadence : on la précise alors.
        bool twins = !item.source.empty() &&
                     std::count_if(prepared.begin(), prepared.end(),
                                   [&](const Prepared& p) { return p.source == item.source; }) > 1;
        float ny = y + 8 + thumbH + 4;
        Text((twins ? (item.fps ? L"30 i/s · " : L"Origine · ") : L"") + item.Name(), captionFormat.Get(),
             Rect(x + 10, ny, x + tileW - 34, ny + 20), theme.ink);
        auto bin = Rect(x + tileW - 30, ny - 1, x + tileW - 8, ny + 21);
        hits.push_back({bin, Action::DeletePrepared, i, !importing});
        bool hot = !importing && IsHovered(Action::DeletePrepared, i);
        if (hot)
            Fill(bin, 5, theme.hover);
        Text(L"\xE74D", iconFormat.Get(), bin, hot ? theme.ink : importing ? theme.faint : theme.muted,
             DWRITE_TEXT_ALIGNMENT_CENTER);
        int count = int(std::min<size_t>(displays.size(), MaxScreens));
        float bw = (tileW - 16 - float(count - 1) * 6) / float(std::max(1, count)), by = ny + 24;
        for (int s = 0; s < count; ++s) {
            float bx = x + 8 + float(s) * (bw + 6);
            auto r = Rect(bx, by, bx + bw, by + 28);
            bool on = item.On(displays[size_t(s)].device), enabled = !importing;
            int index = i * MaxScreens + s;
            hits.push_back({r, Action::UsePrepared, index, enabled && !on});
            Fill(r, 7,
                 on ? theme.accent : enabled && IsHovered(Action::UsePrepared, index) ? theme.hover : theme.surface);
            if (!on)
                Stroke(r, 7, theme.border);
            std::wstring number = std::to_wstring(s + 1);
            Text(count <= 2 ? L"Écran " + number : number, captionFormat.Get(), r,
                 on ? theme.accentInk : enabled ? theme.ink : theme.faint, DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }
}
float Dip(int px) {
    return px * 96.f / float(dpi);
}
int Px(float dip) {
    return int(std::lround(dip * float(dpi) / 96.f));
}
} // namespace

void TurnLibraryPage(int step) {
    int page = std::clamp(libraryPage + step, 0, LibraryPages() - 1);
    if (page != libraryPage && panel) {
        libraryPage = page;
        InvalidateRect(panel, nullptr, FALSE);
    }
}

void ApplyTheme() {
    dark = SystemDark();
    if (dark)
        theme = {Hex(0x14171D), Hex(0x1C2028), Hex(0x272C37), Hex(0x2E3440), Hex(0xE9EDF3), Hex(0xA0A9B8),
                 Hex(0x6B7586), Hex(0x5B8CFF), Hex(0x7AA2FF), Hex(0xFFFFFF), Hex(0x5B8CFF, 0.18f), Hex(0x3CC486),
                 Hex(0x0E1014)};
    else
        theme = {Hex(0xF4F6FA), Hex(0xFFFFFF), Hex(0xEEF2F8), Hex(0xDCE3EE), Hex(0x1D2737), Hex(0x5F6B7E),
                 Hex(0x98A3B5), Hex(0x2D68DC), Hex(0x2558BE), Hex(0xFFFFFF), Hex(0x2D68DC, 0.12f), Hex(0x1A8F5A),
                 Hex(0x161D2A)};
    if (panel) {
        BOOL useDark = dark;
        DwmSetWindowAttribute(panel, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &useDark, sizeof(useDark));
        for (const auto& card : cards)
            InvalidateRect(card.window, nullptr, FALSE);
    }
}

void DiscardGraphics() {
    thumbnailBitmaps.clear();
    brush.Reset();
    target.Reset();
    titleFormat.Reset();
    bodyFormat.Reset();
    bodyBold.Reset();
    captionFormat.Reset();
    iconFormat.Reset();
    write.Reset();
    factory.Reset();
}

void ReleasePreviews() {
    auto clear = [](State& t) {
        std::lock_guard lock(t.previewMutex);
        t.preview = {};
        t.previewFrames = 0;
    };
    clear(*application);
    for (auto& child : application->children)
        clear(*child);
}
void BindPreviews() {
    for (const auto& card : cards)
        if (auto t = Target(card.device)) {
            std::lock_guard lock(t->previewMutex);
            if (t->preview.window != card.window) {
                t->preview = {};
                t->preview.window = card.window;
                t->previewFrames = 0;
            }
        }
}

// Aperçu d'un écran : le lecteur y présente directement ses images (sans second décodage).
// Tant qu'aucune image n'est arrivée, on y dessine une invitation.
LRESULT CALLBACK PreviewProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_ERASEBKGND)
        return 1;
    if (msg == WM_SETCURSOR) {
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        return TRUE;
    }
    if (msg == WM_LBUTTONUP) {
        for (size_t i = 0; i < cards.size(); ++i)
            if (cards[i].window == hwnd && !importing && i < displays.size()) {
                try {
                    ChooseV0Screen(displays[i]);
                } catch (Failure f) {
                    Error(f);
                }
            }
        return 0;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT r{};
        GetClientRect(hwnd, &r);
        State* t = nullptr;
        for (const auto& card : cards)
            if (card.window == hwnd)
                t = Target(card.device);
        if (!t || !t->previewFrames) {
            auto c = theme.previewBg;
            HBRUSH fill = CreateSolidBrush(RGB(BYTE(c.r * 255), BYTE(c.g * 255), BYTE(c.b * 255)));
            FillRect(dc, &r, fill);
            DeleteObject(fill);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(170, 180, 198));
            HFONT font = CreateFontW(-MulDiv(14, int(dpi), 96), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                     DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
            auto old = SelectObject(dc, font);
            const wchar_t* text = t && !t->options.video.empty() ? L"Chargement de l’aperçu…"
                                                                 : L"Cliquez ou glissez une vidéo ici";
            DrawTextW(dc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dc, old);
            DeleteObject(font);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

// Place les cartes (trois par ligne au plus) et dimensionne la fenêtre.
void BuildCards() {
    ReleasePreviews();
    for (auto& card : cards)
        DestroyWindow(card.window);
    cards.clear();
    WNDCLASSW wc{};
    wc.lpfnWndProc = PreviewProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"Plume.Preview";
    RegisterClassW(&wc);
    int count = std::max(1, int(displays.size()));
    int columns = std::min(3, count);
    float cardW = columns == 1 ? 560.f : columns == 2 ? 380.f : 320.f;
    float previewH = std::round((cardW - 24) * 9 / 16);
    float cardH = CardHead + previewH + CardFoot;
    int rows = (count + columns - 1) / columns;
    float width = Pad * 2 + columns * cardW + (columns - 1) * Gap;
    float height = HeaderH + rows * cardH + (rows - 1) * Gap + FooterHeight();
    if (!prepared.empty()) {
        float content = width - Pad * 2;
        tilesPerPage = std::max(1, int((content + TileGap) / (170 + TileGap)));
        tileW = (content - float(tilesPerPage - 1) * TileGap) / float(tilesPerPage);
        thumbH = std::round((tileW - 16) * 9 / 16);
        libraryTop = height - FooterHeight() + 18;
        // Sur un petit écran, la liste perd ses vignettes plutôt que de déborder.
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(MonitorFromWindow(panel, MONITOR_DEFAULTTOPRIMARY), &mi);
        float room = Dip(mi.rcWork.bottom - mi.rcWork.top) - 40;
        if (height + LibraryHead + 8 + thumbH + TileFoot > room)
            thumbH = 0;
        height += LibraryHead + 8 + thumbH + TileFoot;
    }
    RECT client{0, 0, Px(width), Px(height)};
    AdjustWindowRectExForDpi(&client, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE, 0, dpi);
    SetWindowPos(panel, nullptr, 0, 0, client.right - client.left, client.bottom - client.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    for (size_t i = 0; i < displays.size(); ++i) {
        float x = Pad + float(int(i) % columns) * (cardW + Gap), y = HeaderH + float(int(i) / columns) * (cardH + Gap);
        Card card;
        card.device = displays[i].device;
        card.bounds = Rect(x, y, x + cardW, y + cardH);
        card.preview = Rect(x + 12, y + CardHead, x + cardW - 12, y + CardHead + previewH);
        card.window = CreateWindowExW(0, wc.lpszClassName, L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
                                      Px(card.preview.left), Px(card.preview.top),
                                      Px(card.preview.right) - Px(card.preview.left),
                                      Px(card.preview.bottom) - Px(card.preview.top), panel, nullptr,
                                      wc.hInstance, nullptr);
        cards.push_back(card);
    }
    if (target) {
        RECT rc{};
        GetClientRect(panel, &rc);
        target->Resize(D2D1::SizeU(UINT(rc.right), UINT(rc.bottom)));
    }
    BindPreviews();
    InvalidateRect(panel, nullptr, FALSE);
}

const Hit* HitAt(D2D1_POINT_2F p) {
    for (auto it = hits.rbegin(); it != hits.rend(); ++it)
        if (Contains(it->rect, p))
            return &*it;
    return nullptr;
}

D2D1_POINT_2F PanelPoint(LPARAM l) {
    return D2D1::Point2F(Dip(GET_X_LPARAM(l)), Dip(GET_Y_LPARAM(l)));
}

void PaintPanel() {
    PAINTSTRUCT ps;
    BeginPaint(panel, &ps);
    try {
        CreateGraphics();
    } catch (Failure) {
        EndPaint(panel, &ps);
        return;
    }
    hits.clear();
    hits.reserve(64);
    target->BeginDraw();
    target->SetTransform(D2D1::Matrix3x2F::Identity());
    target->Clear(theme.bg);
    RECT rc{};
    GetClientRect(panel, &rc);
    float width = Dip(rc.right), height = Dip(rc.bottom);

    // En-tête
    Text(L"Plume", titleFormat.Get(), Rect(Pad, 18, width / 2, 50), theme.ink);
    float right = width - Pad;
    Button(Rect(right - 40, 22, right, 58), L"", Action::More, 0, false, true, L"\xE712");
    bool paused = application->manualPause;
    std::wstring pauseLabel = paused ? L"Reprendre" : L"Pause";
    float pw = TextWidth(pauseLabel, bodyBold.Get()) + 58;
    Button(Rect(right - 48 - pw, 22, right - 48, 58), pauseLabel, Action::Pause, 0, false, true,
           paused ? L"\xE768" : L"\xE769");
    float end = right - 56 - pw;
    if (displays.size() > 1) {
        bool any = std::any_of(displays.begin(), displays.end(), [](const Screen& s) {
            auto t = Target(s.device);
            return t && !t->options.video.empty();
        });
        float sw = TextWidth(L"Échanger", bodyBold.Get()) + 58;
        Button(Rect(end - sw, 22, end, 58), L"Échanger", Action::Swap, 0, false, any && !importing, L"\xE8AB");
        end -= sw + 8;
    }
    if (const std::wstring version = update::Available(); !version.empty()) {
        std::wstring label = L"Mise à jour " + version;
        if (end - TextWidth(label, bodyBold.Get()) - 58 < Pad + 120)
            label = L"Mise à jour";
        const float left = end - TextWidth(label, bodyBold.Get()) - 58;
        Button(Rect(left, 22, end, 58), label, Action::Update, 0, true, !importing, L"\xE896");
        end = left - 8;
    }
    const float room = std::min(width - 300, end - 4);
    std::wstring subtitle = L"Un fond animé par écran. Fermer cette fenêtre laisse vos fonds actifs.";
    if (Pad + TextWidth(subtitle, bodyFormat.Get()) > room)
        subtitle = L"Un fond animé par écran.";
    Text(subtitle, bodyFormat.Get(), Rect(Pad, 50, room, 72), theme.muted);

    // Cartes des écrans
    for (size_t i = 0; i < cards.size() && i < displays.size(); ++i) {
        const auto& card = cards[i];
        const auto& b = card.bounds;
        const auto& s = displays[i];
        State* t = Target(card.device);
        bool hasVideo = t && !t->options.video.empty();
        bool preparing = importing && importing->device == card.device;
        Fill(b, 12, theme.surface);
        Stroke(b, 12, preparing ? theme.accent : theme.border, preparing ? 1.5f : 1.f);
        std::wstring name = L"Écran " + std::to_wstring(i + 1);
        Text(name, bodyBold.Get(), Rect(b.left + 16, b.top + 12, b.right - 16, b.top + 32), theme.ink);
        float nx = b.left + 16 + TextWidth(name, bodyBold.Get()) + 8;
        if (s.primary) {
            float cw = TextWidth(L"Principal", captionFormat.Get()) + 16;
            Fill(Rect(nx, b.top + 13, nx + cw, b.top + 31), 9, theme.accentSoft);
            Text(L"Principal", captionFormat.Get(), Rect(nx, b.top + 13, nx + cw, b.top + 31), theme.accent,
                 DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        Text(std::to_wstring(s.rect.right - s.rect.left) + L" × " + std::to_wstring(s.rect.bottom - s.rect.top),
             captionFormat.Get(), Rect(b.left + 16, b.top + 32, b.right - 16, b.top + 50), theme.muted);
        // État : pastille colorée + libellé, à droite
        std::wstring stateText;
        D2D1_COLOR_F dot = theme.faint;
        if (preparing) {
            stateText = L"Préparation " + std::to_wstring(importing->lastPercent) + L" %";
            dot = theme.accent;
        } else if (hasVideo && (t->pause || application->manualPause)) {
            stateText = std::wstring(L"En pause") + t->pauseReason;
            dot = theme.muted;
        } else if (hasVideo) {
            stateText = L"Lecture";
            dot = theme.success;
        } else {
            stateText = L"Sans vidéo";
        }
        float sw = TextWidth(stateText, captionFormat.Get());
        Text(stateText, captionFormat.Get(), Rect(b.right - 16 - sw, b.top + 12, b.right - 16, b.top + 32),
             theme.muted);
        brush->SetColor(dot);
        target->FillEllipse(D2D1::Ellipse(D2D1::Point2F(b.right - 24 - sw, b.top + 22), 4, 4), brush.Get());

        // Sous l'aperçu : fichier, puis actions ou progression
        float y = card.preview.bottom + 10;
        std::wstring file = hasVideo ? std::filesystem::path(t->options.source.empty() ? t->options.video
                                                                                       : t->options.source)
                                           .filename()
                                           .wstring()
                                     : L"Aucune vidéo sur cet écran";
        Text(file, captionFormat.Get(), Rect(b.left + 16, y, b.right - 16, y + 20),
             hasVideo ? theme.muted : theme.faint);
        float by = y + 28, bh = 36;
        if (preparing) {
            auto bar = Rect(b.left + 16, by + 4, b.right - 132, by + 10);
            Fill(bar, 3, theme.hover);
            float ratio = std::clamp(importing->lastPercent / 100.f, 0.f, 1.f);
            if (ratio > 0)
                Fill(Rect(bar.left, bar.top, bar.left + (bar.right - bar.left) * ratio, bar.bottom), 3, theme.accent);
            Text(progressDetail, captionFormat.Get(), Rect(b.left + 16, by + 14, b.right - 132, by + bh),
                 theme.muted);
            Button(Rect(b.right - 120, by, b.right - 16, by + bh), L"Annuler", Action::Cancel, int(i), false);
        } else {
            float half = (b.right - b.left - 32 - 10) / 2;
            bool busy = !!importing;
            Button(Rect(b.left + 16, by, hasVideo ? b.left + 16 + half : b.right - 16, by + bh),
                   hasVideo ? L"Changer la vidéo" : L"Choisir une vidéo", Action::Choose, int(i), true, !busy,
                   L"\xE8B9");
            if (hasVideo)
                Button(Rect(b.right - 16 - half, by, b.right - 16, by + bh), L"Retirer", Action::Remove, int(i),
                       false, !busy);
        }
    }

    PaintLibrary(width);

    // Réglages communs et message
    float fy = height - FooterHeight() + 18;
    brush->SetColor(theme.border);
    target->DrawLine(D2D1::Point2F(Pad, fy - 8), D2D1::Point2F(width - Pad, fy - 8), brush.Get(), 1);
    Segmented(Pad, fy + 4, L"Cadrage", L"Remplir l’écran", L"Vidéo entière", application->options.fill,
              Action::Fill);
    Segmented(Pad, fy + 48, L"Préparation des vidéos", L"30 images/s, plus économe", L"Cadence d’origine",
              application->options.importFps != 0, Action::ImportRate);
    if (HasBattery()) {
        Segmented(Pad, fy + 92, L"Sur batterie", L"Mettre en pause", L"Continuer", application->options.battery,
                  Action::Battery);
        fy += 44;
    }
    Text(message, captionFormat.Get(), Rect(Pad, fy + 92, width - Pad, height - 8), theme.muted,
         DWRITE_TEXT_ALIGNMENT_LEADING, true);

    HRESULT hr = target->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        thumbnailBitmaps.clear();
        brush.Reset();
        target.Reset();
        InvalidateRect(panel, nullptr, FALSE);
    }
    EndPaint(panel, &ps);
}
} // namespace v0
