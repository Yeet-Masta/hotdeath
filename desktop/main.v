// Hot Death Uno Redux for Windows and Linux.
//
// The rules engine (module engine) is a port of the Android app's engine and
// runs on its own thread; this file and table.v draw it with gg and turn
// mouse and keyboard input into engine calls.
module main

import gg
import os
import time
import engine

const app_title = 'Hot Death Uno Redux'
const side_w = 330

enum Screen {
	menu
	game
	settings
	rules
}

struct Settings {
mut:
	name        string = 'Player'
	skill       int    = 1
	speed       int    = 1
	elimination bool
	face_up     bool
	auto_uno    bool
	jump_ms     int = 1500
	fullscreen  bool
}

fn settings_path() string {
	dir := os.config_dir() or { os.home_dir() }
	return os.join_path(dir, 'hotdeath', 'settings.txt')
}

// load_settings reads `key=value` lines; anything missing keeps its default.
fn load_settings() Settings {
	mut s := Settings{}
	lines := os.read_lines(settings_path()) or { return s }
	for line in lines {
		i := line.index('=') or { continue }
		k := line[..i].trim_space()
		v := line[i + 1..].trim_space()
		match k {
			'name' { s.name = if v == '' { 'Player' } else { v } }
			'skill' { s.skill = clamp(v.int(), 0, 2) }
			'speed' { s.speed = clamp(v.int(), 0, 4) }
			'elimination' { s.elimination = v == 'true' }
			'face_up' { s.face_up = v == 'true' }
			'auto_uno' { s.auto_uno = v == 'true' }
			'jump_ms' { s.jump_ms = if v.int() in jump_options { v.int() } else { 1500 } }
			'fullscreen' { s.fullscreen = v == 'true' }
			else {}
		}
	}
	return s
}

fn clamp(v int, lo int, hi int) int {
	return if v < lo { lo } else if v > hi { hi } else { v }
}

fn (s Settings) save() {
	p := settings_path()
	os.mkdir_all(os.dir(p)) or { return }
	text := 'name=${s.name}\nskill=${s.skill}\nspeed=${s.speed}\nelimination=${s.elimination}\n' +
		'face_up=${s.face_up}\nauto_uno=${s.auto_uno}\njump_ms=${s.jump_ms}\nfullscreen=${s.fullscreen}\n'
	os.write_file(p, text) or {}
}

// Hit is a clickable area registered while drawing the last frame.
struct Hit {
	x   f32
	y   f32
	w   f32
	h   f32
	id  string
	arg int
}

struct ActiveFly {
	f     engine.Fly
	start i64
	face  bool
}

// LocalPick is a choice the UI asks for itself before sending a free action.
enum LocalPick {
	none_
	accuse
	invade
	prophet
	color
}

@[heap]
struct App {
mut:
	ctx      &gg.Context = unsafe { nil }
	images   map[string]gg.Image
	atlas    gg.Image
	art      map[string]string // card key -> picture name in the atlas
	screen   Screen
	settings Settings
	game     &engine.Game = unsafe { nil }
	deck     []engine.CardType
	types    []engine.CardType
	mx       f32
	my       f32
	hits     []Hit
	flies    []ActiveFly
	// Card shown in the info popup (a deck type), when `show_info`.
	info      engine.CardType
	show_info bool
	pick      LocalPick
	scroll    f32
	log_seen  int
	// Last time the game changed, to time the winner banner.
	toast      string
	toast_until i64
	confirm_quit bool
}

fn main() {
	mut app := &App{
		settings: load_settings()
		deck:     engine.build_deck()
	}
	app.types = engine.distinct_types(app.deck)
	app.ctx = gg.new_context(
		width:             1280
		height:            820
		min_width:         1024
		min_height:        700
		window_title:      app_title
		bg_color:          gg.Color{18, 60, 40, 255}
		init_fn:           init
		frame_fn:          frame
		event_fn:          on_event
		user_data:         app
		font_bytes_normal: font_regular.to_bytes()
		font_bytes_bold:   font_bold.to_bytes()
		fullscreen:        app.settings.fullscreen
		sample_count:      4
	)
	app.ctx.run()
}

fn init(mut app App) {
	for name, bytes in embedded_images() {
		img := app.ctx.create_image_from_byte_array(bytes) or {
			eprintln("image ${name}: ${err}")
			continue
		}
		app.images[name] = img
	}
	app.atlas = app.ctx.create_image_from_byte_array(atlas_png.to_bytes()) or {
		eprintln('card atlas: ${err}')
		gg.Image{}
	}
	for t in app.types {
		app.art[t.key()] = app.resolve_art(t)
	}
}

// resolve_art finds the artwork for a card: its own, old art that fits, or its base card.
fn (app &App) resolve_art(t engine.CardType) string {
	k := t.key()
	if 'card_' + k in atlas_slots {
		return 'card_' + k
	}
	if l := legacy_art[k] {
		if 'card_' + l in atlas_slots {
			return 'card_' + l
		}
	}
	b := t.base().key()
	if 'card_' + b in atlas_slots {
		return 'card_' + b
	}
	return 'card_back'
}

// card_part is where a card's picture sits in the atlas.
fn (app &App) card_part(t engine.CardType, face bool) gg.Rect {
	name := if face { app.art[t.key()] or { app.resolve_art(t) } } else { 'card_back' }
	xy := atlas_slots[name] or { atlas_slots['card_back'] or { [0, 0] } }
	return gg.Rect{f32(xy[0]), f32(xy[1]), atlas_card_w, atlas_card_h}
}

fn (app &App) image(name string) gg.Image {
	return app.images[name] or { gg.Image{} }
}

// ── game lifecycle ──────────────────────────────────────────────────────────

fn (mut app App) new_game() {
	app.stop_game()
	s := app.settings
	cfg := engine.Config{
		human_seats:  [0]
		face_up:      s.face_up
		pause_length: s.speed
		elimination:  s.elimination
		auto_uno:     s.auto_uno
		jump_in_ms:   s.jump_ms
		skill:        s.skill
	}
	mut g := engine.new_game(cfg)
	g.players[0].name = s.name
	app.game = g
	app.flies = []
	app.log_seen = 0
	app.pick = .none_
	app.show_info = false
	app.screen = .game
	spawn run_engine(mut g)
}

fn run_engine(mut g engine.Game) {
	g.run()
}

fn (mut app App) stop_game() {
	if isnil(app.game) {
		return
	}
	mut g := app.game
	g.mu.lock()
	g.abandon()
	g.mu.unlock()
	app.game = unsafe { nil }
}

// ── frame & events ──────────────────────────────────────────────────────────

fn frame(mut app App) {
	app.ctx.begin()
	app.hits = []
	match app.screen {
		.menu { app.draw_menu() }
		.settings { app.draw_settings() }
		.rules { app.draw_rules() }
		.game { app.draw_game() }
	}
	if app.show_info {
		app.draw_info()
	}
	app.ctx.end()
}

fn (mut app App) hit(x f32, y f32, w f32, h f32, id string, arg int) {
	app.hits << Hit{x, y, w, h, id, arg}
}

fn (app &App) hit_at(x f32, y f32) ?Hit {
	for i := app.hits.len - 1; i >= 0; i-- {
		h := app.hits[i]
		if x >= h.x && x < h.x + h.w && y >= h.y && y < h.y + h.h {
			return h
		}
	}
	return none
}

fn (app &App) hovered(x f32, y f32, w f32, h f32) bool {
	return app.mx >= x && app.mx < x + w && app.my >= y && app.my < y + h
}

fn on_event(e &gg.Event, mut app App) {
	match e.typ {
		.mouse_move {
			app.mx = e.mouse_x / app.ctx.scale
			app.my = e.mouse_y / app.ctx.scale
		}
		.mouse_down {
			app.mx = e.mouse_x / app.ctx.scale
			app.my = e.mouse_y / app.ctx.scale
			if e.mouse_button == .right {
				app.right_click()
				return
			}
			if e.mouse_button != .left {
				return
			}
			if app.show_info {
				app.show_info = false
				return
			}
			if h := app.hit_at(app.mx, app.my) {
				app.click(h)
			}
		}
		.mouse_scroll {
			app.scroll -= e.scroll_y * 40
			if app.scroll < 0 {
				app.scroll = 0
			}
		}
		.key_down {
			app.key(e.key_code)
		}
		else {}
	}
}

fn (mut app App) key(k gg.KeyCode) {
	match k {
		.escape {
			if app.show_info {
				app.show_info = false
			} else if app.pick != .none_ {
				app.pick = .none_
			} else if app.screen != .menu {
				app.screen = .menu
				app.scroll = 0
			}
		}
		.f11 {
			gg.toggle_fullscreen()
			app.settings.fullscreen = !app.settings.fullscreen
			app.settings.save()
		}
		.f1 {
			app.screen = .rules
			app.scroll = 0
		}
		.page_down {
			app.scroll += 400
		}
		.page_up {
			app.scroll = if app.scroll > 400 { app.scroll - 400 } else { 0 }
		}
		else {
			if app.screen == .game {
				app.game_key(k)
			}
		}
	}
}

fn (mut app App) click(h Hit) {
	match h.id {
		'menu_new' {
			app.new_game()
		}
		'menu_resume' {
			if !isnil(app.game) {
				app.screen = .game
			}
		}
		'menu_settings' {
			app.screen = .settings
		}
		'menu_rules' {
			app.screen = .rules
			app.scroll = 0
		}
		'menu_quit' {
			app.stop_game()
			app.ctx.quit()
			exit(0)
		}
		'back' {
			app.screen = .menu
			app.scroll = 0
		}
		'set' {
			app.change_setting(h.arg)
		}
		'rule_card' {
			app.info = app.types[h.arg]
			app.show_info = true
		}
		else {
			if app.screen == .game {
				app.game_click(h)
			}
		}
	}
}

fn (mut app App) right_click() {
	if app.show_info {
		app.show_info = false
		return
	}
	if app.screen == .game {
		app.game_right_click()
	}
}

// ── drawing helpers ─────────────────────────────────────────────────────────

const white = gg.Color{255, 255, 255, 255}
const black = gg.Color{0, 0, 0, 255}
const gold = gg.Color{255, 205, 40, 255}
const shade = gg.Color{0, 0, 0, 150}
const panel_bg = gg.Color{20, 24, 28, 235}
const btn_bg = gg.Color{45, 52, 60, 255}
const btn_hover = gg.Color{70, 82, 95, 255}
const btn_hot = gg.Color{190, 40, 30, 255}
const btn_hot_hover = gg.Color{225, 60, 45, 255}

fn color_of(c engine.CardColor) gg.Color {
	return match c {
		.red { gg.Color{215, 38, 35, 255} }
		.green { gg.Color{30, 150, 70, 255} }
		.blue { gg.Color{30, 90, 200, 255} }
		.yellow { gg.Color{245, 200, 30, 255} }
		.wild { gg.Color{60, 60, 60, 255} }
	}
}

fn (app &App) text(x f32, y f32, s string, size int, color gg.Color, bold bool) {
	app.ctx.draw_text(int(x), int(y), s, gg.TextCfg{
		color: color
		size:  size
		bold:  bold
	})
}

fn (app &App) text_center(cx f32, y f32, s string, size int, color gg.Color, bold bool) {
	app.ctx.draw_text(int(cx), int(y), s, gg.TextCfg{
		color: color
		size:  size
		bold:  bold
		align: .center
	})
}

fn (app &App) text_w(s string, size int, bold bool) f32 {
	app.ctx.set_text_cfg(gg.TextCfg{
		size: size
		bold: bold
	})
	return f32(app.ctx.text_width(s))
}

// wrap splits `s` into lines no wider than `w`.
fn (app &App) wrap(s string, size int, w f32, bold bool) []string {
	mut lines := []string{}
	for para in s.split('\n') {
		mut line := ''
		for word in para.split(' ') {
			next := if line == '' { word } else { line + ' ' + word }
			if line != '' && app.text_w(next, size, bold) > w {
				lines << line
				line = word
			} else {
				line = next
			}
		}
		lines << line
	}
	return lines
}

// paragraph draws wrapped text and returns the height used.
fn (app &App) paragraph(x f32, y f32, w f32, s string, size int, color gg.Color, bold bool) f32 {
	lh := f32(size) * 1.35
	lines := app.wrap(s, size, w, bold)
	for i, l in lines {
		app.text(x, y + f32(i) * lh, l, size, color, bold)
	}
	return f32(lines.len) * lh
}

// button draws a text button and registers it for clicks.
fn (mut app App) button(x f32, y f32, w f32, h f32, label string, id string, arg int, hot bool) {
	over := app.hovered(x, y, w, h)
	bg := if hot {
		if over { btn_hot_hover } else { btn_hot }
	} else {
		if over { btn_hover } else { btn_bg }
	}
	app.ctx.draw_rounded_rect_filled(x, y, w, h, 7, bg)
	app.ctx.draw_rounded_rect_empty(x, y, w, h, 7, gg.Color{255, 255, 255, 60})
	app.text_center(x + w / 2, y + h / 2 - 9, label, 16, white, true)
	app.hit(x, y, w, h, id, arg)
}

fn (app &App) draw_card(t engine.CardType, face bool, x f32, y f32, w f32, h f32) {
	app.draw_card_rotated(t, face, x, y, w, h, 0)
}

fn (app &App) draw_card_rotated(t engine.CardType, face bool, x f32, y f32, w f32, h f32, deg f32) {
	app.ctx.draw_image_with_config(gg.DrawImageConfig{
		img:       &app.atlas
		img_rect:  gg.Rect{x, y, w, h}
		part_rect: app.card_part(t, face)
		rotation:  deg
	})
}

fn (app &App) win_size() (f32, f32) {
	s := app.ctx.window_size()
	return f32(s.width), f32(s.height)
}

fn (mut app App) draw_felt() {
	w, h := app.win_size()
	bg := app.image('table_background')
	app.ctx.draw_image(0, 0, w, h, &bg)
}

// ── menu ────────────────────────────────────────────────────────────────────

fn (mut app App) draw_menu() {
	w, h := app.win_size()
	app.ctx.draw_rect_filled(0, 0, w, h, black)
	splash := app.image('splash_land')
	sw := if w < 1000 { w } else { f32(1000) }
	sh := sw * 480 / 800
	app.ctx.draw_image((w - sw) / 2, 0, sw, sh, &splash)
	app.text_center(w / 2, sh * 0.42, 'UNO REDUX v3.1', 30, gg.Color{90, 190, 255, 255},
		true)
	mut items := [][]string{}
	if !isnil(app.game) {
		items << ['btn_continue', 'menu_resume']
	}
	items << ['btn_new_game', 'menu_new']
	items << ['btn_settings', 'menu_settings']
	items << ['btn_help', 'menu_rules']
	items << ['btn_exit', 'menu_quit']
	bw := f32(300)
	bh := f32(75)
	mut y := sh * 0.52
	if y + f32(items.len) * (bh + 8) > h - 30 {
		y = h - 30 - f32(items.len) * (bh + 8)
	}
	for it in items {
		x := (w - bw) / 2
		over := app.hovered(x, y, bw, bh)
		img := app.image(if over { it[0] + '_outline' } else { it[0] })
		app.ctx.draw_image(x, y, bw, bh, &img)
		app.hit(x, y, bw, bh, it[1], 0)
		y += bh + 8
	}
	app.text(10, h - 24, 'F11 fullscreen  ·  F1 rules  ·  Esc menu', 14, gg.Color{150, 150, 150, 255},
		false)
}

// ── settings ────────────────────────────────────────────────────────────────

const speed_names = ['Fastest', 'Fast', 'Normal', 'Slow', 'Slowest']
const skill_names = ['Easy', 'Normal', 'Hard']
const jump_options = [1000, 1500, 2000, 3000]

fn (mut app App) change_setting(i int) {
	mut s := app.settings
	match i {
		0 { s.skill = (s.skill + 1) % 3 }
		1 { s.speed = (s.speed + 1) % 5 }
		2 { s.elimination = !s.elimination }
		3 { s.face_up = !s.face_up }
		4 { s.auto_uno = !s.auto_uno }
		5 {
			idx := jump_options.index(s.jump_ms)
			s.jump_ms = jump_options[(idx + 1) % jump_options.len]
		}
		6 {
			gg.toggle_fullscreen()
			s.fullscreen = !s.fullscreen
		}
		else {}
	}
	app.settings = s
	s.save()
	// Speed, UNO and the jump-in window apply to a game in progress at once.
	if !isnil(app.game) {
		mut g := app.game
		g.mu.lock()
		g.config.pause_length = s.speed
		g.config.auto_uno = s.auto_uno
		g.config.jump_in_ms = s.jump_ms
		for mut p in g.players {
			if !p.human {
				p.skill = s.skill
			}
		}
		g.mu.unlock()
	}
}

fn yes_no(b bool) string {
	return if b { 'On' } else { 'Off' }
}

fn (mut app App) draw_settings() {
	w, h := app.win_size()
	app.draw_felt()
	pw := f32(640)
	ph := f32(560)
	px := (w - pw) / 2
	py := (h - ph) / 2
	app.ctx.draw_rounded_rect_filled(px, py, pw, ph, 14, panel_bg)
	app.text_center(w / 2, py + 22, 'Settings', 30, gold, true)
	s := app.settings
	rows := [
		['Computer skill', skill_names[s.skill], 'How well the computers play'],
		['Game speed', speed_names[s.speed], 'Pause between plays'],
		['Elimination mode', yes_no(s.elimination), 'Last player holding cards loses (new games)'],
		['Face-up hands', yes_no(s.face_up), "See everyone's cards (new games)"],
		['Call UNO for me', yes_no(s.auto_uno), 'UNO is called automatically for you'],
		['Jump-in window', '${f32(s.jump_ms) / 1000:.1f} s', 'Time you get to jump in'],
		['Fullscreen', yes_no(s.fullscreen), 'Also F11'],
	]
	mut y := py + 80
	for i, r in rows {
		app.text(px + 30, y + 4, r[0], 19, white, true)
		app.text(px + 30, y + 30, r[2], 14, gg.Color{170, 170, 170, 255}, false)
		app.button(px + pw - 210, y + 4, 180, 40, r[1], 'set', i, false)
		y += 62
	}
	app.button(px + pw / 2 - 90, py + ph - 60, 180, 44, 'Back', 'back', 0, true)
}

// ── card info popup ─────────────────────────────────────────────────────────

fn (mut app App) draw_info() {
	w, h := app.win_size()
	app.ctx.draw_rect_filled(0, 0, w, h, shade)
	pw := f32(620)
	ph := f32(380)
	px := (w - pw) / 2
	py := (h - ph) / 2
	app.ctx.draw_rounded_rect_filled(px, py, pw, ph, 14, panel_bg)
	t := app.info
	app.draw_card(t, true, px + 24, py + 24, 206, 320)
	tx := px + 256
	app.text(tx, py + 28, t.name(), 24, gold, true)
	mut kind := match t.category() {
		.plain { 'Plain card' }
		.field { 'Field card' }
		.defense { 'Defense' }
		.attack { 'Attack' }
		.global { 'Global' }
		.technical { 'Technical' }
	}
	if t.special.directed() {
		kind += ' · directed'
	}
	if t.is_special() {
		kind += ' · replaces a ${t.base().plain_name()}'
	}
	app.text(tx, py + 64, kind, 15, gg.Color{150, 200, 255, 255}, false)
	app.paragraph(tx, py + 100, pw - 280, t.help(), 17, white, false)
	app.text(tx, py + ph - 36, 'Click anywhere to close', 13, gg.Color{150, 150, 150, 255},
		false)
}

// ── rules ───────────────────────────────────────────────────────────────────

const rules_sections = [
	['The goal', 'Hot Death Uno Redux is Uno with 43 extra cards, played by four players with four decks shuffled together: 432 cards. Everyone starts with 8 cards.\n\nNormal mode: be the first to play your last card. The scoreboard counts round wins; there are no points.\n\nElimination mode (Settings): the goal is not to be last. Going out, or being removed, takes you out safely; the last player left loses the round.'],
	['On your turn', "Play one card that matches the top card by color, number or name. Wild cards play on anything. If you can't play, or don't want to, draw one card instead (click the draw pile or press D); that ends your turn.\n\nStacking: a Draw Two or Backstab can be stacked on another; a Wild Draw Four, Harvester of Sorrows, Hot Death or Delayed Blast can be stacked on another. Twos and fours don't mix. Mystery Draw and Spreader don't stack."],
	['Attacks', "When a card attacks someone, that player answers straight away, even out of turn: stack another attack on it, play a defense card, or take it (Take It button or Space). Taking an attack uses up your turn.\n\nSome attacks name a victim (Virus, Ping, Glasnost and others). Directed attacks can be answered the same way. A few can't be blocked at all; the card list below says which."],
	['Jumping in', 'After any card is played, anyone holding an identical card (same color, same number and same name) can jump in and play it at once, unless the card just played skipped them. Click the identical card during the short window after a play. Click a different card in that window and you draw 2.\n\nPlay continues from whoever jumped in. The window length is in Settings.'],
	['UNO', "Click UNO (or press U) when you have one or two cards left. Otherwise UNO catches the first opponent with one card who hasn't called it; they draw 2. If nobody can be caught it was a false call and you draw 2.\n\nIf you play your last card without having called UNO, you haven't won: you draw 2 instead. \"Call UNO for me\" in Settings does it automatically."],
	['Getting removed', 'Some cards remove a player from the round (Quitter, M.A.D., Martyr, Death, a wrong accusation). In normal mode a removed player loses; if only one player is left, that player wins. Down to two players, the game becomes a duel: Delayed Blast is a plain Draw Four, and Reverse, Double Skip and Reverse Skip are plain Skips.\n\nAnyone may accuse anyone of holding the Quitter. A right accusation removes the holder; a wrong one removes the accuser (elimination mode: the accuser draws 8).'],
	['Ending a round', "Ending on a special card doesn't use its effect, except attacks and defenses, Gold Coin and AIDS. In elimination mode a final card always uses its effect.\n\nIf a round drags on past 2000 turns (for example when nobody left can draw), it is called a draw."],
	['The Apocalypse', 'When Death, Famine, War and Conquest are all in play at once, every special card becomes its base card and the rest of the round is played by original Uno rules: no stacking, no jump-ins, no field effects. Wild Draw Four only without a card of the current color, and you may play the card you draw.'],
	['Controls', 'Left-click a card to play it. Right-click any card to read what it does. Cards you can play right now are raised a little.\n\nKeys: D draw · Space take the attack / end turn / next round · U UNO · F fast forward · F1 rules · F11 fullscreen · Esc menu.'],
]

fn (mut app App) draw_rules() {
	w, h := app.win_size()
	app.ctx.draw_rect_filled(0, 0, w, h, gg.Color{16, 20, 24, 255})
	cw := if w - 80 > 900 { f32(900) } else { w - 80 }
	x := (w - cw) / 2
	mut y := 70 - app.scroll
	app.text(x, y, 'How to play', 32, gold, true)
	y += 56
	for sec in rules_sections {
		app.text(x, y, sec[0], 22, gg.Color{120, 200, 255, 255}, true)
		y += 34
		y += app.paragraph(x, y, cw, sec[1], 16, white, false) + 18
	}
	app.text(x, y, 'The cards', 26, gold, true)
	y += 40
	y += app.paragraph(x, y, cw, 'Plain cards are numbers 0-9, Skip, Reverse, Draw Two, Wild and Wild Draw Four. These special cards replace some of them. Click a card for a larger view.',
		16, white, false) + 16
	groups := [engine.Category.attack, .defense, .field, .global, .technical]
	group_names := ['Attacks', 'Defenses', 'Field cards (stay in play in front of a player)',
		'Whole-table cards', 'Technical cards']
	for gi, cat in groups {
		app.text(x, y, group_names[gi], 21, gg.Color{120, 200, 255, 255}, true)
		y += 34
		mut seen := []engine.Special{}
		for ti, t in app.types {
			if !t.is_special() || t.category() != cat || t.special in seen {
				continue
			}
			seen << t.special
			cardw := f32(70)
			cardh := f32(109)
			if y + cardh > 0 && y < h {
				app.draw_card(t, true, x, y, cardw, cardh)
				app.hit(x, y, cardw, cardh, 'rule_card', ti)
			}
			mut title := t.special.name()
			if t.special.directed() {
				title += ' *'
			}
			n := app.deck.filter(it.special == t.special).len
			title += '   (x${n})'
			app.text(x + cardw + 16, y + 4, title, 18, white, true)
			used := app.paragraph(x + cardw + 16, y + 30, cw - cardw - 16, t.help(), 15,
				gg.Color{210, 210, 210, 255}, false)
			y += if used + 34 > cardh { used + 44 } else { cardh + 12 }
		}
		y += 10
	}
	y += 20
	app.text(x, y, '* directed: its player picks the target.', 15, gg.Color{170, 170, 170, 255},
		false)
	y += 60
	max_scroll := y + app.scroll - h
	if app.scroll > max_scroll && max_scroll > 0 {
		app.scroll = max_scroll
	}
	app.ctx.draw_rect_filled(0, 0, w, 54, gg.Color{16, 20, 24, 255})
	app.button(14, 8, 110, 38, 'Back', 'back', 0, true)
	app.text(140, 18, 'Scroll with the mouse wheel or Page Up / Page Down', 14, gg.Color{150, 150, 150, 255},
		false)
	_ = time.now()
}
