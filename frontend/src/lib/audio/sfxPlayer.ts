/**
 * @file sfxPlayer.ts
 * @brief One-shot sound-effect playback via Howler, Minecraft-/playsound
 * style: variant/pitch randomization, per-id throttling and concurrency caps.
 */

import { Howl } from "howler";
import { SFX_CATALOG, type SfxDef } from "$data/audioCatalogs";
import {
	pickVariant,
	playableAudioSource,
	randomPitch,
	shouldThrottle
} from "$lib/audio/audioLogic";

export type SfxDefinitionResolver = (id: string) => SfxDef | undefined;

/** Lifecycle of the caller-owned one-shot voices. */
export interface SfxVoiceHooks {
	/** One call per voice, when it ends, fails, or is evicted to free a slot. */
	onVoiceEnd?: (id: string) => void;
}

const MAX_ONESHOT_VOICES = 24;

function corePriority(id: string): number {
	if (id.startsWith("sfx.ui.")) return 8;
	if (id === "sfx.deal") return 3;
	return 5;
}

export class SfxPlayer {
	#resolve: SfxDefinitionResolver;
	#hooks: SfxVoiceHooks;
	#lastPlayedAt = new Map<string, number>();
	#inFlightCount = new Map<string, number>();
	// Grows with the SFX catalog's unique variant count and is never evicted:
	// fine while the catalog stays small; revisit with an eviction policy if
	// it grows large enough for the held decoded buffers to matter.
	#howlCache = new Map<string, Howl>();
	// One handle per caller-owned loop id; a loop id never holds a one-shot and
	// a one-shot bypasses loop bookkeeping entirely.
	#loops = new Map<string, { howl: Howl; soundId: number }>();
	// A one-shot voice counts towards the shared cap until it ends or fails.
	#voices = new Map<
		number,
		{ id: string; priority: number; howl: Howl; soundId: number; release: () => void }
	>();
	#nextVoice = 0;
	// Warn once per unknown id, not once per call, placeholder SFX ids are
	// wired at real gameplay trigger points (e.g. every card animation) ahead
	// of SFX_CATALOG having entries for them, so an unthrottled warning would
	// flood the console during normal play.
	#warnedUnknownIds = new Set<string>();

	constructor(resolve: SfxDefinitionResolver = (id) => SFX_CATALOG[id], hooks: SfxVoiceHooks = {}) {
		this.#resolve = resolve;
		this.#hooks = hooks;
	}

	/** @returns True when a voice actually started; false when the cue was
	 *  unknown, throttled, capped, or the audio context refused it. */
	playSfx(id: string, opts?: { pitch?: number; volume?: number }): boolean {
		const def = this.#resolve(id);
		if (!def) {
			this.#warnUnknownId(id);
			return false;
		}

		const now = Date.now();
		if (shouldThrottle(id, this.#lastPlayedAt, def, now)) return false;

		const inFlight = this.#inFlightCount.get(id) ?? 0;
		if (def.maxConcurrent !== undefined && inFlight >= def.maxConcurrent) return false;

		let src: string;
		try {
			const variant = pickVariant(def.variants);
			src = def.format ? variant : playableAudioSource(variant);
		} catch (error) {
			console.warn(`SfxPlayer.playSfx: no variants available for "${id}"`, error);
			return false;
		}

		const priority = def.priority ?? corePriority(id);
		if (!this.#admit(priority)) return false;

		const howl = this.#getOrCreateHowl(src, def.format);
		const pitch = opts?.pitch ?? randomPitch(def.pitchRange ?? [1, 1]);
		const volume = opts?.volume ?? def.volume ?? 1;

		this.#inFlightCount.set(id, inFlight + 1);
		const soundId = howl.play();
		if (typeof soundId !== "number" || soundId < 0) {
			// A locked or suspended context drops the cue; it is never queued.
			this.#inFlightCount.set(id, inFlight);
			return false;
		}
		const voice = this.#nextVoice++;
		// Release the in-flight slot on completion OR failure, without the
		// error listeners, a broken/missing source (404, decode error) never
		// fires "end", permanently leaking one in-flight slot for that id and
		// eventually starving it once maxConcurrent is reached.
		let released = false;
		const release = () => {
			if (released) return;
			released = true;
			this.#voices.delete(voice);
			const remaining = (this.#inFlightCount.get(id) ?? 1) - 1;
			this.#inFlightCount.set(id, Math.max(0, remaining));
			this.#hooks.onVoiceEnd?.(id);
		};
		this.#voices.set(voice, { id, priority, howl, soundId, release });
		howl.rate(pitch, soundId);
		howl.volume(volume, soundId);

		howl.once("end", release, soundId);
		howl.once("loaderror", release, soundId);
		howl.once("playerror", release, soundId);

		this.#lastPlayedAt.set(id, now);
		return true;
	}

	/**
	 * @brief Voice-cap admission. When the cap is reached, an incoming cue of
	 *        lower priority is dropped; otherwise the oldest voice at the
	 *        lowest priority is stopped. No queueing.
	 */
	#admit(priority: number): boolean {
		if (this.#voices.size < MAX_ONESHOT_VOICES) return true;
		let lowest = Infinity;
		for (const voice of this.#voices.values()) lowest = Math.min(lowest, voice.priority);
		if (priority < lowest) return false;
		let victim: [number, { howl: Howl; soundId: number; release: () => void }] | null = null;
		for (const [key, voice] of this.#voices) {
			if (voice.priority !== lowest) continue;
			if (victim === null || key < victim[0]) victim = [key, voice];
		}
		if (victim !== null) {
			victim[1].howl.stop(victim[1].soundId);
			victim[1].release();
		}
		return true;
	}

	/**
	 * @brief Starts (or, under a previously started `loopId`, replaces) a
	 * looping sound instance. `volume` is the absolute Howler volume chosen by
	 * the caller; loops never randomize pitch and never touch the one-shot
	 * throttle/concurrency bookkeeping. Use `stopLoop` with the same `loopId`
	 * to end it.
	 */
	startLoop(loopId: string, sfxId: string, volume: number): void {
		const def = SFX_CATALOG[sfxId];
		if (!def) {
			this.#warnUnknownId(sfxId);
			return;
		}

		let src: string;
		try {
			src = pickVariant(def.variants);
		} catch (error) {
			console.warn(`SfxPlayer.startLoop: no variants available for "${sfxId}"`, error);
			return;
		}

		const howl = this.#getOrCreateHowl(src);
		const soundId = howl.play();
		// INFO: Howler returns -1 when the sound could not start (e.g. locked
		//       context); keep the bookkeeping clean instead of looping a ghost
		//       handle.
		if (typeof soundId !== "number" || soundId < 0) return;

		howl.loop(true, soundId);
		howl.volume(volume, soundId);
		this.#loops.set(loopId, { howl, soundId });
	}

	/** @brief Stops the loop started under `loopId`; unknown ids are a no-op. */
	stopLoop(loopId: string): void {
		const loop = this.#loops.get(loopId);
		if (!loop) return;
		this.#loops.delete(loopId);
		// INFO: Unloop before stopping so the pooled sound slot goes back to the
		//       non-looping behavior its Howl was created for.
		loop.howl.loop(false, loop.soundId);
		loop.howl.stop(loop.soundId);
	}

	/** @brief Retunes the volume of the loop started under `loopId`. */
	setLoopVolume(loopId: string, volume: number): void {
		const loop = this.#loops.get(loopId);
		if (!loop) return;
		loop.howl.volume(volume, loop.soundId);
	}

	#getOrCreateHowl(src: string, format?: string[]): Howl {
		const cached = this.#howlCache.get(src);
		if (cached) return cached;
		const howl = new Howl(format ? { src: [src], format } : { src: [src] });
		this.#howlCache.set(src, howl);
		return howl;
	}

	/**
	 * @brief Drops the cached Howl of a source that is no longer valid, e.g. a
	 *        mod blob URL that was just revoked. The next play rebuilds it.
	 */
	forgetSource(src: string): void {
		const howl = this.#howlCache.get(src);
		if (howl === undefined) return;
		this.#howlCache.delete(src);
		try {
			howl.unload();
		} catch {
			// INFO: A Howl that never started may not own an audio node to free.
		}
	}

	#warnUnknownId(id: string): void {
		if (this.#warnedUnknownIds.has(id)) return;
		this.#warnedUnknownIds.add(id);
		console.warn(`SfxPlayer: unknown sfx id "${id}" (warning shown once)`);
	}
}
