package com.smorgasbork.hotdeath

import android.graphics.PointF
import android.graphics.RectF
import com.smorgasbork.hotdeath.engine.CardColor
import com.smorgasbork.hotdeath.engine.Seat
import kotlin.math.max
import kotlin.math.min

/** Where a run of cards starts on screen, and the step from one card to the next. */
internal class HandLayout(val x: Float, val y: Float, val dx: Float, val dy: Float, val rect: RectF)

/**
 * Sizes and anchor points of the table, all derived from the view's size.
 * Arrays are indexed by screen position (SOUTH = bottom = the viewer).
 *
 * Layout runs in two steps because the score text is sized from the cards:
 * [measureCards] first, then [place] with the measured text height.
 */
internal class TableGeometry {

	var cardW = 0f; private set
	var cardH = 0f; private set
	var badge = 0f; private set
	var emoW = 0f; private set
	var emoH = 0f; private set
	var winnerW = 0f; private set
	var winnerH = 0f; private set
	var stackStep = 0f; private set
	/** Most cards one row of a hand shows at once. */
	var maxCards = 7; private set
	/** Where game messages should be shown (top of the viewer's area). */
	var messageAnchorY = 0; private set

	private var spacing = 0f
	private var spacingSouth = 0f

	val ptSeat = Array(4) { PointF() }
	val ptEmoticon = Array(4) { PointF() }
	val ptHeldOffsetBadge = Array(4) { PointF() }
	val ptTableOffsetBadge = Array(4) { PointF() }
	val ptHeldOverflowBadge = Array(4) { PointF() }
	val ptTableOverflowBadge = Array(4) { PointF() }
	val ptScore = Array(4) { PointF() }
	val ptPointer = PointF()
	val ptDrawPile = PointF()
	val ptDiscardPile = PointF()
	val ptDiscardBadge = PointF()
	val ptWinner = PointF()

	/** Sizes the cards for a [w] x [h] table with [bottomMargin] kept free below. */
	fun measureCards(w: Int, h: Int, density: Float, bottomMargin: Int) {
		// The table needs about 7 card widths across and 4.4 card heights down.
		val usableH = (h - bottomMargin).toFloat()
		cardH = min(usableH / 4.4f, w / 7f / CARD_ASPECT).coerceIn(40 * density, 140 * density)
		cardW = cardH * CARD_ASPECT
		badge = cardW * 27f / 52f
		emoW = cardW * 27f / 52f
		emoH = cardW * 20f / 52f
		winnerW = cardW * 201f / 52f
		winnerH = cardW * 48f / 52f
		stackStep = cardH / 40f
	}

	/** Places everything once the cards are sized; [textH] is the height of the score text. */
	fun place(w: Int, h: Int, bottomMarginExternal: Int, textH: Float) {
		val leftMargin = cardW / 4
		val rightMargin = cardW / 4
		var topMargin = cardH / 3
		var bottomMargin = cardH / 3 + bottomMarginExternal
		if (h < 4.5f * cardH) {
			topMargin = cardH / 4
			bottomMargin = cardH / 4 + bottomMarginExternal
		}

		spacing = cardW / 2
		spacingSouth = 2 * cardW / 3

		// Layout 1: N/S hands sit between the E/W hands.
		val maxHuman1 = ((w - 2 * cardW - 2 * leftMargin - 2 * rightMargin - cardW) / spacingSouth).toInt() + 1
		val maxComputer1 = ((h - topMargin - bottomMargin - textH * 1.2f - cardH) / spacing).toInt() + 1
		// Layout 2: E/W hands sit between the N/S hands.
		val maxHuman2 = ((w - leftMargin - rightMargin - cardW) / spacingSouth).toInt() + 1
		val maxComputer2 = ((h - 2 * cardH - 2 * topMargin - 2 * bottomMargin - cardH) / spacing).toInt() + 1
		maxCards = max(1, max(min(maxComputer1, maxHuman1), min(maxComputer2, maxHuman2)))

		val maxWidthHand = (maxCards - 1) * spacing + cardW
		val maxHeightHand = (maxCards - 1) * spacing + cardH
		val maxWidthHandHuman = (maxCards - 1) * spacingSouth + cardW
		val vertCentre = (h - bottomMargin + topMargin) / 2

		at(Seat.NORTH).set(w / 2f, topMargin)
		at(Seat.EAST).set(w - (cardW + rightMargin), vertCentre)
		at(Seat.SOUTH).set(w / 2f, h - (cardH + bottomMargin))
		at(Seat.WEST).set(leftMargin, vertCentre)

		ptPointer.set(w / 2f, vertCentre)
		ptDrawPile.set(w / 2f - cardW * 5 / 4, (h - bottomMargin + topMargin - cardH) / 2)
		ptDiscardPile.set(w / 2f + cardW / 4, ptDrawPile.y)
		ptDiscardBadge.set(ptDiscardPile.x + cardW - badge / 2, ptDiscardPile.y + cardH - badge / 2)

		val south = at(Seat.SOUTH)
		ptWinner.set(south.x - winnerW / 2, south.y - cardH / 2 * 3 - winnerH * 5 / 4)
		messageAnchorY = (south.y - 3 * cardH / 4).toInt()

		placeEmoticons()
		placeBadges(maxWidthHand, maxHeightHand, maxWidthHandHuman)
		placeScores(maxHeightHand, textH)
	}

	private fun at(p: Seat) = ptSeat[p.index]

	private fun placeEmoticons() {
		val n = at(Seat.NORTH); val e = at(Seat.EAST); val s = at(Seat.SOUTH); val w = at(Seat.WEST)
		ptEmoticon[Seat.NORTH.index].set(n.x - emoW / 2, n.y + cardH * 11 / 10)
		ptEmoticon[Seat.EAST.index].set(e.x - emoW - cardW / 10, e.y - emoH / 2)
		ptEmoticon[Seat.SOUTH.index].set(s.x - emoW / 2, s.y - emoH - cardH / 10)
		ptEmoticon[Seat.WEST.index].set(w.x + cardW * 11 / 10, w.y - emoH / 2)
	}

	private fun placeBadges(maxWidthHand: Float, maxHeightHand: Float, maxWidthHandHuman: Float) {
		val b = badge
		fun put(p: Seat, heldOff: PointF, tableDx: Float, tableDy: Float, heldOver: PointF) {
			val i = p.index
			ptHeldOffsetBadge[i].set(heldOff)
			ptTableOffsetBadge[i].set(heldOff.x + tableDx, heldOff.y + tableDy)
			ptHeldOverflowBadge[i].set(heldOver)
			ptTableOverflowBadge[i].set(heldOver.x + tableDx, heldOver.y + tableDy)
		}
		val n = at(Seat.NORTH)
		put(Seat.NORTH, PointF(n.x - maxWidthHand / 2 - b / 2, n.y - b / 2), 0f, cardH * 3 / 2,
			PointF(n.x + maxWidthHand / 2 - b / 2, n.y - b / 2))
		val e = at(Seat.EAST)
		put(Seat.EAST, PointF(e.x + cardW - b / 2, e.y - maxHeightHand / 2 - b / 2), -cardW * 3 / 2, 0f,
			PointF(e.x + cardW - b / 2, e.y + maxHeightHand / 2 - b / 2))
		val s = at(Seat.SOUTH)
		put(Seat.SOUTH, PointF(s.x - maxWidthHandHuman / 2 - b / 2, s.y + cardH - b / 2), 0f, -cardH * 5 / 3,
			PointF(s.x + maxWidthHandHuman / 2 - b / 2, s.y + cardH - b / 2))
		val w = at(Seat.WEST)
		put(Seat.WEST, PointF(w.x - b / 2, w.y - maxHeightHand / 2 - b / 2), cardW * 3 / 2, 0f,
			PointF(w.x - b / 2, w.y + maxHeightHand / 2 - b / 2))
	}

	private fun placeScores(maxHeightHand: Float, textH: Float) {
		val th = textH * 1.1f
		val n = at(Seat.NORTH); val e = at(Seat.EAST); val s = at(Seat.SOUTH); val w = at(Seat.WEST)
		ptScore[Seat.NORTH.index].set(n.x, n.y - th)
		ptScore[Seat.EAST.index].set(e.x + cardW, e.y - maxHeightHand / 2 - th)
		ptScore[Seat.SOUTH.index].set(s.x, s.y + cardH + textH * 1.5f)
		ptScore[Seat.WEST.index].set(w.x, w.y - maxHeightHand / 2 - th)
	}

	/** Step between cards in the hand at screen position [p]. */
	fun spacingFor(p: Seat) = if (p == Seat.SOUTH) spacingSouth else spacing

	/** Where cards fly in from when dealt by the player at screen position [p]. */
	fun dealOrigin(p: Seat): PointF {
		val d = p.index
		val pt = ptSeat[d]
		val x = pt.x - cardW / 2 * (1 - d % 2) + cardW * 2 * (if (d % 2 == 1) d - 2 else 0)
		val y = pt.y - cardH / 2 * (d % 2) + cardH * 2 * (if (d % 2 == 0) 1 - d else 0)
		return PointF(x, y)
	}

	/** Where [numShowing] held (or [tableCards]) cards of the hand at screen position [p] go. */
	fun handLayout(p: Seat, tableCards: Boolean, numShowing: Int): HandLayout {
		val sp = spacingFor(p)
		val pt = ptSeat[p.index]
		val len = if (numShowing < 1) 0f else (numShowing - 1) * sp
		return when (p) {
			Seat.SOUTH, Seat.NORTH -> {
				val w = if (numShowing < 1) 0f else len + cardW
				val x = pt.x - w / 2
				val y = when {
					!tableCards -> pt.y
					p == Seat.SOUTH -> pt.y - cardH * 2 / 3
					else -> pt.y + cardH / 2
				}
				HandLayout(x, y, sp, 0f, RectF(x, y, x + w, y + cardH))
			}
			Seat.WEST, Seat.EAST -> {
				val hh = if (numShowing < 1) 0f else len + cardH
				val x = when {
					!tableCards -> pt.x
					p == Seat.WEST -> pt.x + cardW / 2
					else -> pt.x - cardW / 2
				}
				val y = pt.y - hh / 2
				HandLayout(x, y, 0f, sp, RectF(x, y, x + cardW, y + hh))
			}
		}
	}

	/** Radius of the color chooser around the pointer. */
	val chooserRadius: Float get() = 1.5f * cardW

	/** Quadrant [i] of the color chooser (clockwise from top-left, as in [ColorChooserSprite.COLORS]). */
	fun chooserRect(i: Int): RectF {
		val r = chooserRadius
		val left = i == 0 || i == 3
		val top = i == 0 || i == 1
		return RectF(
			if (left) ptPointer.x - r else ptPointer.x, if (top) ptPointer.y - r else ptPointer.y,
			if (left) ptPointer.x else ptPointer.x + r, if (top) ptPointer.y else ptPointer.y + r,
		)
	}

	/** Quadrants clockwise from top-left: red, green, blue, yellow. */
	fun colorAt(x: Float, y: Float): CardColor = if (y < ptPointer.y) {
		if (x < ptPointer.x) CardColor.RED else CardColor.GREEN
	} else {
		if (x > ptPointer.x) CardColor.BLUE else CardColor.YELLOW
	}

	companion object {
		/** Card width / height of the card artwork. */
		const val CARD_ASPECT = 52f / 80f
	}
}
