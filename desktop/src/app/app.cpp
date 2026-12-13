// Window, resources, settings, input and drawing helpers.
#include "app.hpp"

#include "assets_gen.hpp"
#include "embedded.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <ranges>

namespace hd::ui {

namespace fs = std::filesystem;

inline constexpr std::array<int, 4> jump_options{1000, 1500, 2000, 3000};

Color color_of(CardColor c) {
    switch (c) {
    case CardColor::Red: return {215, 38, 35, 255};
    case CardColor::Green: return {30, 150, 70, 255};
    case CardColor::Blue: return {30, 90, 200, 255};
    case CardColor::Yellow: return {245, 200, 30, 255};
    case CardColor::Wild: return {60, 60, 60, 255};
    }
    return black;
}

std::vector<Box> Layout::neutral(int n) const {
    std::vector<Box> out;
    float x0 = cx + cw + 40;
    for (int i = 0; i < n; ++i) out.push_back({x0 + static_cast<float>(i) * fw * 0.7f, cy - fh / 2, fw, fh});
    return out;
}

// ── settings ────────────────────────────────────────────────────────────────

namespace {

fs::path settings_path() {
    fs::path dir;
#ifdef _WIN32
    if (const char* appdata = std::getenv("APPDATA")) dir = appdata;
#else
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg)
        dir = xdg;
    else if (const char* home = std::getenv("HOME"))
        dir = fs::path(home) / ".config";
#endif
    if (dir.empty()) dir = ".";
    return dir / "hotdeath" / "settings.txt";
}

std::string trim(std::string_view s) {
    auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string_view::npos) return "";
    auto e = s.find_last_not_of(" \t\r\n");
    return std::string(s.substr(b, e - b + 1));
}

int to_int(const std::string& s, int fallback) {
    try {
        return std::stoi(s);
    } catch (...) {
        return fallback;
    }
}

} // namespace

// Reads `key=value` lines; anything missing keeps its default.
Settings Settings::load() {
    Settings s;
    std::ifstream in(settings_path());
    std::string line;
    while (std::getline(in, line)) {
        auto i = line.find('=');
        if (i == std::string::npos) continue;
        std::string k = trim(std::string_view(line).substr(0, i));
        std::string v = trim(std::string_view(line).substr(i + 1));
        if (k == "name") s.name = v.empty() ? "Player" : v.substr(0, 24);
        else if (k == "skill") s.skill = std::clamp(to_int(v, 1), 0, 2);
        else if (k == "speed") s.speed = std::clamp(to_int(v, 1), 0, 4);
        else if (k == "elimination") s.elimination = v == "true";
        else if (k == "face_up") s.face_up = v == "true";
        else if (k == "auto_uno") s.auto_uno = v == "true";
        else if (k == "jump_ms") {
            int j = to_int(v, 1500);
            s.jump_ms = std::ranges::contains(jump_options, j) ? j : 1500;
        } else if (k == "fullscreen") s.fullscreen = v == "true";
    }
    return s;
}

void Settings::save() const {
    fs::path p = settings_path();
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream out(p);
    if (!out) return;
    auto b = [](bool x) { return x ? "true" : "false"; };
    out << "name=" << name << "\nskill=" << skill << "\nspeed=" << speed << "\nelimination=" << b(elimination)
        << "\nface_up=" << b(face_up) << "\nauto_uno=" << b(auto_uno) << "\njump_ms=" << jump_ms
        << "\nfullscreen=" << b(fullscreen) << "\n";
}

// ── lifecycle ───────────────────────────────────────────────────────────────

App::App() : settings(Settings::load()), deck(build_deck()), types(distinct_types(deck)) {
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT);
    InitWindow(1280, 820, "Hot Death Uno Redux");
    if (!IsWindowReady()) throw std::runtime_error("could not open a window");
    SetWindowMinSize(1024, 700);
    SetExitKey(KEY_NULL);
    SetTargetFPS(60);
    load_resources();
    if (settings.fullscreen) ToggleBorderlessWindowed();
}

App::~App() {
    stop_game();
    unload_resources();
    CloseWindow();
}

void App::run() {
    while (!WindowShouldClose() && !quit_requested) frame();
}

void App::new_game() {
    stop_game();
    const Settings& s = settings;
    Config cfg;
    cfg.human_seats = {0};
    cfg.face_up = s.face_up;
    cfg.pause_length = s.speed;
    cfg.elimination = s.elimination;
    cfg.auto_uno = s.auto_uno;
    cfg.jump_in_ms = s.jump_ms;
    cfg.skill = s.skill;
    // Development aid: HOTDEATH_RIG="wild_mystery_draw,red_4_death" deals you those cards.
    if (const char* rig = std::getenv("HOTDEATH_RIG")) {
        for (auto part : std::string_view(rig) | std::views::split(','))
            if (!part.empty()) cfg.rig_hand.emplace_back(part.begin(), part.end());
    }
    game = std::make_unique<Game>(cfg);
    game->players[0].name = s.name;
    flies.clear();
    pick = LocalPick::None;
    show_info = false;
    screen = Screen::Game;
    engine_thread = std::thread([g = game.get()] {
        try {
            g->run();
        } catch (const std::exception& e) {
            std::fprintf(stderr, "hotdeath engine: %s\n", e.what());
        }
    });
}

void App::stop_game() {
    if (!game) return;
    {
        std::lock_guard lk(game->mu);
        game->abandon();
    }
    if (engine_thread.joinable()) engine_thread.join();
    game.reset();
}

void App::toggle_fullscreen() {
    ToggleBorderlessWindowed();
    settings.fullscreen = !settings.fullscreen;
    settings.save();
}

// ── resources ───────────────────────────────────────────────────────────────

namespace {

Image load_png(std::string_view name) {
    auto data = embedded::find(name);
    if (data.empty()) return Image{};
    return LoadImageFromMemory(".png", data.data(), static_cast<int>(data.size()));
}

const art::Slot* find_slot(std::string_view name) {
    for (const art::Slot& s : art::slots)
        if (s.name == name) return &s;
    return nullptr;
}

} // namespace

void App::load_resources() {
    Image img = load_png("cards.png");
    atlas = LoadTextureFromImage(img);
    UnloadImage(img);
    GenTextureMipmaps(&atlas);
    SetTextureFilter(atlas, TEXTURE_FILTER_TRILINEAR);
    for (std::string_view name : art::images) {
        Image im = load_png(std::string("img/") + std::string(name) + ".png");
        if (!im.data) continue;
        if (name == "icon") SetWindowIcon(im);
        Texture2D tex = LoadTextureFromImage(im);
        UnloadImage(im);
        GenTextureMipmaps(&tex);
        SetTextureFilter(tex, TEXTURE_FILTER_TRILINEAR);
        images.emplace(std::string(name), tex);
    }
    for (const CardType& t : types) art[t.key()] = resolve_art(t);
}

void App::unload_resources() {
    UnloadTexture(atlas);
    for (auto& [name, tex] : images) UnloadTexture(tex);
    images.clear();
    for (auto& [k, f] : fonts) UnloadFont(f);
    fonts.clear();
}

// Finds the artwork for a card: its own, old art that fits, or its base card.
std::string App::resolve_art(const CardType& t) const {
    std::string k = t.key();
    if (find_slot("card_" + k)) return "card_" + k;
    for (const art::Legacy& l : art::legacy)
        if (l.key == k && find_slot("card_" + std::string(l.art))) return "card_" + std::string(l.art);
    std::string b = t.base().key();
    if (find_slot("card_" + b)) return "card_" + b;
    return "card_back";
}

// Where a card's picture sits in the atlas.
Rectangle App::card_part(const CardType& t, bool face) const {
    std::string name = "card_back";
    if (face) {
        auto it = art.find(t.key());
        name = it != art.end() ? it->second : resolve_art(t);
    }
    const art::Slot* s = find_slot(name);
    if (!s) s = find_slot("card_back");
    if (!s) return {0, 0, art::card_w, art::card_h};
    return {static_cast<float>(s->x), static_cast<float>(s->y), art::card_w, art::card_h};
}

const Texture2D* App::image(std::string_view name) const {
    auto it = images.find(name);
    return it == images.end() ? nullptr : &it->second;
}

// Fonts are rasterized at the pixel size they are drawn at, so text stays sharp at any zoom.
const Font& App::font(float size, bool bold) {
    int px = std::max(6, static_cast<int>(std::lround(size * zoom)));
    int k = px * 2 + (bold ? 1 : 0);
    if (auto it = fonts.find(k); it != fonts.end()) return it->second;
    if (fonts.size() > 96) {
        for (auto& [key, f] : fonts) UnloadFont(f);
        fonts.clear();
    }
    static std::vector<int> codepoints = [] {
        std::vector<int> cps;
        for (int c = 32; c < 127; ++c) cps.push_back(c);
        for (int c = 160; c < 256; ++c) cps.push_back(c);
        for (int c : {0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x2190, 0x2192, 0x21BA, 0x21BB})
            cps.push_back(c);
        return cps;
    }();
    auto data = embedded::find(bold ? "DejaVuSans-Bold.ttf" : "DejaVuSans.ttf");
    Font f = LoadFontFromMemory(".ttf", data.data(), static_cast<int>(data.size()), px, codepoints.data(),
                                static_cast<int>(codepoints.size()));
    SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
    return fonts.emplace(k, f).first->second;
}

// ── frame & events ──────────────────────────────────────────────────────────

float App::win_w() const { return static_cast<float>(GetScreenWidth()) / zoom; }
float App::win_h() const { return static_cast<float>(GetScreenHeight()) / zoom; }

void App::frame() {
    // The interface is laid out for a window 720 pixels high and grows on
    // bigger (or fullscreen) windows.
    zoom = std::clamp(static_cast<float>(GetScreenHeight()) / 720.0f, 1.0f, 3.0f);
    Vector2 m = GetMousePosition();
    mx = m.x / zoom;
    my = m.y / zoom;
    handle_input();

    BeginDrawing();
    ClearBackground({18, 60, 40, 255});
    Camera2D cam{};
    cam.zoom = zoom;
    BeginMode2D(cam);
    hits.clear();
    switch (screen) {
    case Screen::Menu: draw_menu(); break;
    case Screen::Settings: draw_settings(); break;
    case Screen::Rules: draw_rules(); break;
    case Screen::Game: draw_game(); break;
    }
    if (show_info) draw_info();
    EndMode2D();
    EndDrawing();
}

void App::handle_input() {
    mouse_down = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) right_click();
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        if (show_info) {
            show_info = false;
        } else if (const Hit* h = hit_at(mx, my)) {
            Hit copy = *h;
            click(copy);
        }
    }
    float wheel = GetMouseWheelMove();
    if (wheel != 0) scroll = std::max(0.0f, scroll - wheel * 40);
    for (int k = GetKeyPressed(); k != 0; k = GetKeyPressed()) key(k);
}

const Hit* App::hit_at(float x, float y) const {
    for (const Hit& h : hits | std::views::reverse)
        if (x >= h.x && x < h.x + h.w && y >= h.y && y < h.y + h.h) return &h;
    return nullptr;
}

void App::key(int k) {
    switch (k) {
    case KEY_ESCAPE:
        if (show_info)
            show_info = false;
        else if (pick != LocalPick::None)
            pick = LocalPick::None;
        else if (screen != Screen::Menu) {
            screen = Screen::Menu;
            scroll = 0;
        }
        break;
    case KEY_F11: toggle_fullscreen(); break;
    case KEY_F1:
        screen = Screen::Rules;
        scroll = 0;
        break;
    case KEY_PAGE_DOWN: scroll += 400; break;
    case KEY_PAGE_UP: scroll = std::max(0.0f, scroll - 400); break;
    default:
        if (screen == Screen::Game) game_key(k);
    }
}

void App::click(const Hit& h) {
    switch (h.id) {
    case Id::MenuNew: new_game(); break;
    case Id::MenuResume:
        if (game) screen = Screen::Game;
        break;
    case Id::MenuSettings: screen = Screen::Settings; break;
    case Id::MenuRules:
        screen = Screen::Rules;
        scroll = 0;
        break;
    case Id::MenuQuit: quit_requested = true; break;
    case Id::Back:
        // From Options or Rules, go back to a game in progress.
        screen = (screen == Screen::Settings || screen == Screen::Rules) && game ? Screen::Game : Screen::Menu;
        scroll = 0;
        break;
    case Id::Set: change_setting(h.arg); break;
    case Id::RuleCard:
        info = types[static_cast<std::size_t>(h.arg)];
        show_info = true;
        break;
    default:
        if (screen == Screen::Game) game_click(h);
    }
}

void App::right_click() {
    if (show_info) {
        show_info = false;
        return;
    }
    if (screen == Screen::Game) game_right_click();
}

// ── drawing helpers ─────────────────────────────────────────────────────────

void App::hit(float x, float y, float w, float h, Id id, int arg) { hits.push_back({x, y, w, h, id, arg}); }

bool App::hovered(float x, float y, float w, float h) const {
    return mx >= x && mx < x + w && my >= y && my < y + h;
}

void App::rect(float x, float y, float w, float h, Color c) { DrawRectangleRec({x, y, w, h}, c); }

void App::rect_lines(float x, float y, float w, float h, Color c) { DrawRectangleLinesEx({x, y, w, h}, 1, c); }

void App::text(float x, float y, std::string_view s, float size, Color c, bool bold) {
    const Font& f = font(size, bold);
    std::string str(s);
    DrawTextEx(f, str.c_str(), {std::round(x * zoom) / zoom, std::round(y * zoom) / zoom}, size, 0, c);
}

void App::text_center(float cx, float y, std::string_view s, float size, Color c, bool bold) {
    text(cx - text_w(s, size, bold) / 2, y, s, size, c, bold);
}

float App::text_w(std::string_view s, float size, bool bold) {
    std::string str(s);
    return MeasureTextEx(font(size, bold), str.c_str(), size, 0).x;
}

// Splits `s` into lines no wider than `w`.
std::vector<std::string> App::wrap(std::string_view s, float size, float w, bool bold) {
    std::vector<std::string> lines;
    for (auto para_r : s | std::views::split('\n')) {
        std::string_view para(para_r.begin(), para_r.end());
        std::string line;
        for (auto word_r : para | std::views::split(' ')) {
            std::string_view word(word_r.begin(), word_r.end());
            std::string next = line.empty() ? std::string(word) : line + " " + std::string(word);
            if (!line.empty() && text_w(next, size, bold) > w) {
                lines.push_back(line);
                line = word;
            } else {
                line = std::move(next);
            }
        }
        lines.push_back(line);
    }
    return lines;
}

// Draws wrapped text and returns the height used.
float App::paragraph(float x, float y, float w, std::string_view s, float size, Color c, bool bold) {
    float lh = size * 1.35f;
    std::vector<std::string> lines = wrap(s, size, w, bold);
    for (std::size_t i = 0; i < lines.size(); ++i) text(x, y + static_cast<float>(i) * lh, lines[i], size, c, bold);
    return static_cast<float>(lines.size()) * lh;
}

// A text button, registered for clicks. `hot` draws the default-button black frame.
void App::button(float x, float y, float w, float h, std::string_view label, Id id, int arg, bool hot) {
    bool pressed = mouse_down && hovered(x, y, w, h);
    if (hot) rect(x - 1, y - 1, w + 2, h + 2, black);
    bevel(x, y, w, h, pressed);
    float off = pressed ? 1.0f : 0.0f;
    text_center(x + w / 2 + off, y + h / 2 - 8 + off, label, 14, black);
    hit(x, y, w, h, id, arg);
}

// A gray 3D box, raised or sunken.
void App::bevel(float x, float y, float w, float h, bool sunken) {
    rect(x, y, w, h, win_face);
    frame3d(x, y, w, h, sunken);
}

void App::frame3d(float x, float y, float w, float h, bool sunken) {
    Color tl = sunken ? win_shadow : white;
    Color br = sunken ? white : black;
    rect(x, y, w, 1, tl);
    rect(x, y, 1, h, tl);
    rect(x, y + h - 1, w, 1, br);
    rect(x + w - 1, y, 1, h, br);
    if (sunken) {
        rect(x + 1, y + 1, w - 2, 1, black);
        rect(x + 1, y + 1, 1, h - 2, black);
    } else {
        rect(x + 1, y + h - 2, w - 2, 1, win_shadow);
        rect(x + w - 2, y + 1, 1, h - 2, win_shadow);
    }
}

// A Win9x dialog box with a title bar; content starts 30 units down.
void App::dialog(float x, float y, float w, float h, std::string_view title) {
    rect(x + 4, y + 4, w, h, {0, 0, 0, 90});
    bevel(x, y, w, h, false);
    Color light{16, 132, 208, 255};
    DrawRectangleGradientEx({x + 3, y + 3, w - 6, 19}, win_navy, win_navy, light, light);
    text(x + 8, y + 5, title, 13, white, true);
}

void App::draw_card(const CardType& t, bool face, float x, float y, float w, float h, float deg) {
    Rectangle src = card_part(t, face);
    if (deg == 0)
        DrawTexturePro(atlas, src, {x, y, w, h}, {0, 0}, 0, WHITE);
    else
        DrawTexturePro(atlas, src, {x + w / 2, y + h / 2, w, h}, {w / 2, h / 2}, deg, WHITE);
}

void App::draw_image(std::string_view name, float x, float y, float w, float h) {
    const Texture2D* t = image(name);
    if (!t) return;
    DrawTexturePro(*t, {0, 0, static_cast<float>(t->width), static_cast<float>(t->height)}, {x, y, w, h}, {0, 0}, 0,
                   WHITE);
}

void App::draw_felt() { draw_image("table_background", 0, 0, win_w(), win_h()); }

} // namespace hd::ui
