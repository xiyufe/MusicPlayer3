// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.audio

import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withContext
import java.io.Closeable
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean

/**
 * A playing engine, confined to one thread.
 *
 * The C++ core is single-threaded by contract: `mp3::Player` has no internal
 * locking, and calling it from two threads is a data race the compiler will not
 * report.  Rather than sprinkle `synchronized` over the bridge -- which would
 * make every call contend on one monitor and still not order the calls that
 * matter -- every entry point here hops onto a private single-thread dispatcher.
 *
 * That thread is the only one that ever touches the native handle, so the
 * contract is satisfied structurally instead of by discipline.
 *
 * Lifecycle: [close] frees the native player.  Every other method becomes a
 * no-op afterwards rather than throwing, because the UI's ticker can easily have
 * one call in flight when the screen goes away.
 */
class NativePlayer : Closeable {

    private val executor = Executors.newSingleThreadExecutor { runnable ->
        Thread(runnable, "mp3-player").apply {
            // Below the UI thread but above the default pool: a decode miss here
            // is audible, while a dropped frame is not.
            priority = Thread.NORM_PRIORITY + 1
        }
    }

    private val dispatcher: CoroutineDispatcher = executor.asCoroutineDispatcher()
    private val scope = CoroutineScope(dispatcher + SupervisorJob())

    private val handle: Long = NativeBridge.nativeCreate()
    private val closed = AtomicBoolean(false)

    /** True once [close] has run. */
    val isClosed: Boolean get() = closed.get()

    /**
     * Opens [path] and waits for the result.
     *
     * Blocking on purpose: callers are coroutines already, and an open() that
     * returned before the file was ready would force every caller to invent its
     * own "am I allowed to call play() yet" flag.
     *
     * @return null on success, or the engine's error message.
     */
    suspend fun open(path: String): String? = withContext(dispatcher) {
        if (closed.get()) return@withContext "player is closed"
        NativeBridge.nativeOpen(handle, path).ifEmpty { null }
    }

    /**
     * Opens a file descriptor, for `content://` URIs.
     *
     * The native side duplicates [fd] before returning, so the caller may (and
     * should) close its own descriptor immediately -- which is what lets
     * `openUri` use `use { }` around the ParcelFileDescriptor.
     */
    suspend fun openFd(fd: Int, displayName: String): String? = withContext(dispatcher) {
        if (closed.get()) return@withContext "player is closed"
        NativeBridge.nativeOpenFd(handle, fd, displayName).ifEmpty { null }
    }

    suspend fun play(): String? = withContext(dispatcher) {
        if (closed.get()) return@withContext "player is closed"
        NativeBridge.nativePlay(handle).ifEmpty { null }
    }

    suspend fun pause() = withContext(dispatcher) {
        if (!closed.get()) NativeBridge.nativePause(handle)
    }

    suspend fun seekTo(seconds: Double): String? = withContext(dispatcher) {
        if (closed.get()) return@withContext "player is closed"
        NativeBridge.nativeSeek(handle, seconds).ifEmpty { null }
    }

    /** Stops playback and releases the device, keeping the handle alive. */
    suspend fun closeFile() = withContext(dispatcher) {
        if (!closed.get()) NativeBridge.nativeClose(handle)
    }

    suspend fun isOpen(): Boolean = withContext(dispatcher) {
        !closed.get() && NativeBridge.nativeIsOpen(handle)
    }

    suspend fun isPlaying(): Boolean = withContext(dispatcher) {
        !closed.get() && NativeBridge.nativeIsPlaying(handle)
    }

    suspend fun positionSeconds(): Double = withContext(dispatcher) {
        if (closed.get()) 0.0 else NativeBridge.nativePosition(handle)
    }

    suspend fun durationSeconds(): Double = withContext(dispatcher) {
        if (closed.get()) 0.0 else NativeBridge.nativeDuration(handle)
    }

    suspend fun setVolume(volume: Float) = withContext(dispatcher) {
        if (!closed.get()) NativeBridge.nativeSetVolume(handle, volume.coerceIn(0f, 1f))
    }

    suspend fun volume(): Float = withContext(dispatcher) {
        if (closed.get()) 0f else NativeBridge.nativeVolume(handle)
    }

    /**
     * Advances the engine: notices the end of a track, releases the device,
     * re-arms a stream that went away.  Must be called regularly while anything
     * is open -- the playback screen's ticker does it once per frame interval.
     */
    suspend fun poll() = withContext(dispatcher) {
        if (!closed.get()) NativeBridge.nativePoll(handle)
    }

    suspend fun currentPath(): String = withContext(dispatcher) {
        if (closed.get()) "" else NativeBridge.nativePath(handle)
    }

    /**
     * Frees the native player.
     *
     * Fire-and-forget onto the player thread so the caller (usually a
     * ViewModel's onCleared) never blocks on the executor shutting down, then
     * the executor is told to finish.  Idempotent.
     */
    override fun close() {
        if (!closed.compareAndSet(false, true)) return
        val handleToFree = handle
        scope.launch {
            NativeBridge.nativeDestroy(handleToFree)
        }
        // Wait for the destroy to actually run before the executor is torn down,
        // otherwise the thread can be interrupted mid-call.  The work is a
        // delete of one object, so the wait is microseconds.
        runBlocking {
            withContext(dispatcher) { }
        }
        executor.shutdown()
    }

    companion object {
        /**
         * Lower-case extensions the engine can decode, without the leading dot.
         * Read once: the list is a compile-time property of the native build and
         * cannot change while the process lives.
         */
        val supportedExtensions: List<String> by lazy {
            NativeBridge.nativeSupportedExtensions().toList()
        }
    }
}
