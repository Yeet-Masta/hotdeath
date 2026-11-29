package com.smorgasbork.hotdeath.engine

/*
 * What each special card does once it lands on the discard pile.
 */

/** @param virtualPlayer true for the first card flipped onto the discard pile after dealing. */
internal suspend fun Game.handleSpecialCards(virtualPlayer: Boolean) {
	if (currColor == CardColor.WILD && !virtualPlayer) {
		currColor = cp.controller.chooseColor(this, cp)
		logger("${cp.seat} chose $currColor")
		announceIndicator(direction, currColor)
	}

	val curr = lastPlayedCard!!
	nextPlayerPreset = null

	when (curr.value) {
		CardValue.REVERSE -> {
			if (activePlayerCount == 2) currPlayer = nextPlayer()
			return
		}
		CardValue.REVERSE_SKIP -> {
			if (virtualPlayer) waitABit(2)
			currPlayer = nextPlayer()
			return
		}
		// Backstab: the player BEFORE the current one draws 2, then reverse
		CardValue.REVERSE_BACKSTAB -> {
			if (virtualPlayer) waitABit(2)
			val prev = getPlayerBefore(cp)
			if (prev !== currPlayer) forceDraw(prev, 2)
			changeDirection()
			if (activePlayerCount == 2) currPlayer = nextPlayer()
			return
		}
		// Swap: swap hands with the player before you, then reverse
		CardValue.REVERSE_SWAP -> {
			if (virtualPlayer) waitABit(2)
			val prev = getPlayerBefore(cp)
			if (prev !== currPlayer) {
				swapHands(cp, prev)
				message(GameMessage.Swap(cp.seat, prev.seat))
			}
			changeDirection()
			if (activePlayerCount == 2) currPlayer = nextPlayer()
			return
		}
		CardValue.SKIP, CardValue.SKIP_DOUBLE -> {
			if (virtualPlayer) waitABit(2)
			currPlayer = nextPlayer()
			if (curr.value == CardValue.SKIP_DOUBLE && activePlayerCount > 2) currPlayer = nextPlayer()
			return
		}
		CardValue.DRAW -> {
			if (virtualPlayer) waitABit(2) else currPlayer = nextPlayer()
			forceDraw(cp, 2)
			if (virtualPlayer) currPlayer = nextPlayer()
			return
		}
		CardValue.DRAW_SPREAD -> {
			handleSpreader(virtualPlayer)
			return
		}
		else -> {}
	}

	handleWildCards(curr, virtualPlayer)
	handleOtherSpecialCards(curr, virtualPlayer)
}

private suspend fun Game.handleSpreader(virtualPlayer: Boolean) {
	var everyone = virtualPlayer
	for (p in players) {
		if (p !== currPlayer && p.active && checkForShield(p.hand)) {
			nextPlayerPreset = p
			message(GameMessage.HasBlueShield(p.seat))
			currPlayer = nextPlayer()
			everyone = false
			break
		}
	}
	if (everyone) {
		waitABit(2)
		forceDraw(cp, 2)
	}
	for (i in 1 until activePlayerCount) {
		currPlayer = nextPlayer()
		forceDraw(cp, 2)
	}
	if (everyone) currPlayer = nextPlayer()
}

private fun Game.handleWildCards(curr: Card, virtualPlayer: Boolean) {
	val generator = if (virtualPlayer) null else currPlayer
	when (curr.type) {
		CardType.WILD_DRAW_FOUR, CardType.WILD_HOS -> {
			val stacked = penalty.isActive
			penalty.addCards(curr, 4, generator, if (virtualPlayer) currPlayer else getNextPlayer())
			announceAttack(curr, stacked)
			changed()
		}
		CardType.WILD_HD -> {
			val stacked = penalty.isActive
			penalty.addCards(curr, 8, generator, if (virtualPlayer) currPlayer else getNextPlayer())
			announceAttack(curr, stacked)
			changed()
		}
		CardType.WILD_MYSTERY -> if (!virtualPlayer) handleMysteryDraw()
		else -> {}
	}
}

/** Double Barrel skips one player; separate because it moves the turn first. */
private suspend fun Game.handleDoubleBarrel(curr: Card, virtualPlayer: Boolean) {
	val origin = currPlayer
	if (activePlayerCount > 2) currPlayer = nextPlayer()
	val stacked = penalty.isActive
	penalty.addCards(curr, 4,
		if (virtualPlayer) null else origin,
		if (virtualPlayer) currPlayer else getNextPlayer())
	announceAttack(curr, stacked)
	changed()
}

/** Mystery Draw: the next player draws the number it was played on (69 on the 69); on anything else it is a Wild. */
private fun Game.handleMysteryDraw() {
	val prev = prevCard ?: return
	val prevNum = prev.value.number
	val n = when {
		prev.type == CardType.YELLOW_69 -> 69
		prevNum != null && prevNum in 1..9 -> prevNum
		else -> 0
	}
	val card = lastPlayedCard
	if (n > 0 && card != null) {
		val stacked = penalty.isActive
		penalty.addCards(card, n, currPlayer, getNextPlayer())
		announceAttack(card, stacked)
	} else {
		currPlayer?.let { message(GameMessage.MysteryNoNumber(it.seat)) }
	}
	changed()
}

/** Tells everyone who threw a draw card, how many cards are now at stake and at whom. */
private fun Game.announceAttack(card: Card, stacked: Boolean) {
	val from = penalty.generatingPlayer ?: return
	val victim = penalty.victim ?: return
	message(GameMessage.Attack(from.seat, card.type, penalty.numCards, victim.seat, stacked))
}

private suspend fun Game.handleOtherSpecialCards(curr: Card, virtualPlayer: Boolean) {
	when (curr.type) {
		CardType.WILD_DB -> handleDoubleBarrel(curr, virtualPlayer)

		CardType.RED_0_HD -> {
			if (penalty.victim === currPlayer) {
				penalty.generatingPlayer = currPlayer
				penalty.victim = getNextPlayer()
				message(GameMessage.HolyDefender(penalty.victim!!.seat))
			}
		}

		CardType.RED_2_GLASNOST -> {
			if (cp.hand.isEmpty) return
			val victim = player(cp.controller.chooseVictim(this, cp, VictimReason.GLASNOST))
			penalty.setFaceup(curr, if (virtualPlayer) null else currPlayer, victim)
			nextPlayerPreset = victim
			changed()
		}

		CardType.RED_5_MAGIC -> {
			if (penalty.victim === currPlayer && penalty.hasHotDeath) {
				penalty.removeHotDeath()
				message(GameMessage.Magic5)
			}
		}

		CardType.GREEN_0_QUITTER -> {
			if (cp.hand.isEmpty) return
			if (activePlayerCount > 2) {
				if (virtualPlayer) penalty.setEject(curr, null, currPlayer)
				else penalty.setEject(curr, currPlayer, getNextPlayer())
				changed()
			}
		}

		CardType.GREEN_3_AIDS -> {
			if (penalty.victim === currPlayer) {
				val g = penalty.generatingPlayer
				penalty.victim = g
				penalty.generatingPlayer = currPlayer
				penalty.secondaryVictim = currPlayer
				nextPlayerPreset = g
			}
		}

		CardType.BLUE_0_FUCK_YOU -> handleFuckYou()

		CardType.YELLOW_1_MAD -> {
			if (cp.hand.isEmpty) return
			if (activePlayerCount > 3) {
				val victim = player(cp.controller.chooseVictim(this, cp, VictimReason.MAD))
				penalty.setEject(curr, currPlayer, victim)
				penalty.secondaryVictim = currPlayer
				changed()
			}
		}

		// Clone: repeat the effect of the previous card onto the next player.
		CardType.GREEN_2_CLONE, CardType.YELLOW_2_CLONE -> {
			if (!virtualPlayer && prevCard != null) handleClone()
		}

		// Ping: chosen player draws exactly 1 card. Unblockable.
		CardType.BLUE_1_PING -> {
			if (!virtualPlayer) ping()
		}

		else -> {}
	}
}

private suspend fun Game.ping() {
	val from = cp
	val victim = player(from.controller.chooseVictim(this, from, VictimReason.PING))
	message(GameMessage.Ping(from.seat, victim.seat))
	// Bypasses all shields and modifiers per rules.
	val drawn = drawFromPile()
	if (drawn != null) {
		victim.hand.add(drawn)
		victim.voids.clear()
		emit(GameEvent.CardDrawn(drawn, victim.seat, victim.hand.isVisible(drawn), animMs()))
		waitABit(15)
	}
	waitABit(2)
}

/** Swap the held cards of two players. Table cards are not swapped, per rules. */
private fun Game.swapHands(a: Player, b: Player) {
	val cardsA = a.hand.heldCards.toList()
	val cardsB = b.hand.heldCards.toList()
	for (c in cardsA) a.hand.remove(c)
	for (c in cardsB) b.hand.remove(c)
	for (c in cardsB) a.hand.add(c)
	for (c in cardsA) b.hand.add(c)
	a.voids.clear()
	b.voids.clear()
	changed()
}

/**
 * Clone effect: re-apply the previous card's effect, aimed at the next player.
 *
 * Not cloneable (no effect): Clone itself (no chains), AIDS, the 69,
 * Blue Shield, Magic 5 and plain number cards.
 */
private suspend fun Game.handleClone() {
	val prev = prevCard ?: return
	val prevVal = prev.value
	if (prevVal == CardValue.CLONE) return

	message(GameMessage.Clone(prev.type))

	when {
		prevVal == CardValue.WILD_DRAW -> {
			if (prev.type == CardType.WILD_MYSTERY) {
				handleMysteryDraw()
			} else {
				val amt = if (prev.type == CardType.WILD_HD) 8 else 4
				penalty.addCards(prev, amt, currPlayer, getNextPlayer())
				changed()
			}
		}
		prevVal == CardValue.DRAW -> {
			penalty.addCards(prev, 2, currPlayer, getNextPlayer())
			changed()
		}
		prevVal == CardValue.DRAW_SPREAD -> handleSpreader(false)
		prevVal.isSkipFamily || prevVal == CardValue.REVERSE_SKIP -> {
			currPlayer = nextPlayer()
			if (prevVal == CardValue.SKIP_DOUBLE && activePlayerCount > 2) currPlayer = nextPlayer()
		}
		prevVal == CardValue.REVERSE || prevVal == CardValue.REVERSE_BACKSTAB || prevVal == CardValue.REVERSE_SWAP -> {
			changeDirection()
			val before = getPlayerBefore(cp)
			if (prevVal == CardValue.REVERSE_BACKSTAB && before !== currPlayer) forceDraw(before, 2)
			if (prevVal == CardValue.REVERSE_SWAP && before !== currPlayer) {
				swapHands(cp, before)
				message(GameMessage.Swap(cp.seat, before.seat))
			}
			if (activePlayerCount == 2) currPlayer = nextPlayer()
		}
		prev.type == CardType.RED_2_GLASNOST -> {
			if (cp.hand.isEmpty) return
			val victim = player(cp.controller.chooseVictim(this, cp, VictimReason.GLASNOST))
			penalty.setFaceup(prev, currPlayer, victim)
			nextPlayerPreset = victim
			changed()
		}
		prev.type == CardType.GREEN_0_QUITTER -> {
			if (activePlayerCount > 2) {
				penalty.setEject(prev, currPlayer, getNextPlayer())
				changed()
			}
		}
		prev.type == CardType.YELLOW_1_MAD -> {
			if (cp.hand.isEmpty) return
			if (activePlayerCount > 3) {
				val victim = player(cp.controller.chooseVictim(this, cp, VictimReason.MAD))
				penalty.setEject(prev, currPlayer, victim)
				penalty.secondaryVictim = currPlayer
				changed()
			}
		}
		prev.type == CardType.RED_0_HD -> {
			if (penalty.isActive && penalty.victim === currPlayer) {
				penalty.generatingPlayer = currPlayer
				penalty.victim = getNextPlayer()
				message(GameMessage.HolyDefender(penalty.victim!!.seat))
			}
		}
		prev.type == CardType.BLUE_0_FUCK_YOU -> {
			if (penalty.isActive && penalty.victim === currPlayer) {
				val g = penalty.generatingPlayer ?: getNextPlayer()
				penalty.victim = g
				penalty.generatingPlayer = currPlayer
				message(GameMessage.SendingPenalty(g.seat))
			}
		}
		prev.type == CardType.BLUE_1_PING -> {
			if (cp.hand.isEmpty) return
			ping()
		}
	}
}

private suspend fun Game.handleFuckYou() {
	if (penalty.victim !== currPlayer) return
	val g = penalty.generatingPlayer ?: getNextPlayer()
	penalty.victim = g
	penalty.generatingPlayer = currPlayer

	val origType = penalty.origCard?.type
	if (origType == CardType.WILD_DB && activePlayerCount > 2 && g !== getNextPlayer()) {
		currPlayer = nextPlayer()
	} else if (origType == CardType.RED_2_GLASNOST) {
		nextPlayerPreset = g
		currPlayer = nextPlayer()
	}
	message(GameMessage.SendingPenalty(g.seat))
}
