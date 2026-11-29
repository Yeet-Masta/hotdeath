// Hot Death Uno Redux for Windows and Linux: the window, menus and table.
//
// The rules engine (src/engine) runs on its own thread; this code draws it
// with raylib and turns mouse and keyboard input into engine calls. Every
// read of game state happens with the engine's lock held.
#pragma once

#include "engine/game.hpp"

#include <raylib.h>

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace hd::ui {

enum class Screen { Menu, Game, Settings, Rules };

struct Settings {
    std::string name = "Player";
    int skill = 1;
    int speed = 1;
    bool elimination = false;
    bool face_up = false;
    bool auto_uno = false;
    int jump_ms = 1500;
    bool fullscreen = false;

    static Settings load();
    void save() const;
};

// Everything that can be clicked.
enum class Id {
    MenuNew, MenuResume, MenuSettings, MenuRules, MenuQuit, Back, Set, RuleCard,
    Play, See, DrawPile, Pass, Draw, Uno, Accuse, Invade, Prophet, Color, Log, Rules, Options,
    CancelPick, DoAccuse, DoInvade, DoProphet, DoColor, NextRound, FastForward, PromptColor,
    Victim, PickCard,
};

// A clickable area registered while drawing the last frame.
struct Hit {
    float x, y, w, h;
    Id id;
    int arg;
};

struct ActiveFly {
    Fly f;
    std::int64_t start;
    bool face;
};

// A choice the UI asks for itself before sending a free action.
enum class LocalPick { None, Accuse, Invade, Prophet, Color };

struct Box {
    float x = 0, y = 0, w = 0, h = 0;
    // Drawn rotated 90 degrees (side hands): the box is w x h, the card h x w.
    bool side = false;
};

struct Layout {
    float w, h;
    float tw;     // table width (the log panel is to its right)
    float cw, ch; // a card in your hand
    float sw, sh; // an opponent's card
    float fw, fh; // a field card
    float cx, cy; // center of the play area
    float south_y;

    Box draw_pile() const { return {cx - cw - 14, cy - ch / 2, cw, ch}; }
    Box discard() const { return {cx + 14, cy - ch / 2, cw, ch}; }
    std::vector<Box> neutral(int n) const;
};

// Classic Windows (9x) look.
inline constexpr Color white{255, 255, 255, 255};
inline constexpr Color black{0, 0, 0, 255};
inline constexpr Color shade{0, 0, 0, 150};
inline constexpr Color win_face{192, 192, 192, 255};
inline constexpr Color win_shadow{128, 128, 128, 255};
inline constexpr Color win_navy{0, 0, 128, 255};
inline constexpr float bar_h = 22;
inline constexpr float side_w = 280;

Color color_of(CardColor c);

class App {
public:
    App();
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;
    void run();

private:
    // ── resources ───────────────────────────────────────────────────────────
    Texture2D atlas{};
    std::map<std::string, Texture2D, std::less<>> images;
    std::map<std::string, std::string> art; // card key -> picture name in the atlas
    std::map<int, Font> fonts;              // by pixel size * 2 + bold
    void load_resources();
    void unload_resources();
    std::string resolve_art(const CardType& t) const;
    Rectangle card_part(const CardType& t, bool face) const;
    const Texture2D* image(std::string_view name) const;
    const Font& font(float size, bool bold);

    // ── state ───────────────────────────────────────────────────────────────
    Screen screen = Screen::Menu;
    Settings settings;
    std::unique_ptr<Game> game;
    std::thread engine_thread;
    std::vector<CardType> deck;
    std::vector<CardType> types;
    float zoom = 1; // logical units -> pixels
    float mx = 0, my = 0;
    bool mouse_down = false;
    std::vector<Hit> hits;
    std::vector<ActiveFly> flies;
    // Card shown in the info popup, when `show_info`.
    CardType info;
    bool show_info = false;
    LocalPick pick = LocalPick::None;
    float scroll = 0;
    // The pull-out log panel on the right.
    bool side_open = false;
    bool quit_requested = false;

    // ── lifecycle ───────────────────────────────────────────────────────────
    void new_game();
    void stop_game();
    void toggle_fullscreen();

    // ── frame & input (app.cpp) ─────────────────────────────────────────────
    void frame();
    void handle_input();
    void click(const Hit& h);
    void right_click();
    void key(int k);
    const Hit* hit_at(float x, float y) const;

    // ── drawing helpers (app.cpp) ───────────────────────────────────────────
    float win_w() const;
    float win_h() const;
    void hit(float x, float y, float w, float h, Id id, int arg = 0);
    bool hovered(float x, float y, float w, float h) const;
    void rect(float x, float y, float w, float h, Color c);
    void rect_lines(float x, float y, float w, float h, Color c);
    void text(float x, float y, std::string_view s, float size, Color c, bool bold = false);
    void text_center(float cx, float y, std::string_view s, float size, Color c, bool bold = false);
    float text_w(std::string_view s, float size, bool bold = false);
    std::vector<std::string> wrap(std::string_view s, float size, float w, bool bold = false);
    float paragraph(float x, float y, float w, std::string_view s, float size, Color c, bool bold = false);
    void button(float x, float y, float w, float h, std::string_view label, Id id, int arg = 0, bool hot = false);
    void bevel(float x, float y, float w, float h, bool sunken);
    void frame3d(float x, float y, float w, float h, bool sunken);
    void dialog(float x, float y, float w, float h, std::string_view title);
    void draw_card(const CardType& t, bool face, float x, float y, float w, float h, float deg = 0);
    void draw_image(std::string_view name, float x, float y, float w, float h);
    void draw_felt();

    // ── screens (screens.cpp) ───────────────────────────────────────────────
    void draw_menu();
    void change_setting(int i);
    void draw_settings();
    void draw_info();
    void draw_rules();

    // ── the table (table.cpp) ───────────────────────────────────────────────
    Layout layout() const;
    std::vector<Box> hand_boxes(const Layout& l, int s, int n) const;
    std::vector<Box> field_boxes(const Layout& l, int s, int n) const;
    Box loc_box(const Layout& l, Loc loc) const;
    void card_at(const CardType& t, bool face, const Box& r);
    bool visible_to_me(const Game& g, const Player& p, int c) const;
    void draw_game();
    void draw_table(Game& g);
    void draw_player(const Game& g, const Layout& l, int s);
    void draw_actions(const Game& g, const Layout& l);
    void draw_round_over(const Game& g, const Layout& l);
    std::pair<float, float> panel(const Layout& l, float w, float h, std::string_view title);
    void draw_prompt(const Game& g, const Layout& l);
    void draw_color_choice(const Layout& l, std::string_view title, Id id);
    void draw_local_pick(const Game& g, const Layout& l);
    void draw_flies(Game& g, const Layout& l, std::int64_t now);
    void draw_sidebar(const Game& g, const Layout& l);
    void draw_bars(const Game& g, const Layout& l);
    void game_click(const Hit& h);
    void game_right_click();
    void game_key(int k);
};

} // namespace hd::ui
