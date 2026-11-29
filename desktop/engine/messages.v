module engine

// Msg lists every kind of announcement. Which fields of GameMessage are used is noted per kind.
pub enum Msg {
	dealing // seat = dealer, n = cards each
	tap_draw_pile
	your_play         // seat (private)
	your_answer       // seat (private), card = attack card, n = cards
	jump_in_now       // seat (private), card
	card_no_good      // seat (private)
	draws_card        // seat
	drawing           // seat, n
	takes_attack      // seat, n, card
	jumped_in         // seat, card
	wrong_jump_in     // seat
	calls_uno         // seat
	caught_no_uno     // seat = caught, other = caller
	false_uno         // seat
	cannot_win_no_uno // seat
	round_winner      // seat
	round_loser       // seat (elimination mode)
	round_no_winner
	player_out        // seat (finished, elimination mode)
	removed           // seat, other = by whom (nullable), card = how
	revived           // seat, other = by whom
	revive_blocked    // seat = who blocked, other = target
	shuffling_discard // n
	discard_empty
	blocked        // seat = blocker, card = blocking card
	shield_absorbs // seat
	shield_breaks  // seat
	immune         // seat (Yin and Yang)
	sent_back      // seat = new victim
	redirected     // seat = new victim, other = by whom
	dodged         // seat = dodger, other = new victim
	split          // seat = AIDS player, other = partner, n = total
	magic_5        // seat, n = cards removed
	stacked        // seat, n = total
	penn_state     // seat
	skipped        // seat
	face_up        // seat
	ping           // seat = from, other = to
	gift           // seat = from, other = to
	gold_coin_up   // seat
	gold_coin_down // seat
	swap           // seat, other
	clone          // card = what was cloned
	communism
	i_dont_like_these // seat
	chosen_one        // seat
	flood
	field_active  // seat (-1 = neutral), card
	field_removed // seat (-1 = neutral), card
	virus         // seat = infected
	cured         // seat
	death_clock   // seat, n = turns left
	famine_draw   // seat, n
	war_color     // seat, card = the card that sets the banned color
	plague_draw   // seat, n
	plague_over   // seat = carrier
	team_up       // seat = keeps hand, other = joins
	invasion      // seat = attacker, other = defender
	invasion_won  // seat = winner, other = loser
	invasion_tie
	conqueror        // seat
	color_change     // seat
	prophet_sees     // seat = prophet, other = whose hand
	prophet_question // seat = asker, other = about, card = what
	prophet_yes
	prophet_no
	accuses          // seat = accuser, other = accused
	accusation_right // seat = accused
	accusation_wrong // seat = accuser
	caught_quitter   // seat = holder
	recycling        // seat = who started it
	recycle_dump     // seat, n
	apocalypse
	direction // reverse, for announcements
	plays     // seat, card
}

// GameMessage is something the UI should show. `to` >= 0 means only that seat sees it.
pub struct GameMessage {
pub:
	kind  Msg
	seat  int = -1
	other int = -1
	n     int
	card  CardType
	to    int = -1
	text  string
}

// format turns a message into English, naming seats with `names`.
pub fn format_message(kind Msg, seat string, other string, n int, card string) string {
	return match kind {
		.dealing { '${seat} deals ${n} cards each' }
		.tap_draw_pile { 'Click the draw pile (or Next Round) for the next round' }
		.your_play { 'Your play' }
		.your_answer { 'You are attacked by ${card}: answer or take it' }
		.jump_in_now { 'Jump in with your ${card}!' }
		.card_no_good { "You can't play that card" }
		.draws_card { '${seat} draws a card' }
		.drawing { '${seat} draws ${n}' }
		.takes_attack { '${seat} takes ${card} (${n})' }
		.jumped_in { '${seat} jumps in with ${card}!' }
		.wrong_jump_in { '${seat} jumped in with the wrong card: draw 2' }
		.calls_uno { '${seat}: UNO!' }
		.caught_no_uno { '${other} caught ${seat} without UNO: draw 2' }
		.false_uno { 'False UNO call by ${seat}: draw 2' }
		.cannot_win_no_uno { '${seat} went out without calling UNO: draw 2' }
		.round_winner { '${seat} wins the round!' }
		.round_loser { '${seat} is last and loses the round!' }
		.round_no_winner { 'No winner this round: nobody can make a move' }
		.player_out { '${seat} is out!' }
		.removed { '${seat} is out of the round (${card})' }
		.revived { '${seat} is back from the dead!' }
		.revive_blocked { '${seat} stops ${other} coming back' }
		.shuffling_discard { 'Shuffling ${n} cards into the draw pile' }
		.discard_empty { 'No cards left to draw' }
		.blocked { '${seat} blocks it with ${card}' }
		.shield_absorbs { "${seat}'s Blue Shield absorbs it" }
		.shield_breaks { "${seat}'s Blue Shield breaks" }
		.immune { '${seat} is immune (Yin and Yang)' }
		.sent_back { 'Fuck You! It goes back to ${seat}' }
		.redirected { '${other} sends it to ${seat}' }
		.dodged { '${seat} dodges onto ${other}' }
		.split { '${seat} splits ${n} cards with ${other}' }
		.magic_5 { "${seat}'s Magic 5 removes ${n}" }
		.stacked { '${seat} stacks: ${n}' }
		.penn_state { '${seat} plays Penn State!' }
		.skipped { '${seat} is skipped' }
		.face_up { "${seat}'s hand is face up" }
		.ping { '${seat} pings ${other}' }
		.gift { '${seat} gives ${other} a card' }
		.gold_coin_up { "${seat}'s Gold Coin lands face up" }
		.gold_coin_down { "${seat}'s Gold Coin lands face down" }
		.swap { '${seat} and ${other} swap hands' }
		.clone { 'Clone repeats ${card}' }
		.communism { 'Communism! Everyone shares' }
		.i_dont_like_these { "${seat} doesn't like these" }
		.chosen_one { '${seat} is the Chosen One' }
		.flood { 'The Flood washes the table' }
		.field_active { '${card} is in play' }
		.field_removed { '${card} is gone' }
		.virus { '${seat} is infected' }
		.cured { '${seat} is cured' }
		.death_clock { '${seat} has ${n} turns to live' }
		.famine_draw { '${seat} draws ${n} (Famine)' }
		.war_color { "${seat} may not play ${card}'s color" }
		.plague_draw { '${seat} draws ${n} (Plague)' }
		.plague_over { 'The Plague ends' }
		.team_up { '${other} joins ${seat} (Yin and Yang)' }
		.invasion { '${seat} invades ${other}!' }
		.invasion_won { '${seat} beats ${other}' }
		.invasion_tie { 'The armies tie' }
		.conqueror { '${seat} is the Conqueror!' }
		.color_change { '${seat} changes the color' }
		.prophet_sees { "The Prophet (${seat}) sees ${other}'s hand" }
		.prophet_question { '${seat} asks: does ${other} have ${card}?' }
		.prophet_yes { 'The Prophet says yes' }
		.prophet_no { 'The Prophet says no' }
		.accuses { '${seat} accuses ${other} of holding Quitter!' }
		.accusation_right { '${seat} had the Quitter!' }
		.accusation_wrong { '${seat} was wrong!' }
		.caught_quitter { '${seat} is caught with the Quitter' }
		.recycling { '${seat} starts recycling' }
		.recycle_dump { '${seat} picks up the recycle pile (${n})' }
		.apocalypse { 'The Apocalypse! Original Uno rules from now on' }
		.direction { 'Reverse!' }
		.plays { '${seat} plays ${card}' }
	}
}

// Reason says why a choice is being asked for.
pub enum Reason {
	ping
	glasnost
	gift
	death
	virus
	mad
	martyr
	ftpip
	gold_coin
	prophet
	necromancer
	invade
	accuse
	gift_card
	army
	chosen_one
	remove_horseman
}

pub fn (r Reason) question() string {
	return match r {
		.ping { 'Who gets pinged?' }
		.glasnost { 'Whose hand goes face up?' }
		.gift { 'Who gets the gift?' }
		.death { 'Who does Death come for?' }
		.virus { 'Who gets the Virus?' }
		.mad { 'Who goes with you?' }
		.martyr { 'Who gets your cards?' }
		.ftpip { 'Who takes the attack?' }
		.gold_coin { 'Who gets this card?' }
		.prophet { 'Whose hand do you look at?' }
		.necromancer { 'Who comes back?' }
		.invade { 'Who do you invade?' }
		.accuse { 'Who has the Quitter?' }
		.gift_card { 'Which card do you give?' }
		.army { 'Choose your army' }
		.chosen_one { 'Which card do you keep?' }
		.remove_horseman { 'Remove a Horseman?' }
	}
}
