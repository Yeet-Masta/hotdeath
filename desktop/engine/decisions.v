module engine

// Decisions that go to a person (through the UI) or to the computer player.

fn (mut g Game) choose_color(s int) CardColor {
	if !g.players[s].human {
		return g.ai_choose_color(s)
	}
	g.begin_prompt(Prompt{ kind: .color }, s)
	r := g.wait_reply(.color)
	g.end_prompt()
	return r.color
}

// choose_victim: -1 only when `optional` (or no options).
fn (mut g Game) choose_victim(s int, reason Reason, options []int, optional bool) int {
	if options.len == 0 {
		return -1
	}
	if !g.players[s].human {
		return g.ai_choose_victim(s, reason, options)
	}
	// Only one choice: take it.
	if options.len == 1 && !optional {
		return options[0]
	}
	g.begin_prompt(Prompt{
		kind:     .victim
		reason:   reason
		seats:    options
		optional: optional
	}, s)
	r := g.wait_reply(.victim)
	g.end_prompt()
	if r.seat < 0 && !optional {
		return options[0]
	}
	return r.seat
}

// choose_card: -1 only when `optional` (or no options).
fn (mut g Game) choose_card(s int, reason Reason, options []int, optional bool) int {
	if options.len == 0 {
		return -1
	}
	if !g.players[s].human {
		return g.ai_choose_card(s, reason, options, optional)
	}
	if options.len == 1 && !optional {
		return options[0]
	}
	g.begin_prompt(Prompt{
		kind:     .card
		reason:   reason
		cards:    options
		optional: optional
	}, s)
	r := g.wait_reply(.card)
	g.end_prompt()
	if r.card < 0 && !optional {
		return options[0]
	}
	return r.card
}
