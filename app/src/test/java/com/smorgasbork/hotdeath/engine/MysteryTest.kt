package com.smorgasbork.hotdeath.engine

import com.smorgasbork.hotdeath.engine.CardType.*
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.yield
import org.junit.Assert.assertTrue
import org.junit.Test

class MysteryTest {

	/** SOUTH plays Mystery Draw on [top] (naming red), and the messages that follow are returned. */
	private fun playMysteryOn(top: CardType): List<GameMessage> = runBlocking {
		val g = gameAt(DeckType.STANDARD, top, CardColor.RED, listOf(WILD_MYSTERY, GREEN_2))
		val msgs = ArrayList<GameMessage>()
		g.listener = GameListener { e -> if (e is GameEvent.Message) msgs += e.message }
		val job = launch { g.run() }
		repeat(50) { yield() }
		g.humanPlay(Seat.SOUTH, g.southPlayer.hand.cards.first { it.type == WILD_MYSTERY })
		repeat(50) { yield() }
		g.submitColor(Seat.SOUTH, CardColor.RED)
		repeat(200) { yield() }
		job.cancel()
		msgs
	}

	@Test
	fun onANumberTheNextPlayerIsSentThatMany() {
		val msgs = playMysteryOn(RED_7)
		assertTrue(msgs.toString(), GameMessage.Attack(Seat.SOUTH, WILD_MYSTERY, 7, Seat.WEST, false) in msgs)
	}

	@Test
	fun onANonNumberItSaysItIsJustAWild() {
		val msgs = playMysteryOn(RED_S)
		assertTrue(msgs.toString(), GameMessage.MysteryNoNumber(Seat.SOUTH) in msgs)
		assertTrue(msgs.toString(), msgs.none { it is GameMessage.Attack })
	}
}
