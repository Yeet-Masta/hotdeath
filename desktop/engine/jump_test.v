module engine

import time

struct WindowResult {
mut:
	done bool
	seat int = -1
	card int = -1
}

fn open_window(mut g Game, eligible map[int][]int, mut res WindowResult) {
	g.mu.lock()
	if r := g.reaction_window(plain(.red, .five), eligible) {
		res.seat = r.seat
		res.card = r.card
	}
	res.done = true
	g.mu.unlock()
}

// A person clicking a wrong card in the jump-in window draws 2; the right card jumps in.
fn test_human_jump_in_window() {
	mut g := new_game(Config{
		human_seats:  [0]
		jump_in_ms:   3000
		pause_length: 0
		seed:         5
	})
	g.reset_round()
	g.dealer = 3
	// Only seat 0 is eligible, so no computer can win the race.
	red5 := g.deck.index(plain(.red, .five))
	blue7 := g.deck.index(plain(.blue, .seven))
	remove_from(mut g.draw_pile, red5)
	remove_from(mut g.draw_pile, blue7)
	g.players[0].hand = [red5, blue7]
	mut res := &WindowResult{}
	spawn open_window(mut g, {
		0: [red5]
	}, mut res)
	// Wait for the window to open.
	for {
		g.mu.lock()
		open := g.jump_window != none && g.awaiting == .jump
		g.mu.unlock()
		if open {
			break
		}
		time.sleep(2 * time.millisecond)
	}
	g.mu.lock()
	g.human_play(0, blue7) // wrong card
	g.human_play(0, red5) // right card
	g.mu.unlock()
	for {
		g.mu.lock()
		done := res.done
		g.mu.unlock()
		if done {
			break
		}
		time.sleep(5 * time.millisecond)
	}
	assert res.seat == 0
	assert res.card == red5
	// The wrong click cost 2 cards.
	assert g.players[0].hand.len == 4
	assert g.log.any(it.kind == .wrong_jump_in)
}
