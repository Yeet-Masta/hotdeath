package com.smorgasbork.hotdeath.engine

/*
 * Settling attacks: drawing penalty cards, playing face up, and ejection.
 */

internal suspend fun Game.assessPenalty() {
	if (!penalty.isActive) return
	val victim = penalty.victim
	val victim2 = penalty.secondaryVictim
	if (victim == null && victim2 == null) return

	when (penalty.type) {
		PenaltyType.CARD -> assessCardPenalty(victim, victim2)
		PenaltyType.FACEUP -> assessFaceUpPenalty(victim, victim2)
		PenaltyType.EJECT -> assessEjectPenalty(victim, victim2)
		PenaltyType.NONE -> {}
	}
	penalty.reset()
	changed()
}

private suspend fun Game.assessCardPenalty(victim: Player?, victim2: Player?) {
	var numCards = penalty.numCards
	if (victim2 != null) numCards = (numCards + 1) / 2
	val reason = penalty.origCard?.type

	if (victim != null) {
		message(GameMessage.TakesPenalty(victim.seat, numCards, reason))
		forceDraw(victim, numCards)
	} else {
		waitABit(2)
	}

	if (victim2 != null) {
		if (currPlayer !== victim2) {
			nextPlayerPreset = victim2
			currPlayer = nextPlayer()
		}
		val numCards2 = penalty.numCards / 2
		message(GameMessage.TakesPenalty(victim2.seat, numCards2, reason))
		forceDraw(victim2, numCards2)
	}
}

private suspend fun Game.assessFaceUpPenalty(victim: Player?, victim2: Player?) {
	if (victim != null) {
		placeOnTable(victim)
		if (players.any { it.isHuman }) message(GameMessage.FaceUp(victim.seat))
	}
	if (victim2 != null) {
		if (currPlayer !== victim2) {
			nextPlayerPreset = victim2
			currPlayer = nextPlayer()
		}
		placeOnTable(victim2)
		if (players.any { it.isHuman }) message(GameMessage.FaceUp(victim2.seat))
	} else {
		nextPlayerPreset = penalty.generatingPlayer ?: dealer
		currPlayer = nextPlayer()
	}
}

private suspend fun Game.assessEjectPenalty(victim: Player?, victim2: Player?) {
	if (victim != null) {
		message(GameMessage.EjectedBy(victim.seat, penalty.generatingPlayer?.seat))
		ejectPlayer(victim)
	}
	if (victim2 != null) ejectPlayer(victim2)

	if (activePlayerCount == 1) {
		penalty.reset()
		val last = players.first { it.active }
		last.hand.clear()
		finishRound(last)
	}
}

private suspend fun Game.ejectPlayer(p: Player) {
	nextPlayerPreset = p
	currPlayer = nextPlayer()
	p.active = false
	message(GameMessage.Ejected(p.seat))
	if (p.isHuman && !anyHumanActive) setShowFastForward(true)
	changed()
}

/** Makes `p` draw `n` cards as a penalty (Luck of the Irish saves one). */
internal suspend fun Game.forceDraw(p: Player, n: Int) {
	var numCards = n
	if (numCards <= 0) return

	val irish = p.hand.cards.firstOrNull { it.type == CardType.GREEN_4_IRISH }
	if (irish != null) {
		numCards--
		p.hand.reveal(irish)
		message(GameMessage.LuckOfIrish)
	}

	message(GameMessage.Drawing(p.seat, numCards))
	logger("${p.seat} draws $numCards")

	if (numCards > drawPile.size) rolloverDiscardPile()

	forceDrawing = true
	var notEnough = false
	for (i in 0 until numCards) {
		val c = drawFromPile()
		if (c == null) {
			notEnough = true
			break
		}
		p.hand.add(c)
		p.voids.clear()
		emit(GameEvent.CardDrawn(c, p.seat, p.hand.isVisible(c), animMs()))
		waitABit(15)
	}
	waitABit(2)
	forceDrawing = false

	if (notEnough) message(GameMessage.DiscardEmpty)
}

internal fun Game.checkForShield(h: Hand): Boolean {
	val shield = h.cards.firstOrNull { it.type == CardType.BLUE_2_SHIELD } ?: return false
	h.reveal(shield)
	return true
}
