// The game table: drawing the engine's state and turning clicks into engine calls.
// Every read of game state happens with the engine's lock held.
module main

import gg
import math
import time
import engine

struct Layout {
	w       f32
	h       f32
	tw      f32 // table width (the sidebar is to its right)
	cw      f32 // a card in your hand
	ch      f32
	sw      f32 // an opponent's card
	sh      f32
	fw      f32 // a field card
	fh      f32
	cx      f32 // center of the play area
	cy      f32
	south_y f32
}

fn (app &App) layout() Layout {
	w, h := app.win_size()
	mut k := h / 700
	if k < 0.85 {
		k = 0.85
	}
	if k > 1.3 {
		k = 1.3
	}
	cw := 103 * k
	ch := 160 * k
	tw := if app.side_open { w - side_w } else { w }
	return Layout{
		w:       w
		h:       h
		tw:      tw
		cw:      cw
		ch:      ch
		sw:      cw * 0.55
		sh:      ch * 0.55
		fw:      cw * 0.48
		fh:      ch * 0.48
		cx:      tw / 2
		cy:      h / 2 - 20 * k
		south_y: h - bar_h - ch - 12
	}
}

struct Rect {
	x f32
	y f32
	w f32
	h f32
	// Drawn rotated 90 degrees (side hands): the box is w x h, the card h x w.
	side bool
}

// hand_rects places the cards of seat `s`'s hand.
fn (app &App) hand_rects(l Layout, s int, n int) []Rect {
	mut out := []Rect{}
	if n == 0 {
		return out
	}
	match s {
		engine.seat_south {
			avail := l.tw - 120
			mut step := l.cw * 0.74
			if n > 1 && step * f32(n - 1) + l.cw > avail {
				step = (avail - l.cw) / f32(n - 1)
			}
			total := step * f32(n - 1) + l.cw
			x0 := (l.tw - total) / 2
			for i in 0 .. n {
				out << Rect{x0 + f32(i) * step, l.south_y, l.cw, l.ch, false}
			}
		}
		engine.seat_north {
			avail := l.tw - 2 * (l.sh + 60)
			mut step := l.sw * 0.6
			if n > 1 && step * f32(n - 1) + l.sw > avail {
				step = (avail - l.sw) / f32(n - 1)
			}
			total := step * f32(n - 1) + l.sw
			x0 := (l.tw - total) / 2
			for i in 0 .. n {
				out << Rect{x0 + f32(i) * step, bar_h + 30, l.sw, l.sh, false}
			}
		}
		else {
			top := f32(bar_h + 60)
			avail := l.south_y - 40 - top
			mut step := l.sw * 0.55
			if n > 1 && step * f32(n - 1) + l.sw > avail {
				step = (avail - l.sw) / f32(n - 1)
			}
			total := step * f32(n - 1) + l.sw
			y0 := top + (avail - total) / 2
			x := if s == engine.seat_west { f32(14) } else { l.tw - 14 - l.sh }
			for i in 0 .. n {
				out << Rect{x, y0 + f32(i) * step, l.sh, l.sw, true}
			}
		}
	}
	return out
}

// field_origin is where a seat's field cards start, and the step between them.
fn (app &App) field_rects(l Layout, s int, n int) []Rect {
	mut out := []Rect{}
	gap := l.fw * 0.62
	match s {
		engine.seat_south {
			x0 := l.cx - 3.2 * l.cw
			y := l.south_y - l.fh - 72
			for i in 0 .. n {
				out << Rect{x0 + f32(i) * gap, y, l.fw, l.fh, false}
			}
		}
		engine.seat_north {
			x0 := l.cx - 3.2 * l.cw
			y := bar_h + 30 + l.sh + 16
			for i in 0 .. n {
				out << Rect{x0 + f32(i) * gap, y, l.fw, l.fh, false}
			}
		}
		engine.seat_west {
			x := 14 + l.sh + 16
			y0 := l.cy - l.fh * 1.4
			for i in 0 .. n {
				out << Rect{x + f32(i % 3) * gap, y0 + f32(i / 3) * l.fh * 0.6, l.fw, l.fh, false}
			}
		}
		else {
			x := l.tw - 14 - l.sh - 16 - l.fw - 2 * gap
			y0 := l.cy - l.fh * 1.4
			for i in 0 .. n {
				out << Rect{x + f32(i % 3) * gap, y0 + f32(i / 3) * l.fh * 0.6, l.fw, l.fh, false}
			}
		}
	}
	return out
}

fn (l Layout) draw_pile_rect() Rect {
	return Rect{l.cx - l.cw - 14, l.cy - l.ch / 2, l.cw, l.ch, false}
}

fn (l Layout) discard_rect() Rect {
	return Rect{l.cx + 14, l.cy - l.ch / 2, l.cw, l.ch, false}
}

fn (l Layout) neutral_rects(n int) []Rect {
	mut out := []Rect{}
	x0 := l.cx + l.cw + 40
	for i in 0 .. n {
		out << Rect{x0 + f32(i) * l.fw * 0.7, l.cy - l.fh / 2, l.fw, l.fh, false}
	}
	return out
}

// loc_rect is where an animation starts or ends.
fn (app &App) loc_rect(l Layout, loc engine.Loc) Rect {
	return match loc.kind {
		.draw_pile {
			l.draw_pile_rect()
		}
		.discard {
			l.discard_rect()
		}
		.neutral {
			Rect{l.cx + l.cw + 40, l.cy - l.fh / 2, l.fw, l.fh, false}
		}
		.field {
			r := app.field_rects(l, loc.seat, 1)
			r[0]
		}
		.hand {
			match loc.seat {
				engine.seat_south { Rect{l.cx - l.cw / 2, l.south_y, l.cw, l.ch, false} }
				engine.seat_north { Rect{l.cx - l.sw / 2, bar_h + 30, l.sw, l.sh, false} }
				engine.seat_west { Rect{14, l.cy - l.sw / 2, l.sh, l.sw, true} }
				else { Rect{l.tw - 14 - l.sh, l.cy - l.sw / 2, l.sh, l.sw, true} }
			}
		}
	}
}

fn (app &App) card_at(t engine.CardType, face bool, r Rect) {
	if r.side {
		app.draw_card_rotated(t, face, r.x + r.w / 2 - r.h / 2, r.y + r.h / 2 - r.w / 2,
			r.h, r.w, 90)
	} else {
		app.draw_card(t, face, r.x, r.y, r.w, r.h)
	}
}

// ── drawing ─────────────────────────────────────────────────────────────────

fn (mut app App) draw_game() {
	if isnil(app.game) {
		app.screen = .menu
		return
	}
	mut g := app.game
	g.mu.lock()
	app.draw_table(mut g)
	g.mu.unlock()
}

fn (app &App) me(g &engine.Game) &engine.Player {
	return g.players[engine.seat_south]
}

// visible_to_me: whether the person at South may see card `c` in `p`'s hand.
fn (app &App) visible_to_me(g &engine.Game, p &engine.Player, c int) bool {
	if p.seat == engine.seat_south || p.is_visible(c) {
		return true
	}
	return c in g.players[engine.seat_south].peeked
}

fn (mut app App) draw_table(mut g engine.Game) {
	l := app.layout()
	app.draw_felt()
	now := time.now().unix_milli()
	me := app.me(g)

	// Piles.
	dp := l.draw_pile_rect()
	if g.draw_pile.len > 0 {
		for i in 0 .. math.min(4, g.draw_pile.len / 40 + 1) {
			app.draw_card(engine.CardType{}, false, dp.x - f32(i) * 2, dp.y - f32(i) * 2,
				dp.w, dp.h)
		}
	} else {
		// Empty pile: an outline, like Solitaire's empty stock.
		app.ctx.draw_rect_empty(dp.x, dp.y, dp.w, dp.h, gg.Color{0, 80, 0, 255})
	}
	app.hit(dp.x, dp.y, dp.w, dp.h, 'draw_pile', 0)
	app.text_center(dp.x + dp.w / 2, dp.y + dp.h + 6, '${g.draw_pile.len}', 14, white,
		false)

	dr := l.discard_rect()
	top := g.visible_top()
	if top < 0 {
		app.ctx.draw_rect_empty(dr.x, dr.y, dr.w, dr.h, gg.Color{0, 80, 0, 255})
	}
	if top >= 0 {
		if g.recycle_piles.len > 0 && g.discard_pile.len > 0 {
			// The pile under the recycle pile peeks out.
			app.draw_card(g.deck[g.discard_pile.last()], true, dr.x - 8, dr.y + 6, dr.w,
				dr.h)
		}
		app.draw_card(g.deck[top], true, dr.x, dr.y, dr.w, dr.h)
		app.hit(dr.x, dr.y, dr.w, dr.h, 'see', top)
	}
	if g.recycle_piles.len > 0 {
		n := g.recycle_piles.last().pile.len
		app.text_center(dr.x + dr.w / 2, dr.y + dr.h + 6, 'Recycle pile: ${n}', 14, white,
			true)
	}
	// The card that counts for matching when it isn't the pile's top (a field card, a Horseman's Red 4).
	if g.has_top && (top < 0 || g.deck[top] != g.top_type) && g.round_is_active() {
		app.text_center(dr.x + dr.w / 2, dr.y - 22, 'Play on: ${g.top_type.name()}', 13,
			white, true)
	}

	// Color and direction.
	if g.show_indicator && g.round_is_active() {
		ix := l.cx
		iy := l.cy + l.ch / 2 + 52
		app.ctx.draw_rect_filled(ix - 20, iy - 20, 40, 40, color_of(g.curr_color))
		app.frame(ix - 22, iy - 22, 44, 44, true)
		arrow := if g.direction == .clockwise { '↻' } else { '↺' }
		app.text_center(ix, iy - 15, arrow, 24, if g.curr_color == .yellow {
			black
		} else {
			white
		}, true)
	}
	if g.apocalypse {
		app.text_center(l.cx, l.cy - l.ch / 2 - 56, 'THE APOCALYPSE: original Uno rules',
			18, gg.Color{255, 80, 60, 255}, true)
	}

	// Neutral field cards.
	nr := l.neutral_rects(g.neutral.len)
	for i, c in g.neutral {
		app.card_at(g.deck[c], true, nr[i])
		app.hit(nr[i].x, nr[i].y, nr[i].w, nr[i].h, 'see', c)
	}
	if g.neutral.len > 0 {
		app.text(nr[0].x, nr[0].y - 18, 'In play', 13, white, true)
	}

	// Players.
	for s in [engine.seat_north, engine.seat_west, engine.seat_east, engine.seat_south] {
		app.draw_player(g, l, s)
	}

	// Attack in progress.
	if g.has_attack() {
		a := g.attack
		mut what := a.card.short_name()
		if a.kind == .draw {
			what += ': ${a.amount}'
			if a.pile.len > 0 {
				what += ' + recycle pile (${a.pile.len})'
			}
		}
		msg := '${what}  →  ${g.seat_name(a.victim)}'
		tw := app.text_w(msg, 14, true) + 24
		app.bevel(l.cx - tw / 2, l.cy - l.ch / 2 - 58, tw, 26, false)
		app.text_center(l.cx, l.cy - l.ch / 2 - 53, msg, 14, gg.Color{160, 0, 0, 255},
			true)
	}

	app.draw_actions(g, l)
	app.draw_flies(mut g, l, now)
	if app.side_open {
		app.draw_sidebar(g, l)
	}
	app.draw_bars(g, l)

	// Jump-in window.
	if w := g.jump_window {
		if 0 in w.eligible {
			left := w.until - now
			bw := f32(360)
			bx := l.cx - bw / 2
			by := l.south_y - 96
			app.bevel(bx, by, bw, 46, false)
			app.text_center(l.cx, by + 6, 'Jump in! Click your ${w.on.short_name()}', 14,
				black, true)
			frac := f32(math.max(0, left)) / f32(math.max(1, g.config.jump_in_ms))
			app.ctx.draw_rect_filled(bx + 10, by + 28, bw - 20, 10, white)
			app.frame(bx + 10, by + 28, bw - 20, 10, true)
			app.ctx.draw_rect_filled(bx + 12, by + 30, (bw - 24) * frac, 6, win_navy)
		}
	}

	// Round over.
	if g.round_complete && !isnil(app.game) {
		app.draw_round_over(g, l)
	}

	// Prompts.
	if g.prompt_seat == 0 && g.pending_prompt.kind != .none_ {
		app.draw_prompt(g, l)
	} else if app.pick != .none_ {
		app.draw_local_pick(g, l)
	}
	_ = me
}

fn (mut app App) draw_player(g &engine.Game, l Layout, s int) {
	p := g.players[s]
	me := s == engine.seat_south
	rects := app.hand_rects(l, s, p.hand.len)
	mut hover_i := -1
	if me {
		for i := rects.len - 1; i >= 0; i-- {
			r := rects[i]
			if app.hovered(r.x, r.y, r.w, r.h) {
				hover_i = i
				break
			}
		}
	}
	for i, c in p.hand {
		mut r := rects[i]
		face := app.visible_to_me(g, p, c)
		if me {
			playable := g.can_play_now(0, c)
			mut lift := f32(0)
			if playable {
				lift += 14
			}
			if i == hover_i {
				lift += 12
			}
			r = Rect{r.x, r.y - lift, r.w, r.h, false}
			app.card_at(g.deck[c], true, r)
			app.hit(r.x, r.y, r.w, r.h + lift, 'play', c)
		} else {
			app.card_at(g.deck[c], face, r)
			if face {
				app.hit(r.x, r.y, r.w, r.h, 'see', c)
			}
		}
	}

	// Field cards.
	fr := app.field_rects(l, s, p.field.len)
	for i, c in p.field {
		app.card_at(g.deck[c], true, fr[i])
		app.hit(fr[i].x, fr[i].y, fr[i].w, fr[i].h, 'see', c)
	}

	// Name plate.
	mut label := p.name
	mut tags := []string{}
	match p.status {
		.finished {
			tags << if g.config.elimination { 'SAFE' } else { 'OUT' }
		}
		.removed {
			tags << 'REMOVED'
		}
		.teamed {
			tags << 'TEAMED WITH ${g.seat_name(p.teammate)}'
		}
		.active {}
	}
	if p.called_uno && p.hand.len in [1, 2] && p.status == .active && g.round_is_active() {
		tags << 'UNO!'
	}
	if p.death_clock >= 0 {
		tags << 'Death: ${p.death_clock}'
	}
	if g.prophet == s {
		tags << 'Prophet'
	}
	if g.plague_carrier == s {
		tags << 'Plague'
	}
	if p.teammate >= 0 && p.status == .active {
		tags << 'team'
	}
	if g.round_winner == s {
		tags << 'WINNER'
	}
	if g.round_loser == s {
		tags << 'LOSER'
	}
	if tags.len > 0 {
		label += '  ·  ' + tags.join(' · ')
	}
	current := g.curr == s && g.round_is_active()
	tw := app.text_w(label, 14, true) + 12
	mut lx := f32(0)
	mut ly := f32(0)
	match s {
		engine.seat_south {
			lx = 12
			ly = l.south_y - 24
			if rects.len > 0 && rects[0].x - tw - 10 < 12 {
				ly = l.south_y - 46
			}
		}
		engine.seat_north {
			lx = l.cx - tw / 2
			ly = bar_h + 6
		}
		engine.seat_west {
			lx = 12
			ly = bar_h + 34
		}
		else {
			lx = l.tw - tw - 12
			ly = bar_h + 34
		}
	}
	// Whose turn: highlighted like a selected item in Windows.
	if current {
		app.ctx.draw_rect_filled(lx, ly, tw, 20, win_navy)
	}
	col := if p.status != .active && !current { gg.Color{190, 220, 190, 255} } else { white }
	app.text(lx + 6, ly + 3, label, 14, col, true)
}

// ── buttons ─────────────────────────────────────────────────────────────────

fn (mut app App) draw_actions(g &engine.Game, l Layout) {
	me := app.me(g)
	mut items := [][]string{}
	if g.round_is_active() && me.active() {
		my_turn := g.deciding == 0 && g.awaiting == .action
		if my_turn && g.decision == .turn {
			if me.drawn_this_turn == -1 {
				items << ['Draw (D)', 'draw']
			} else {
				items << ['End turn', 'pass']
			}
		}
		if my_turn && g.decision == .answer {
			items << ['Take it (Space)', 'pass']
		}
		items << ['UNO! (U)', 'uno']
		if !g.apocalypse {
			items << ['Accuse...', 'accuse']
		}
		if my_turn && g.decision == .turn && g.invade_targets(me).len > 0 {
			items << ['Invade...', 'invade']
		}
		if my_turn && g.can_ask_prophet(me) {
			items << ['Ask Prophet...', 'prophet']
		}
		if my_turn && g.decision == .turn && g.can_change_color(me) {
			items << ['Change color...', 'color']
		}
	}
	if g.show_fast_forward && !g.fast_forward {
		items << ['Fast forward (F)', 'ff']
	}
	mut x := l.tw - 12
	y := l.south_y - 40
	for it in items.reverse() {
		bw := app.text_w(it[0], 14, false) + 24
		x -= bw
		hot := it[1] in ['draw', 'pass']
		app.button(x, y, bw, 26, it[0], it[1], 0, hot)
		x -= 6
	}
}

fn (mut app App) draw_round_over(g &engine.Game, l Layout) {
	mut title := 'No winner this round'
	if g.round_winner >= 0 {
		title = '${g.seat_name(g.round_winner)} wins the round!'
	} else if g.round_loser >= 0 {
		title = '${g.seat_name(g.round_loser)} loses the round!'
	}
	bw := f32(360)
	bh := f32(120)
	bx := l.cx - bw / 2
	by := l.cy - bh / 2
	app.dialog(bx, by, bw, bh, 'Round over')
	app.text_center(l.cx, by + 40, title, 16, black, true)
	if g.awaiting == .next_round {
		app.button(l.cx - 55, by + 78, 110, 28, 'Next round', 'next_round', 0, true)
	}
}

// ── prompts ─────────────────────────────────────────────────────────────────

fn (mut app App) panel(l Layout, w f32, h f32, title string) (f32, f32) {
	px := l.cx - w / 2
	py := l.cy - h / 2
	app.dialog(px, py, w, h, title)
	return px, py
}

fn (mut app App) draw_prompt(g &engine.Game, l Layout) {
	p := g.pending_prompt
	match p.kind {
		.color {
			app.draw_color_choice(l, 'Choose a color', 'prompt_color')
		}
		.victim {
			n := p.seats.len + if p.optional { 1 } else { 0 }
			px, py := app.panel(l, 420, 70 + f32(n) * 52, p.reason.question())
			mut y := py + 60
			for s in p.seats {
				mut label := g.seat_name(s)
				st := g.players[s].status
				if st == .active {
					label += '  (${g.players[s].hand.len} cards)'
				}
				app.button(px + 40, y, 340, 42, label, 'victim', s, false)
				y += 52
			}
			if p.optional {
				app.button(px + 40, y, 340, 42, 'None', 'victim', -1, false)
			}
		}
		.card {
			n := p.cards.len
			cw := l.cw * 0.9
			ch := l.ch * 0.9
			per_row := math.min(n, 7)
			rows := (n + per_row - 1) / per_row
			w := f32(per_row) * (cw + 10) + 50
			h := f32(rows) * (ch + 10) + 90 + if p.optional { f32(52) } else { f32(0) }
			px, py := app.panel(l, math.max(w, 360), h, p.reason.question())
			x0 := l.cx - (f32(per_row) * (cw + 10) - 10) / 2
			for i, c in p.cards {
				x := x0 + f32(i % per_row) * (cw + 10)
				y := py + 56 + f32(i / per_row) * (ch + 10)
				over := app.hovered(x, y, cw, ch)
				app.draw_card(g.deck[c], true, x, y - if over { f32(6) } else { f32(0) },
					cw, ch)
				app.hit(x, y, cw, ch, 'pick_card', c)
			}
			if p.optional {
				app.button(l.cx - 80, py + h - 56, 160, 40, 'None', 'pick_card', -1, false)
			}
			_ = px
		}
		.none_ {}
	}
}

fn (mut app App) draw_color_choice(l Layout, title string, id string) {
	px, py := app.panel(l, 420, 150, title)
	for i, c in engine.suits {
		x := px + 26 + f32(i) * 94
		y := py + 60
		over := app.hovered(x, y, 80, 70)
		app.bevel(x - 3, y - 3, 86, 76, over && app.mouse_down)
		app.ctx.draw_rect_filled(x, y, 80, 70, color_of(c))
		if over {
			app.ctx.draw_rect_empty(x + 3, y + 3, 74, 64, black)
		}
		app.hit(x, y, 80, 70, id, int(c))
	}
}

fn (mut app App) draw_local_pick(g &engine.Game, l Layout) {
	me := app.me(g)
	match app.pick {
		.accuse, .invade {
			options := if app.pick == .accuse {
				g.players.filter(it.seat != 0 && it.active()).map(it.seat)
			} else {
				g.invade_targets(me)
			}
			title := if app.pick == .accuse { 'Who has the Quitter?' } else { 'Who do you invade?' }
			px, py := app.panel(l, 420, 70 + f32(options.len + 1) * 52, title)
			mut y := py + 60
			id := if app.pick == .accuse { 'do_accuse' } else { 'do_invade' }
			for s in options {
				app.button(px + 40, y, 340, 42, g.seat_name(s), id, s, false)
				y += 52
			}
			app.button(px + 40, y, 340, 42, 'Cancel', 'cancel_pick', 0, false)
		}
		.prophet {
			mut specials := []engine.Special{}
			for t in app.types {
				if t.is_special() && t.special !in specials {
					specials << t.special
				}
			}
			cols := 4
			rows := (specials.len + cols - 1) / cols
			bw := f32(190)
			w := f32(cols) * (bw + 8) + 40
			h := f32(rows) * 38 + 130
			target := if g.prophet_target >= 0 { g.seat_name(g.prophet_target) } else { '?' }
			px, py := app.panel(l, w, h, 'Ask the Prophet: does ${target} have...')
			for i, sp in specials {
				x := px + 20 + f32(i % cols) * (bw + 8)
				y := py + 56 + f32(i / cols) * 38
				app.button(x, y, bw, 32, sp.name(), 'do_prophet', int(sp), false)
			}
			app.button(l.cx - 80, py + h - 52, 160, 38, 'Cancel', 'cancel_pick', 0, false)
		}
		.color {
			app.draw_color_choice(l, 'Change the color to...', 'do_color')
		}
		.none_ {}
	}
}

// ── animations ──────────────────────────────────────────────────────────────

fn (mut app App) draw_flies(mut g engine.Game, l Layout, now i64) {
	for f in g.flies {
		face := match f.to.kind {
			.discard, .field, .neutral { true }
			.hand { f.to.seat == 0 || app.visible_to_me(g, g.players[f.to.seat], f.card) }
			.draw_pile { false }
		}
		app.flies << ActiveFly{f, now, face}
	}
	g.flies = []
	mut keep := []ActiveFly{}
	for af in app.flies {
		dur := math.max(af.f.ms, 120)
		t := f32(now - af.start) / f32(dur)
		if t >= 1 {
			continue
		}
		keep << af
		a := app.loc_rect(l, af.f.from)
		b := app.loc_rect(l, af.f.to)
		e := 1 - (1 - t) * (1 - t)
		x := a.x + (b.x - a.x) * e
		y := a.y + (b.y - a.y) * e
		aw := if a.side { a.h } else { a.w }
		ah := if a.side { a.w } else { a.h }
		bw := if b.side { b.h } else { b.w }
		bh := if b.side { b.w } else { b.h }
		// A card coming off the draw pile turns over halfway.
		face := af.face && (af.f.from.kind != .draw_pile || t > 0.5)
		app.draw_card(g.deck[af.f.card], face, x, y, aw + (bw - aw) * e, ah + (bh - ah) * e)
	}
	app.flies = keep
}

// ── sidebar ─────────────────────────────────────────────────────────────────

fn (mut app App) draw_sidebar(g &engine.Game, l Layout) {
	x := l.tw
	app.bevel(x, bar_h, side_w, l.h - 2 * bar_h, false)
	app.ctx.draw_rect_filled(x + 8, bar_h + 8, side_w - 16, l.h - 2 * bar_h - 16, white)
	app.frame(x + 6, bar_h + 6, side_w - 12, l.h - 2 * bar_h - 12, true)
	mut y := bar_h + 14
	// Newest messages at the bottom; private ones only for me.
	lh := f32(18)
	bottom := l.h - bar_h - 12
	mut lines := []string{}
	mut colors := []gg.Color{}
	mut i := g.log.len - 1
	max_lines := int((bottom - y) / lh)
	for i >= 0 && lines.len < max_lines {
		m := g.log[i]
		i--
		if m.to >= 0 && m.to != 0 {
			continue
		}
		if m.kind in [.your_play, .jump_in_now] {
			continue
		}
		wrapped := app.wrap(m.text, 13, side_w - 36, false)
		col := if m.to == 0 || m.seat == 0 || m.other == 0 { win_navy } else { black }
		for j := wrapped.len - 1; j >= 0; j-- {
			lines << wrapped[j]
			colors << col
		}
	}
	mut ly := bottom - lh
	for k, line in lines {
		if ly < y {
			break
		}
		app.text(x + 14, ly, line, 13, colors[k], false)
		ly -= lh
	}
}

// draw_bars draws the menu bar on top and the status bar at the bottom.
fn (mut app App) draw_bars(g &engine.Game, l Layout) {
	app.ctx.draw_rect_filled(0, 0, l.w, bar_h, win_face)
	app.ctx.draw_rect_filled(0, bar_h - 1, l.w, 1, win_shadow)
	mut x := f32(4)
	log_label := if app.side_open { 'Hide log' } else { 'Show log' }
	for it in [['Game', 'back'], ['Rules', 'rules'], ['Options', 'options'], [log_label, 'log']] {
		w := app.text_w(it[0], 13, false) + 16
		if app.hovered(x, 1, w, bar_h - 2) {
			app.ctx.draw_rect_filled(x, 1, w, bar_h - 3, win_navy)
			app.text(x + 8, 4, it[0], 13, white, false)
		} else {
			app.text(x + 8, 4, it[0], 13, black, false)
		}
		app.hit(x, 1, w, bar_h - 2, it[1], 0)
		x += w
	}
	// Status bar: the latest event, and the scores.
	y := l.h - bar_h
	app.bevel(0, y, l.w, bar_h, false)
	mut scores := []string{}
	for p in g.players {
		n := if g.config.elimination { p.losses } else { p.wins }
		scores << '${p.name} ${n}'
	}
	right := (if g.config.elimination { 'Losses: ' } else { 'Wins: ' }) + scores.join('   ') +
		'   ·   Round ${g.round_number}'
	rw := app.text_w(right, 12, false) + 16
	app.frame(l.w - rw - 4, y + 2, rw, bar_h - 4, true)
	app.text(l.w - rw + 4, y + 5, right, 12, black, false)
	mut last := ''
	for i := g.log.len - 1; i >= 0; i-- {
		m := g.log[i]
		if (m.to < 0 || m.to == 0) && m.kind != .jump_in_now {
			last = m.text
			break
		}
	}
	app.frame(4, y + 2, l.w - rw - 12, bar_h - 4, true)
	app.text(10, y + 5, last, 12, black, false)
}

// ── input ───────────────────────────────────────────────────────────────────

fn (mut app App) game_click(h Hit) {
	if isnil(app.game) {
		return
	}
	mut g := app.game
	g.mu.lock()
	defer {
		g.mu.unlock()
	}
	me := g.players[0]
	match h.id {
		'play' {
			g.human_play(0, h.arg)
		}
		'see' {
			app.info = g.deck[h.arg]
			app.show_info = true
		}
		'draw_pile' {
			g.draw_pile_clicked(0)
		}
		'pass' {
			g.human_pass(0)
		}
		'draw' {
			g.draw_pile_clicked(0)
		}
		'uno' {
			g.human_action(0, engine.TurnAction{ kind: .call_uno })
		}
		'accuse' {
			app.pick = .accuse
		}
		'invade' {
			app.pick = .invade
		}
		'prophet' {
			app.pick = .prophet
		}
		'color' {
			app.pick = .color
		}
		'log' {
			app.side_open = !app.side_open
		}
		'rules' {
			app.screen = .rules
			app.scroll = 0
		}
		'options' {
			app.screen = .settings
		}
		'cancel_pick' {
			app.pick = .none_
		}
		'do_accuse' {
			app.pick = .none_
			g.human_action(0, engine.TurnAction{ kind: .accuse, target: h.arg })
		}
		'do_invade' {
			app.pick = .none_
			if g.can_invade(me, h.arg) {
				g.human_action(0, engine.TurnAction{ kind: .invade, target: h.arg })
			}
		}
		'do_prophet' {
			app.pick = .none_
			sp := unsafe { engine.Special(h.arg) }
			g.human_action(0, engine.TurnAction{
				kind:  .ask_prophet
				about: engine.special_type(sp)
			})
		}
		'do_color' {
			app.pick = .none_
			g.human_action(0, engine.TurnAction{
				kind:  .change_color
				color: unsafe { engine.CardColor(h.arg) }
			})
		}
		'next_round' {
			g.request_next_round()
		}
		'ff' {
			g.start_fast_forward()
		}
		'prompt_color' {
			g.submit_color(0, unsafe { engine.CardColor(h.arg) })
		}
		'victim' {
			g.submit_victim(0, h.arg)
		}
		'pick_card' {
			g.submit_card(0, h.arg)
		}
		else {}
	}
}

fn (mut app App) game_right_click() {
	if h := app.hit_at(app.mx, app.my) {
		if h.id in ['play', 'see', 'pick_card'] && h.arg >= 0 {
			app.info = app.deck[h.arg]
			app.show_info = true
		}
	}
}

fn (mut app App) game_key(k gg.KeyCode) {
	if isnil(app.game) {
		return
	}
	mut g := app.game
	g.mu.lock()
	defer {
		g.mu.unlock()
	}
	match k {
		.d {
			g.draw_pile_clicked(0)
		}
		.space, .enter {
			if g.awaiting == .next_round {
				g.request_next_round()
			} else {
				g.human_pass(0)
			}
		}
		.u {
			g.human_action(0, engine.TurnAction{ kind: .call_uno })
		}
		.l, .tab {
			app.side_open = !app.side_open
		}
		.f {
			if g.show_fast_forward {
				g.start_fast_forward()
			}
		}
		else {}
	}
}
