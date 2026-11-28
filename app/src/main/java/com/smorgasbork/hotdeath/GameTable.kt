package com.smorgasbork.hotdeath

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Camera
import android.graphics.Canvas
import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.PointF
import android.graphics.PorterDuff
import android.graphics.PorterDuffColorFilter
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.Typeface
import android.os.SystemClock
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import androidx.annotation.DrawableRes
import androidx.core.content.ContextCompat
import androidx.core.view.ViewCompat
import com.smorgasbork.hotdeath.engine.CardColor
import com.smorgasbork.hotdeath.engine.CardDeck
import com.smorgasbork.hotdeath.engine.CardType
import com.smorgasbork.hotdeath.engine.Direction
import com.smorgasbork.hotdeath.engine.PenaltyType
import com.smorgasbork.hotdeath.engine.Prompt
import com.smorgasbork.hotdeath.engine.Seat
import com.smorgasbork.hotdeath.net.PlayerAction
import com.smorgasbork.hotdeath.net.PlayerView
import com.smorgasbork.hotdeath.net.TableView
import com.smorgasbork.hotdeath.net.ViewEvent
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min

/**
 * Draws one player's view of the table and turns touches into
 * [PlayerAction]s. It holds no game logic and never sees cards its player
 * could not see: everything comes from a [TableView].
 *
 * The viewer always sits at the bottom; the other seats are rotated around
 * the table accordingly. All sizes derive from the view's size.
 */
@SuppressLint("ViewConstructor")
class GameTable(context: Context) : View(context) {

	private var view: TableView? = null
	/** The table as last shown. */
	internal val tableView: TableView? get() = view
	private var deck: CardDeck? = null
	internal var familyFriendly = true
		private set

	/** Sends the player's moves to the game. */
	var onAction: ((PlayerAction) -> Unit)? = null
	/** Long-press on a face-up card. */
	var onCardHelp: ((CardType) -> Unit)? = null
	/** Called after every layout pass, once sizes are known. */
	var onLayoutReady: (() -> Unit)? = null
	/** Display name for a seat. */
	var nameOf: (Seat) -> String = { CardText.seatName(context, it) }
	/** Space kept free under the viewer's hand for the action buttons. */
	var bottomMarginExternal = 0

	/** Where game messages should be shown (top of the viewer's area). */
	val messageAnchorY: Int get() = geo.messageAnchorY

	// ── sprites ───────────────────────────────────────────────────────────────

	private val sprites = HashMap<Int, CardSprite>()
	private fun sprite(id: Int) = sprites.getOrPut(id) { CardSprite() }
	private val pointer = PointerSprite()
	private val ring = DirectionRing()
	private val chooser = ColorChooserSprite()
	private val moving = ArrayList<Pair<Int, Float>>()

	/** A card flying into the face-down draw pile, where it has no identity. */
	private class Flight(val sprite: CardSprite, val type: CardType?)
	private val flights = ArrayList<Flight>()

	// ── bitmaps & paints ──────────────────────────────────────────────────────

	private val faces = HashMap<CardType, Bitmap>()
	private val bmpBack = decode(R.drawable.card_back)
	private val bmpBadge = decode(R.drawable.card_badge)
	private val bmpEmoAggressor = decode(R.drawable.emoticon_aggressor)
	private val bmpEmoVictim = decode(R.drawable.emoticon_victim)
	private val bmpWinner = Seat.entries.map {
		decode(when (it) {
			Seat.SOUTH -> R.drawable.winner_south
			Seat.WEST -> R.drawable.winner_west
			Seat.NORTH -> R.drawable.winner_north
			Seat.EAST -> R.drawable.winner_east
		})
	}
	private var bmpPointer: Bitmap? = null
	private var bmpRing: Bitmap? = null
	private var bmpChooser: Bitmap? = null

	private val paintBitmap = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
	private val paintTint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
	private val paintScore = textPaint(R.color.score_text)
	private val paintBadge = textPaint(R.color.card_badge_text)
	private val matrix = Matrix()
	private val camera = Camera()
	private val dst = RectF()
	private val textBounds = Rect()

	// ── layout (indexed by screen position: SOUTH = bottom = the viewer) ──────

	private val geo = TableGeometry()
	private val heldRect = arrayOfNulls<RectF>(4)
	private val tableRect = arrayOfNulls<RectF>(4)
	internal var drawPileRect = RectF()
		private set
	internal var discardRect = RectF()
		private set

	// ── touch (screen positions) ──────────────────────────────────────────────

	private val heldOffset = IntArray(4)
	private val tableOffset = IntArray(4)
	private val heldDrag = IntArray(4)
	private val tableDrag = IntArray(4)

	private val touchDown = PointF()
	private var heldSteady = false
	private var waitingForHold = false
	private var touchAndHold = false
	private var touchDrawPile = false
	private var touchDiscardPile = false
	private var touchHeldPos: Seat? = null
	private var touchTablePos: Seat? = null

	// ── accessibility ─────────────────────────────────────────────────────────

	internal val myCards = ArrayList<A11yCard>()
	private val a11y = TableAccessibility(this, geo)

	init {
		setBackgroundResource(R.drawable.table_background)
		isFocusable = true
		isFocusableInTouchMode = true
		ViewCompat.setAccessibilityDelegate(this, a11y)
	}

	// =========================================================================
	// Seats on screen
	// =========================================================================

	private val me: Seat get() = view?.me ?: Seat.SOUTH

	/** Where [seat] sits on this screen. */
	private fun pos(seat: Seat): Seat = Seat.entries[(seat.index - me.index + 4) % 4]

	/** Who sits at screen position [p]. */
	private fun seatAt(p: Seat): Seat = Seat.entries[(p.index + me.index) % 4]

	internal fun typeOf(id: Int): CardType? = if (id < 0) null else deck?.get(id)?.type

	// =========================================================================
	// Binding
	// =========================================================================

	/** Shows [v] without animation (first view, or after a rotation). */
	fun bind(v: TableView?, familyFriendly: Boolean) {
		this.familyFriendly = familyFriendly
		sprites.clear()
		faces.clear()
		flights.clear()
		view = null
		if (v == null) return
		setView(v)
		v.currPlayer?.let { pointer.snapTo(pos(it)) }
		ring.snap(v.indicatorDirection, v.indicatorColor.rgb())
		chooser.snap(v.prompt == Prompt.Color)
	}

	/** The table changed; [e] says how, if it should be animated. */
	fun update(v: TableView, e: ViewEvent?) {
		setView(v)
		e?.let(::onEvent)
	}

	private fun setView(v: TableView) {
		if (deck?.deckType != v.deckType) deck = CardDeck(v.deckType)
		view = v
		contentDescription = a11y.describe()
		a11y.invalidateRoot()
		invalidate()
	}

	private fun onEvent(e: ViewEvent) {
		val now = SystemClock.uptimeMillis()
		when (e) {
			ViewEvent.RoundReset -> {
				sprites.clear()
				ring.reset()
				chooser.snap(false)
			}
			is ViewEvent.Dealt -> {
				val o = geo.dealOrigin(pos(e.dealer))
				sprite(e.card).move(o.x, o.y, false, e.durationMs, now)
			}
			is ViewEvent.Drawn -> sprite(e.card).move(geo.ptDrawPile.x, geo.ptDrawPile.y, false, e.durationMs, now)
			is ViewEvent.Flipped -> sprite(e.card).moveFromHere(e.durationMs, now, geo.ptDrawPile.x, geo.ptDrawPile.y)
			is ViewEvent.Discarded -> {
				val s = sprite(e.card)
				if (s.placed) s.moveFromHere(e.durationMs, now, 0f, 0f)
				else {
					// It came from a face-down hand (or the draw pile): start at that hand.
					val from = e.from?.let { geo.ptSeat[pos(it).index] } ?: geo.ptDrawPile
					s.move(from.x, from.y, false, e.durationMs, now)
				}
			}
			is ViewEvent.CheatSwap -> {
				sprite(e.newCard).move(geo.ptDrawPile.x, geo.ptDrawPile.y, false, e.durationMs, now)
				val old = sprite(e.oldCard)
				val f = CardSprite().apply { move(old.x, old.y, old.shownFaceUp, e.durationMs, now) }
				flights += Flight(f, typeOf(e.oldCard))
				sprites.remove(e.oldCard)
			}
			is ViewEvent.PointerMoved -> pointer.moveTo(pos(e.seat), e.direction, e.durationMs, now)
			is ViewEvent.IndicatorChanged -> ring.animateTo(e.direction, e.color.rgb(), e.durationMs, now)
			is ViewEvent.ColorChooser -> chooser.animate(e.show, e.durationMs, now)
			is ViewEvent.Message -> return
		}
		invalidate()
	}

	// =========================================================================
	// Layout
	// =========================================================================

	override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
		super.onSizeChanged(w, h, oldw, oldh)
		if (w == 0 || h == 0) return
		geo.measureCards(w, h, resources.displayMetrics.density, bottomMarginExternal)
		paintScore.textSize = geo.cardH * 0.15f
		paintBadge.textSize = geo.cardH * 0.175f
		paintScore.getTextBounds("0", 0, 1, textBounds)
		geo.place(w, h, bottomMarginExternal, textBounds.height().toFloat())

		val ringSize = (4 * geo.cardW).toInt()
		bmpPointer = vectorBitmap(R.drawable.pointer, ringSize)
		bmpRing = vectorBitmap(R.drawable.ring_segment, ringSize)
		bmpChooser = vectorBitmap(R.drawable.colorchooser, ringSize)

		onLayoutReady?.invoke()
	}

	// =========================================================================
	// Drawing
	// =========================================================================

	override fun onDraw(canvas: Canvas) {
		val v = view ?: return
		if (geo.cardW == 0f) return
		val now = SystemClock.uptimeMillis()
		var animating = pointer.update(now) or ring.update(now) or chooser.update(now)

		drawScores(canvas, v)

		val cp = v.currPlayer
		if (cp != null && !v.roundComplete) drawDirectionIndicator(canvas, pos(cp))

		myCards.clear()
		if (cp != null && !v.fastForward) {
			moving.clear()
			drawPileRect = drawDrawPile(canvas, v)
			discardRect = drawDiscardPile(canvas, v, now)

			for (i in 0 until 4) {
				val p = v.players[(cp.index + i) % 4]
				if (p.active) drawHand(canvas, p, now)
			}

			// Cards in flight go over everything else.
			for ((id, flip) in moving) {
				val s = sprite(id)
				drawCard(canvas, typeOf(id), s.x, s.y, s.shownFaceUp, flip)
			}
			val it = flights.iterator()
			while (it.hasNext()) {
				val f = it.next()
				val flip = f.sprite.frame(now, geo.ptDrawPile.x, geo.ptDrawPile.y, false)
				drawCard(canvas, f.type, f.sprite.x, f.sprite.y, f.sprite.shownFaceUp, flip)
				if (!f.sprite.moving) it.remove()
			}
			animating = animating || moving.isNotEmpty() || flights.isNotEmpty()

			drawColorChooser(canvas)
			v.gameWinner?.let { drawBitmap(canvas, bmpWinner[pos(it).index], geo.ptWinner.x, geo.ptWinner.y, geo.winnerW, geo.winnerH) }
			drawPenalty(canvas, v)
		}

		if (animating) postInvalidateOnAnimation()
	}

	private fun drawDirectionIndicator(canvas: Canvas, p: Seat) {
		val bp = bmpPointer ?: return
		val br = bmpRing ?: return
		val sign = if (ring.direction == Direction.CLOCKWISE) 1 else -1
		for (i in 0 until DirectionRing.SEGMENTS) {
			matrix.setTranslate(-br.width / 2f, -br.height / 2f)
			matrix.postRotate(p.index * 90f)
			if (ring.direction == Direction.COUNTERCLOCKWISE) {
				if (p.number % 2 == 0) matrix.postScale(1f, -1f) else matrix.postScale(-1f, 1f)
			}
			matrix.postRotate(i * (360f / DirectionRing.SEGMENTS) * sign)
			matrix.postTranslate(geo.ptPointer.x, geo.ptPointer.y)
			paintTint.colorFilter = PorterDuffColorFilter(ring.segmentColors[i], PorterDuff.Mode.MULTIPLY)
			canvas.drawBitmap(br, matrix, paintTint)
		}

		matrix.reset()
		matrix.postTranslate(-bp.width / 2f, -bp.height / 2f)
		matrix.postRotate(pointer.rot)
		matrix.postScale(pointer.scale, pointer.scale)
		matrix.postTranslate(geo.ptPointer.x, geo.ptPointer.y)
		paintTint.colorFilter = PorterDuffColorFilter(CardColor.WILD.rgb(), PorterDuff.Mode.MULTIPLY)
		canvas.drawBitmap(bp, matrix, paintTint)
	}

	private fun drawColorChooser(canvas: Canvas) {
		val b = bmpChooser ?: return
		for (i in 0 until ColorChooserSprite.SEGMENTS) {
			val scale = chooser.segmentScales[i]
			if (scale <= 0f) continue
			matrix.setTranslate(-b.width / 2f, -b.height / 2f)
			matrix.postRotate(i * (360f / ColorChooserSprite.SEGMENTS))
			matrix.postScale(scale, scale)
			matrix.postTranslate(geo.ptPointer.x, geo.ptPointer.y)
			paintTint.colorFilter = PorterDuffColorFilter(chooser.segmentColors[i], PorterDuff.Mode.MULTIPLY)
			canvas.drawBitmap(b, matrix, paintTint)
		}
	}

	private fun stackSkip(v: TableView) = if ((deck?.size ?: 0) > 108) 32 else 16

	/** The draw pile is all backs: no card in it has an identity on this screen. */
	private fun drawDrawPile(canvas: Canvas, v: TableView): RectF {
		val pt = geo.ptDrawPile
		val n = v.drawPileSize
		if (n == 0) return RectF(pt.x, pt.y, pt.x + geo.cardW, pt.y + geo.cardH)
		val skip = stackSkip(v)
		var x = pt.x
		var y = pt.y
		for (i in 0 until n) {
			if (i % skip == 0 || i >= n - 2) {
				val off = (i / skip) * geo.stackStep
				x = pt.x + off
				y = pt.y + off
				drawCard(canvas, null, x, y, false, 0f)
			}
		}
		return RectF(pt.x, pt.y, x + geo.cardW, y + geo.cardH)
	}

	private fun drawDiscardPile(canvas: Canvas, v: TableView, now: Long): RectF {
		val pt = geo.ptDiscardPile
		val n = v.discard.size
		if (n == 0) return RectF(pt.x, pt.y, pt.x + geo.cardW, pt.y + geo.cardH)
		val skip = stackSkip(v)
		var x = pt.x
		var y = pt.y
		v.discard.forEachIndexed { i, id ->
			val off = (i / skip) * geo.stackStep
			val s = sprite(id)
			val flip = s.frame(now, pt.x + off, pt.y + off, true)
			if (s.moving) {
				moving += id to flip
			} else if (i % skip == 0 || i >= n - 2) {
				x = pt.x + off
				y = pt.y + off
				drawCard(canvas, typeOf(id), x, y, s.shownFaceUp, flip)
			}
		}
		return RectF(pt.x, pt.y, x + geo.cardW, y + geo.cardH)
	}

	private fun drawHand(canvas: Canvas, pv: PlayerView, now: Long) {
		val p = pos(pv.seat)
		val i = p.index
		val table = pv.table
		val held = pv.held

		heldOffset[i] = clamp(heldOffset[i], 0, held.size - geo.maxCards)
		tableOffset[i] = clamp(tableOffset[i], 0, table.size - geo.maxCards)
		val hOff = clamp(heldOffset[i] + heldDrag[i], 0, held.size - geo.maxCards)
		val tOff = clamp(tableOffset[i] + tableDrag[i], 0, table.size - geo.maxCards)
		val mine = pv.seat == me

		val tl = geo.handLayout(p, true, min(table.size - tableOffset[i], geo.maxCards))
		tableRect[i] = tl.rect
		val hl = geo.handLayout(p, false, min(held.size - heldOffset[i], geo.maxCards))
		heldRect[i] = if (mine && p == Seat.SOUTH) RectF(hl.rect).apply { top -= geo.cardH / 8 } else hl.rect
		val raised = if (mine) view?.legal ?: emptyList() else emptyList()

		// Face-up table cards lie in front of the hand, toward the middle of the
		// table, so they go on top of it. Only your own hand stays on top of your
		// table cards, so you can read your cards.
		if (p == Seat.SOUTH) {
			layCards(canvas, table, tOff, tl, now, mine = false)
			layCards(canvas, held, hOff, hl, now, mine, raised)
		} else {
			layCards(canvas, held, hOff, hl, now, mine, raised)
			layCards(canvas, table, tOff, tl, now, mine = false)
		}

		drawCountBadge(canvas, tOff, geo.ptTableOffsetBadge[i])
		drawCountBadge(canvas, hOff, geo.ptHeldOffsetBadge[i])
		drawCountBadge(canvas, table.size - tOff - geo.maxCards, geo.ptTableOverflowBadge[i])
		drawCountBadge(canvas, held.size - hOff - geo.maxCards, geo.ptHeldOverflowBadge[i])
	}

	/** [raised] cards (the ones you may play now) sit a little higher. */
	private fun layCards(canvas: Canvas, ids: List<Int>, offset: Int, l: HandLayout, now: Long, mine: Boolean, raised: List<Int> = emptyList()) {
		var x = l.x
		var y = l.y
		val stop = min(offset + geo.maxCards, ids.size)
		for ((j, id) in ids.withIndex()) {
			val face = id >= 0
			val s = sprite(id)
			when {
				j in offset until stop -> {
					val lift = if (id in raised) geo.cardH / 8 else 0f
					val flip = s.frame(now, x, y - lift, face)
					if (s.moving) moving += id to flip else drawCard(canvas, typeOf(id), s.x, s.y, s.shownFaceUp, flip)
					if (mine) myCards += A11yCard(id, RectF(x, y, x + if (j == stop - 1) geo.cardW else l.dx, y + geo.cardH))
					x += l.dx
					y += l.dy
				}
				s.moving -> moving += id to s.frame(now, x, y, face)
				else -> s.park(x, y, face)
			}
		}
	}

	private fun drawCountBadge(canvas: Canvas, count: Int, pt: PointF) {
		if (count > 0) drawBadgeWithText(canvas, pt, count.toString())
	}

	private fun drawBadgeWithText(canvas: Canvas, pt: PointF, text: String) {
		drawBitmap(canvas, bmpBadge, pt.x, pt.y, geo.badge, geo.badge)
		paintBadge.getTextBounds(text, 0, text.length, textBounds)
		canvas.drawText(text, pt.x + geo.badge / 2, pt.y + geo.badge / 2 + textBounds.height() / 2f, paintBadge)
	}

	private fun drawCard(canvas: Canvas, type: CardType?, x: Float, y: Float, faceUp: Boolean, flip: Float) {
		val b = if (faceUp && type != null) face(type) else bmpBack
		matrix.reset()
		camera.save()
		camera.rotateY(flip)
		camera.getMatrix(matrix)
		camera.restore()
		matrix.preTranslate(-geo.cardW / 2, -geo.cardH / 2)
		matrix.preScale(geo.cardW / b.width, geo.cardH / b.height)
		matrix.postTranslate(x + geo.cardW / 2, y + geo.cardH / 2)
		canvas.drawBitmap(b, matrix, paintBitmap)
	}

	private fun drawBitmap(canvas: Canvas, b: Bitmap, x: Float, y: Float, w: Float, h: Float) {
		dst.set(x, y, x + w, y + h)
		canvas.drawBitmap(b, null, dst, paintBitmap)
	}

	private fun drawPenalty(canvas: Canvas, v: TableView) {
		val p = v.penalty ?: return
		if (p.type == PenaltyType.CARD) {
			drawBadgeWithText(canvas, geo.ptDiscardBadge, "+" + p.numCards)
		} else if (p.origCard >= 0 && p.origCard != v.lastPlayed) {
			typeOf(p.origCard)?.let { t ->
				val b = face(t)
				drawBitmap(canvas, b, geo.ptDiscardBadge.x, geo.ptDiscardBadge.y, geo.badge, geo.badge * b.height / b.width)
			}
		}
		drawEmoticon(canvas, v, p.victim, bmpEmoVictim)
		drawEmoticon(canvas, v, p.generator, bmpEmoAggressor)
	}

	private fun drawEmoticon(canvas: Canvas, v: TableView, seat: Seat?, emoticon: Bitmap) {
		if (seat == null) return
		val p = pos(seat)
		val pt = geo.ptEmoticon[p.index]
		var dx = 0f
		var dy = 0f
		if (v.player(seat).table.isNotEmpty()) {
			when (p) {
				Seat.SOUTH -> dy -= geo.cardH * 2 / 3
				Seat.WEST -> dx += geo.cardW / 2
				Seat.NORTH -> dy += geo.cardH / 2
				Seat.EAST -> dx -= geo.cardW / 2
			}
		}
		drawBitmap(canvas, emoticon, pt.x + dx, pt.y + dy, geo.emoW, geo.emoH)
	}

	private fun drawScores(canvas: Canvas, v: TableView) {
		for (pv in v.players) {
			val p = pos(pv.seat)
			paintScore.textAlign = when (p) {
				Seat.SOUTH, Seat.NORTH -> Paint.Align.CENTER
				Seat.WEST -> Paint.Align.LEFT
				Seat.EAST -> Paint.Align.RIGHT
			}
			val pt = geo.ptScore[p.index]
			val score = scoreText(v, pv)
			// Name other people so everyone knows who sits where.
			val label = if (v.name(pv.seat) != null && pv.seat != me) "${nameOf(pv.seat)}: $score" else score
			canvas.drawText(label, pt.x, pt.y, paintScore)
		}
	}

	private fun scoreText(v: TableView, p: PlayerView): String {
		if (!v.roundComplete) return p.totalScore.toString()
		val base = p.totalScore - p.lastScore - p.lastVirusPenalty
		val template = if (p.lastScore < 0) R.string.msg_round_score_negative else R.string.msg_round_score_positive
		return context.getString(template, base, abs(p.lastScore), p.lastVirusPenalty, p.totalScore)
	}

	// =========================================================================
	// Touch
	// =========================================================================

	private val holdTask = Runnable {
		if (!waitingForHold) return@Runnable
		touchAndHold = true
		val v = view ?: return@Runnable
		val id = findTouchedCard(v, touchDown) ?: return@Runnable
		val t = typeOf(id) ?: return@Runnable
		if (!sprite(id).shownFaceUp) return@Runnable
		performHapticFeedback(HapticFeedbackConstants.LONG_PRESS)
		onCardHelp?.invoke(t)
	}

	@SuppressLint("ClickableViewAccessibility")
	override fun onTouchEvent(event: MotionEvent): Boolean {
		val v = view ?: return super.onTouchEvent(event)
		return when (event.actionMasked) {
			MotionEvent.ACTION_CANCEL -> {
				cancelHold()
				true
			}
			MotionEvent.ACTION_DOWN -> touchDown(v, event.x, event.y)
			MotionEvent.ACTION_UP -> touchUp(v)
			MotionEvent.ACTION_MOVE -> touchMove(event.x, event.y)
			else -> super.onTouchEvent(event)
		}
	}

	internal fun act(a: PlayerAction) = onAction?.invoke(a)

	private fun touchDown(v: TableView, x: Float, y: Float): Boolean {
		touchDown.set(x, y)
		touchAndHold = false
		heldSteady = true
		touchDiscardPile = false
		touchDrawPile = false
		touchHeldPos = null
		touchTablePos = null

		for (p in TOUCH_ORDER) {
			if (p != Seat.SOUTH && tableRect[p.index]?.contains(x, y) == true) { touchTablePos = p; break }
			if (heldRect[p.index]?.contains(x, y) == true) {
				// The lift strip of your hand overlaps your table cards.
				if (tableRect[p.index]?.contains(x, y) == true && y < heldRect[p.index]!!.top + geo.cardH / 8 &&
					findTouchedCardInHand(v, p, PointF(x, y)) in v.player(seatAt(p)).table) touchTablePos = p
				else touchHeldPos = p
				break
			}
			if (tableRect[p.index]?.contains(x, y) == true) { touchTablePos = p; break }
		}
		if (touchHeldPos != null || touchTablePos != null) {
			scheduleHold()
			return true
		}

		if (v.prompt == Prompt.Color && hypot(x - geo.ptPointer.x, y - geo.ptPointer.y) <= geo.chooserRadius) {
			act(PlayerAction.Color(geo.colorAt(x, y)))
			return true
		}
		if (drawPileRect.contains(x, y)) {
			touchDrawPile = true
			scheduleHold()
		}
		if (discardRect.contains(x, y)) {
			touchDiscardPile = true
			scheduleHold()
		}
		return true
	}

	private fun touchUp(v: TableView): Boolean {
		if (touchAndHold) return true
		cancelHold()
		val p = touchHeldPos ?: touchTablePos
		if (heldSteady) {
			when {
				p != null -> if (p == Seat.SOUTH && v.roundIsActive) findTouchedCardInHand(v, p, touchDown)?.let { act(PlayerAction.Play(it)) }
				touchDrawPile -> act(if (v.waitingToStartRound) PlayerAction.NextRound else PlayerAction.Draw)
				touchDiscardPile -> act(PlayerAction.DiscardTap)
			}
			return true
		}
		if (p != null) {
			val i = p.index
			val pv = v.player(seatAt(p))
			heldOffset[i] = clamp(heldOffset[i] + heldDrag[i], 0, pv.held.size - geo.maxCards)
			tableOffset[i] = clamp(tableOffset[i] + tableDrag[i], 0, pv.table.size - geo.maxCards)
			heldDrag[i] = 0
			tableDrag[i] = 0
			touchHeldPos = null
			touchTablePos = null
			invalidate()
		}
		return true
	}

	private fun touchMove(x: Float, y: Float): Boolean {
		val p = touchHeldPos ?: touchTablePos ?: return false
		val sp = geo.spacingFor(p)
		val cardOffset = if (p == Seat.NORTH || p == Seat.SOUTH) ((x - touchDown.x) / (sp / 2)).toInt()
		else ((y - touchDown.y) / sp).toInt()

		if (cardOffset != 0 && heldSteady) {
			cancelHold()
			heldSteady = false
		}
		if (touchHeldPos == p) heldDrag[p.index] = -cardOffset
		else tableDrag[p.index] = -cardOffset
		invalidate()
		return true
	}

	private fun scheduleHold() {
		waitingForHold = true
		removeCallbacks(holdTask)
		postDelayed(holdTask, HOLD_MS)
	}

	private fun cancelHold() {
		waitingForHold = false
		removeCallbacks(holdTask)
	}

	override fun onDetachedFromWindow() {
		cancelHold()
		super.onDetachedFromWindow()
	}

	private fun findTouchedCard(v: TableView, pt: PointF): Int? {
		if (touchDiscardPile) return if (discardRect.contains(pt.x, pt.y)) v.discard.lastOrNull() else null
		if (touchDrawPile) return null
		val p = touchHeldPos ?: touchTablePos ?: return null
		return findTouchedCardInHand(v, p, pt)
	}

	private fun findTouchedCardInHand(v: TableView, p: Seat, pt: PointF): Int? {
		val i = p.index
		val pv = v.player(seatAt(p))
		val sp = geo.spacingFor(p)
		fun pick(rect: RectF?, ids: List<Int>, offset: Int): Int? {
			if (rect == null || !rect.contains(pt.x, pt.y) || ids.isEmpty()) return null
			val start = clamp(offset, 0, ids.size - geo.maxCards)
			val showing = min(geo.maxCards, ids.size - start)
			if (showing <= 0) return null
			val along = if (p == Seat.NORTH || p == Seat.SOUTH) pt.x - rect.left else pt.y - rect.top
			val idx = clamp((along / sp).toInt(), 0, showing - 1)
			return ids.getOrNull(idx + start)
		}
		// Other players' table cards are drawn over their hands.
		if (p != Seat.SOUTH) return pick(tableRect[i], pv.table, tableOffset[i]) ?: pick(heldRect[i], pv.held, heldOffset[i])
		val held = pick(heldRect[i], pv.held, heldOffset[i])
		// The strip above your hand only belongs to a card that is raised there.
		val inLiftStrip = heldRect[i]?.let { pt.y < it.top + geo.cardH / 8 } == true && p == Seat.SOUTH
		if (held != null && (!inLiftStrip || held in v.legal)) return held
		return pick(tableRect[i], pv.table, tableOffset[i]) ?: held.takeIf { tableRect[i]?.contains(pt.x, pt.y) != true }
	}

	// =========================================================================
	// Accessibility
	// =========================================================================

	override fun dispatchHoverEvent(event: MotionEvent): Boolean =
		a11y.dispatchHoverEvent(event) || super.dispatchHoverEvent(event)

	// =========================================================================
	// Resources
	// =========================================================================

	private fun face(t: CardType): Bitmap = faces.getOrPut(t) { decode(CardText.drawable(t, familyFriendly)) }

	private fun decode(@DrawableRes id: Int): Bitmap = BitmapFactory.decodeResource(resources, id)

	private fun vectorBitmap(@DrawableRes id: Int, size: Int): Bitmap {
		val bmp = Bitmap.createBitmap(size, size, Bitmap.Config.ARGB_8888)
		ContextCompat.getDrawable(context, id)?.apply {
			setBounds(0, 0, size, size)
			draw(Canvas(bmp))
		}
		return bmp
	}

	private fun textPaint(colorRes: Int) = Paint(Paint.ANTI_ALIAS_FLAG).apply {
		color = ContextCompat.getColor(context, colorRes)
		typeface = Typeface.DEFAULT_BOLD
		textAlign = Paint.Align.CENTER
	}

	companion object {
		private const val HOLD_MS = 1000L
		/** Screen positions, the viewer's own hand first. */
		private val TOUCH_ORDER = listOf(Seat.SOUTH, Seat.WEST, Seat.NORTH, Seat.EAST)

		private fun clamp(v: Int, lo: Int, hi: Int): Int = max(lo, min(v, hi))
	}
}
