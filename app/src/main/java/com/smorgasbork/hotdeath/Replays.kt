package com.smorgasbork.hotdeath

import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import com.smorgasbork.hotdeath.net.TableView
import com.smorgasbork.hotdeath.net.ViewEvent
import com.smorgasbork.hotdeath.net.Wire
import com.smorgasbork.hotdeath.net.WireMessage
import org.json.JSONObject
import java.io.BufferedReader
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.InputStreamReader
import java.io.OutputStreamWriter
import java.io.Writer
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors
import java.util.zip.GZIPInputStream
import java.util.zip.GZIPOutputStream

/**
 * One update of a replay, [gapMs] after the one before it. [hands] holds every
 * seat's held cards (seat order) when the game ran on this device; null otherwise.
 */
class ReplayFrame(val gapMs: Long, val view: TableView, val event: ViewEvent?, val hands: List<List<Int>>?) {
	/** [view], with everyone's held cards face up if [all] and they were recorded. */
	fun view(all: Boolean): TableView {
		val h = hands
		if (!all || h == null || h.size != view.players.size) return view
		return view.copy(players = view.players.mapIndexed { i, p -> p.copy(held = h[i]) })
	}
}

/** A saved replay, as listed. */
data class ReplayInfo(val id: String, val name: String, val savedAt: Long)

/**
 * Saved replays, one gzipped file of frames per game plus a small JSON file
 * with its name. A frame is one line: the gap in ms, a tab, and the update in
 * the multiplayer wire format, then optionally a tab and every seat's held
 * cards ("1,2;3;;4,5").
 *
 * File work runs on one background thread, in the order it was asked for;
 * callbacks come back on the main thread.
 */
class ReplayStore(root: File) {

	private val dir = File(root, "replays").apply { mkdirs() }
	/** The game being recorded now; local and multiplayer games are kept apart so a continued game appends to its own. */
	fun current(multiplayer: Boolean) = File(dir, if (multiplayer) "current-mp.gz" else "current.gz")

	fun list(done: (List<ReplayInfo>) -> Unit) = io({
		dir.listFiles { f -> f.name.endsWith(META) }.orEmpty()
			.mapNotNull { f -> runCatching { info(f) }.getOrNull() }
			.sortedByDescending { it.savedAt }
	}, done)

	/** Keeps the [current] recording as [name]. */
	fun saveCurrent(multiplayer: Boolean, name: String, done: (Boolean) -> Unit) = io({
		val id = System.currentTimeMillis().toString()
		val f = current(multiplayer)
		f.exists() && f.renameTo(File(dir, id + FRAMES)) &&
			runCatching { writeMeta(id, name, System.currentTimeMillis()) }.isSuccess
	}, done)

	fun discardCurrent(multiplayer: Boolean) = io({ current(multiplayer).delete() }, {})

	fun rename(r: ReplayInfo, name: String, done: () -> Unit) =
		io({ writeMeta(r.id, name, r.savedAt) }, { done() })

	fun delete(r: ReplayInfo, done: () -> Unit) = io({
		File(dir, r.id + FRAMES).delete()
		File(dir, r.id + META).delete()
	}, { done() })

	/** The frames of [r]; empty if the file is missing or damaged. */
	fun load(r: ReplayInfo, done: (List<ReplayFrame>) -> Unit) = io({ readFrames(File(dir, r.id + FRAMES)) }, done)

	private fun info(f: File): ReplayInfo {
		val o = JSONObject(f.readText())
		return ReplayInfo(f.name.removeSuffix(META), o.getString("name"), o.getLong("savedAt"))
	}

	private fun writeMeta(id: String, name: String, savedAt: Long) {
		val o = JSONObject().put("name", name).put("savedAt", savedAt)
		File(dir, id + META).writeText(o.toString())
	}

	internal fun <T> io(work: () -> T, done: (T) -> Unit) {
		executor.execute {
			val r = work()
			main.post { done(r) }
		}
	}

	companion object {
		private const val FRAMES = ".gz"
		private const val META = ".json"
		private val executor: ExecutorService = Executors.newSingleThreadExecutor()
		private val main = Handler(Looper.getMainLooper())

		private fun hands(s: String): List<List<Int>>? = runCatching {
			s.split(';').map { g -> if (g.isEmpty()) emptyList() else g.split(',').map(String::toInt) }
		}.getOrNull()

		/** Reads frames; a recording cut short (e.g. the app was killed) keeps the frames before the damage. */
		fun readFrames(f: File): List<ReplayFrame> {
			val out = ArrayList<ReplayFrame>()
			try {
				BufferedReader(InputStreamReader(GZIPInputStream(FileInputStream(f)), Charsets.UTF_8)).use { r ->
					while (true) {
						val line = r.readLine() ?: break
						val parts = line.split('\t', limit = 3)
						if (parts.size < 2) continue
						val m = runCatching { Wire.decode(parts[1]) }.getOrNull() as? WireMessage.Update ?: continue
						out += ReplayFrame(parts[0].toLongOrNull() ?: 0, m.view, m.event, parts.getOrNull(2)?.let(::hands))
					}
				}
			} catch (_: Exception) {
				// Missing file or a truncated gzip stream: keep what was read.
			}
			return out
		}
	}
}

/**
 * Records what this player sees of one game into [ReplayStore.current].
 * Only seen cards are in it: other players' hands stay face down.
 * Runs of plain state changes are cut down to the last one before the next
 * event, and the turn clock is left out, so a replay stays small.
 *
 * @param append true to carry on the recording of a game being continued.
 */
class ReplayRecorder(private val store: ReplayStore, val multiplayer: Boolean, append: Boolean) {

	private val file = store.current(multiplayer)

	/** Only touched on the store's thread. */
	private var writer: Writer? = null
	/** A state change not yet written: only the last one before an event matters. */
	private var pending: TableView? = null
	private var pendingHands: String? = null
	private var last: TableView? = null
	private var lastAt = 0L
	private var finished = false

	init {
		if (!append) store.io({ file.delete() }, {})
	}

	/** [hands]: every seat's held card ids in seat order, if this device knows them. */
	fun record(v: TableView, e: ViewEvent?, hands: List<List<Int>>? = null) {
		if (finished) return
		val view = if (v.clockSeat == null) v else v.copy(clockSeat = null, clockLeftMs = 0)
		val h = hands?.joinToString(";") { it.joinToString(",") }
		if (e == null) {
			if (view != last) {
				pending = view
				pendingHands = h
			}
			return
		}
		flushPending()
		write(view, e, h)
	}

	private fun flushPending() {
		pending?.let { write(it, null, pendingHands) }
	}

	/**
	 * Writes what is pending and closes the file. Each close ends one gzip
	 * member, so a recording is never left half-written while the app is in
	 * the background; recording again appends a new member.
	 */
	fun pause() {
		flushPending()
		store.io({ runCatching { writer?.close() }; writer = null }, {})
	}

	/** [pause], then runs [done] on the main thread once the file is complete. */
	fun finish(done: () -> Unit) {
		pause()
		finished = true
		store.io({}, { done() })
	}

	private fun write(v: TableView, e: ViewEvent?, hands: String?) {
		pending = null
		pendingHands = null
		last = v
		val now = SystemClock.elapsedRealtime()
		val gap = if (lastAt == 0L) 0 else (now - lastAt).coerceAtMost(MAX_GAP_MS)
		lastAt = now
		val line = gap.toString() + "\t" + Wire.encode(WireMessage.Update(v, e)) +
			(if (hands != null) "\t" + hands else "") + "\n"
		store.io({
			runCatching {
				val w = writer ?: OutputStreamWriter(GZIPOutputStream(FileOutputStream(file, true)), Charsets.UTF_8)
					.buffered().also { writer = it }
				w.write(line)
			}
		}, {})
	}

	companion object {
		/** Long waits (someone thinking, the screen off) play back at most this long. */
		const val MAX_GAP_MS = 2500L
	}
}
