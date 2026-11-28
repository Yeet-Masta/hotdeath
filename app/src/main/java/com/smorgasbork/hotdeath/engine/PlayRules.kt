package com.smorgasbork.hotdeath.engine

/*
 * Which cards may be played when. Pure reads of the table: nothing here
 * changes the game.
 */

fun Game.checkCard(h: Hand, c: Card): Boolean = evaluate(h, c) != PlayCheck.INVALID

fun Game.hasValidCards(h: Hand): Boolean = h.cards.any { checkCard(h, it) }

/** Whether `c` may be played from `h` right now, and whether it defends against an attack. */
fun Game.evaluate(h: Hand, c: Card): PlayCheck {
	if (c !in h) return PlayCheck.INVALID
	val curr = lastPlayedCard ?: return PlayCheck.INVALID

	if (penalty.isActive) return evaluateUnderPenalty(c, curr)

	val currVal = curr.value
	val checkVal = c.value

	// 69 interplay: 6↔9 if the player holds the 69 card
	if ((checkVal == CardValue.SIX && currVal == CardValue.NINE) || (checkVal == CardValue.NINE && currVal == CardValue.SIX)) {
		if (h.has(CardType.YELLOW_69)) return PlayCheck.VALID
	}

	if (c.type == CardType.YELLOW_0_SHITTER) {
		return if (curr.type == CardType.RED_0_HD || curr.type == CardType.RED_5_MAGIC || h.size == 1)
			PlayCheck.VALID else PlayCheck.INVALID
	}

	val sixOrNine = setOf(CardValue.SIX, CardValue.NINE)
	if (curr.type == CardType.YELLOW_69 && checkVal in sixOrNine) return PlayCheck.VALID
	if (c.type == CardType.YELLOW_69 && currVal in sixOrNine) return PlayCheck.VALID
	if (c.type == CardType.RED_5_MAGIC) return PlayCheck.VALID

	// Variants play on each other: Draw/Spreader, Skip/Double Skip,
	// and every Reverse variant (Reverse, Skip-Reverse, Backstab, Swap).
	if (currVal.isDrawFamily && checkVal.isDrawFamily) return PlayCheck.VALID
	if (currVal.isSkipFamily && checkVal.isSkipFamily) return PlayCheck.VALID
	if (currVal.isReverseFamily && checkVal.isReverseFamily) return PlayCheck.VALID
	// Clone can be played on anything
	if (checkVal == CardValue.CLONE) return PlayCheck.VALID

	if (standardRules && h.hasColorMatch(currColor) && checkVal == CardValue.WILD_DRAW) return PlayCheck.INVALID

	return if (c.color == currColor || c.color == CardColor.WILD || currColor == CardColor.WILD || checkVal == currVal)
		PlayCheck.VALID else PlayCheck.INVALID
}

private fun Game.evaluateUnderPenalty(c: Card, curr: Card): PlayCheck {
	// AIDS cannot be defended against.
	if (curr.type == CardType.GREEN_3_AIDS) return PlayCheck.INVALID
	val orig = penalty.origCard ?: return PlayCheck.INVALID

	// Holy Defender, Fuck You, and AIDS can defend against most attacks.
	val isDefender = c.type == CardType.BLUE_0_FUCK_YOU || c.type == CardType.RED_0_HD || c.type == CardType.GREEN_3_AIDS
	val origIsAttack = (orig.value == CardValue.WILD_DRAW && orig.type != CardType.WILD_HOS)
			|| orig.type == CardType.GREEN_0_QUITTER
			|| orig.type == CardType.RED_2_GLASNOST
	if (isDefender && origIsAttack) return PlayCheck.DEFENDER

	// Stack wild-draws (except on HOS / Mystery).
	if (!standardRules
		&& penalty.secondaryVictim == null
		&& orig.value == CardValue.WILD_DRAW
		&& orig.type != CardType.WILD_HOS
		&& orig.type != CardType.WILD_MYSTERY
		&& c.value == CardValue.WILD_DRAW
		&& c.type != CardType.WILD_MYSTERY) {
		return PlayCheck.DEFENDER
	}

	// Magic 5 defends specifically against Hot Death.
	return if (c.type == CardType.RED_5_MAGIC && penalty.hasHotDeath && curr.type != CardType.WILD_HOS)
		PlayCheck.DEFENDER else PlayCheck.INVALID
}

/** Why [c] cannot be played from [h] now (assumes [checkCard] said no). */
fun Game.whyInvalid(h: Hand, c: Card): NoGoodReason {
	val curr = lastPlayedCard
	if (penalty.isActive) {
		return if (curr?.type == CardType.GREEN_3_AIDS) NoGoodReason.Aids
		else NoGoodReason.UnderAttack(penalty.numCards)
	}
	if (c.type == CardType.YELLOW_0_SHITTER) return NoGoodReason.Shitter
	if (standardRules && c.value == CardValue.WILD_DRAW && h.hasColorMatch(currColor)) return NoGoodReason.HoldsColor(currColor)
	return NoGoodReason.NoMatch(currColor, curr?.type)
}
