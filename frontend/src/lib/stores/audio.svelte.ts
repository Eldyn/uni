/**
 * @file audio.svelte.ts
 * @brief Reactive store owning music/SFX volume settings, the shared
 * MusicPlayer/SfxPlayer instances, and screen-driven music switching.
 */

import { Howler } from "howler";
import { SFX_CATALOG, type SfxDef } from "$data/audioCatalogs";
import { MusicPlayer } from "$lib/audio/musicPlayer";
import { SfxPlayer } from "$lib/audio/sfxPlayer";
import { isMobileDevice, resolveMusicForContext } from "$lib/audio/audioLogic";
import { storeNavigation } from "$stores/navigation.svelte";
import { storeModSounds } from "$stores/modSounds.svelte";
import { whenIdle } from "$lib/utils/idle";
import { whenAutoplayAllowed } from "$lib/audio/autoplay";

const SETTINGS_STORAGE_KEY = "uni:audio:settings";
const DEFAULT_MUSIC_VOLUME = 0.15;
const DEFAULT_SFX_VOLUME = 0.8;

interface AudioSettings {
	musicVolume: number;
	sfxVolume: number;
}

/** A caller-owned loop id's playback inputs, kept so later SFX volume moves
 *  can retune the loop without restarting it. */
interface LoopHandle {
	clip: string;
	gain: number;
}

class StoreAudio {
	musicVolume = $state<number>(DEFAULT_MUSIC_VOLUME);
	sfxVolume = $state<number>(DEFAULT_SFX_VOLUME);

	#music = new MusicPlayer();
	#sfx = new SfxPlayer((id) => this.#definition(id), {
		onVoiceEnd: (id) => this.#onVoiceEnd(id)
	});
	#loops = new Map<string, LoopHandle>();
	#initialized = false;
	#musicReady = $state(false);
	#musicStarted = false;

	constructor() {
		try {
			const raw = localStorage.getItem(SETTINGS_STORAGE_KEY);
			const parsed = raw ? (JSON.parse(raw) as Partial<AudioSettings>) : null;
			if (typeof parsed?.musicVolume === "number") this.musicVolume = parsed.musicVolume;
			if (typeof parsed?.sfxVolume === "number") this.sfxVolume = parsed.sfxVolume;
		} catch {
			// INFO: localStorage unavailable or malformed, fall back to defaults.
		}
	}

	/**
	 * @brief Boots the audio system: applies the persisted music volume,
	 * wires the autoplay-unlock-on-gesture fallback, and starts/keeps
	 * screen-driven music in sync with `storeNavigation`. Idempotent, safe
	 * to call more than once. Degrades to a silent no-op if the underlying
	 * Howler/AudioContext is unavailable in this environment.
	 */
	init(): void {
		if (this.#initialized) return;
		this.#initialized = true;

		try {
			this.#music.setVolume(this.musicVolume);
		} catch {
			// INFO: Howler/AudioContext unavailable, degrade to silent no-op.
		}

		this.#unlockOnGesture();
		this.#bindVisibilityPause();

		// INFO: The track is multi-MB, so its download waits until the page has
		//       loaded and the browser is idle, and then until the browser will
		//       actually let audio start (policy allows it, or the first click /
		//       keypress). Starting earlier only parks a locked <audio> element.
		void whenIdle()
			.then(whenAutoplayAllowed)
			.then(() => {
				this.#musicReady = true;
			});

		// INFO: storeAudio is an app-lifetime singleton, so this effect is
		//       meant to run for the whole session, the dispose function
		//       $effect.root returns is intentionally left unused.
		$effect.root(() => {
			$effect(() => {
				if (!this.#musicReady) return;
				// INFO: Music that has never started is not downloaded while muted;
				//       raising the volume re-runs this effect and loads it then.
				//       Once playing, a drop to 0 only silences it (setVolume),
				//       since unloading would restart the song and refetch it on
				//       the next raise.
				const musicMuted = this.musicVolume <= 0;
				const trackId = resolveMusicForContext(storeNavigation.current);
				try {
					if (trackId && (!musicMuted || this.#musicStarted)) {
						this.#music.playTrack(trackId);
						this.#musicStarted = true;
					} else if (!trackId) {
						this.#music.stopAll();
						this.#musicStarted = false;
					}
				} catch {
					// INFO: Playback backend unavailable, screen switches silently.
				}
			});
		});
	}

	/**
	 * @brief Browsers block audio playback until a user gesture. If Howler's
	 * AudioContext exists but is suspended, attach one-shot click/keydown
	 * listeners that retry `ctx.resume()` and remove themselves once done.
	 */
	#unlockOnGesture(): void {
		try {
			const ctx = Howler.ctx;
			if (!ctx || ctx.state !== "suspended") return;

			const resume = () => {
				document.removeEventListener("click", resume);
				document.removeEventListener("keydown", resume);
				ctx.resume().catch(() => {
					// INFO: Still no gesture-granted permission, nothing to do.
				});
			};
			document.addEventListener("click", resume);
			document.addEventListener("keydown", resume);
		} catch {
			// INFO: Howler.ctx unavailable, nothing to unlock.
		}
	}

	/**
	 * @brief Backgrounding a mobile page (tab switch, app switch, screen lock)
	 * does not unload it, so without this the shared AudioContext keeps
	 * rendering and audio plays on. Suspend it while hidden, resume on return.
	 * Mobile-only: desktop browsers keep the music going in a hidden tab by
	 * design. Both Howler tracks and the raw Web Audio multi-channel stems
	 * route through `Howler.ctx`, so one suspend covers the whole audio system.
	 */
	#bindVisibilityPause(): void {
		document.addEventListener("visibilitychange", this.#onVisibilityChange);
	}

	#onVisibilityChange = (): void => {
		try {
			if (!this.#shouldPauseOnHidden()) return;
			if (document.hidden) this.#music.suspendForHidden();
			else this.#music.resumeFromHidden();
			const ctx = Howler.ctx;
			if (!ctx) return;
			if (document.hidden) {
				if (ctx.state === "running") {
					ctx.suspend().catch(() => {
						// INFO: Already suspended or unsupported, nothing to do.
					});
				}
			} else if (ctx.state === "suspended") {
				ctx.resume().catch(() => {
					// INFO: No gesture-granted permission yet, retry on gesture.
				});
			}
		} catch {
			// INFO: Howler.ctx unavailable, nothing to pause/resume.
		}
	};

	#shouldPauseOnHidden(): boolean {
		try {
			return isMobileDevice({
				userAgent: navigator.userAgent ?? "",
				touchPrimary:
					typeof window.matchMedia === "function" &&
					window.matchMedia("(pointer: coarse) and (hover: none)").matches
			});
		} catch {
			return false;
		}
	}

	/**
	 * @brief The merged definition: the bundled core catalog first, then the
	 * mod registry of the active match. Core-first means a mod can never
	 * shadow a `sfx.*` id (D11).
	 */
	#definition(id: string): SfxDef | undefined {
		return SFX_CATALOG[id] ?? storeModSounds.definitionFor(id);
	}

	/**
	 * @brief Plays a one-shot SFX by catalog id. `opts.volume` falls back to
	 * this store's `sfxVolume` scaled by the catalog entry's own `volume`
	 * when not explicitly overridden per-call. `opts.gain` scales whichever
	 * volume applies, e.g. to play an opponent's action quieter.
	 */
	playSfx(id: string, opts?: { pitch?: number; volume?: number; gain?: number }): void {
		let pinned = false;
		try {
			const def = this.#definition(id);
			const catalogGain = def?.volume ?? 1;
			const volume = (opts?.volume ?? this.sfxVolume * catalogGain) * (opts?.gain ?? 1);
			// INFO: SFX files load on first play, so a muted sound is skipped
			//       before it is ever fetched.
			if (volume <= 0) return;
			const modCue = storeModSounds.has(id);
			// INFO: a mod cue loads lazily; the shot that triggered the fetch is
			//       dropped, exactly like the core catalog on first play.
			if (def === undefined && modCue) {
				if (!storeModSounds.failed(id)) storeModSounds.load(id);
				return;
			}
			// INFO: the blob of a playing mod cue must survive eviction, so it is
			//       pinned for the life of the voice. A core cue is never pinned.
			if (modCue) {
				storeModSounds.pin(id);
				pinned = true;
			}
			const started = this.#sfx.playSfx(id, { pitch: opts?.pitch, volume });
			if (!started) {
				if (pinned) storeModSounds.unpin(id);
				pinned = false;
			}
		} catch {
			// INFO: Audio backend unavailable, silently drop the SFX.
			if (pinned) storeModSounds.unpin(id);
		}
	}

	/** Releases one voice's pins when the voice ends or fails. */
	#onVoiceEnd(id: string): void {
		if (!storeModSounds.has(id)) return;
		storeModSounds.unpin(id);
	}

	/**
	 * @brief Drops the cached Howl of a mod blob URL that the registry just
	 *        revoked. The next play of that cue rebuilds it from a fresh blob.
	 */
	forgetSource(url: string): void {
		try {
			this.#sfx.forgetSource(url);
		} catch {
			// INFO: Audio backend unavailable, the stale Howl is already gone.
		}
	}

	/**
	 * @brief Starts (or replaces) a looping SFX under a caller-owned
	 * `loopId`. The loop plays at this store's `sfxVolume` scaled by the
	 * clip's catalog volume and `opts.gain`; a fully muted loop is skipped
	 * before its file is ever fetched (same mute gate as `playSfx` — raise
	 * the volume before starting a loop that must be heard). `startLoop`
	 * stops the previous loop under the same `loopId` first, so callers can
	 * switch clips without leaking a voice.
	 */
	startLoop(loopId: string, clip: string, opts?: { gain?: number }): void {
		try {
			this.stopLoop(loopId);
			const gain = opts?.gain ?? 1;
			const volume = this.sfxVolume * (SFX_CATALOG[clip]?.volume ?? 1) * gain;
			if (volume <= 0) return;
			this.#sfx.startLoop(loopId, clip, volume);
			this.#loops.set(loopId, { clip, gain });
		} catch {
			// INFO: Audio backend unavailable, silently drop the loop.
		}
	}

	/** @brief Stops the loop bound to `loopId`; unknown ids are a no-op. */
	stopLoop(loopId: string): void {
		try {
			this.#loops.delete(loopId);
			this.#sfx.stopLoop(loopId);
		} catch {
			// INFO: Audio backend unavailable, nothing to stop.
		}
	}

	setMusicVolume(v: number): void {
		this.musicVolume = v;
		try {
			this.#music.setVolume(v);
		} catch {
			// INFO: Playback backend unavailable, the setting still persists.
		}
		this.#persist();
	}

	setSfxVolume(v: number): void {
		this.sfxVolume = v;
		// INFO: Live loops are retuned in place rather than restarted, so a
		//       mute (0) silences them and a later raise resumes audibility
		//       without refetching or phase-jumping the loop.
		try {
			for (const [loopId, handle] of this.#loops) {
				const volume = v * (SFX_CATALOG[handle.clip]?.volume ?? 1) * handle.gain;
				this.#sfx.setLoopVolume(loopId, volume);
			}
		} catch {
			// INFO: Playback backend unavailable, the setting still persists.
		}
		this.#persist();
	}

	#persist(): void {
		try {
			localStorage.setItem(
				SETTINGS_STORAGE_KEY,
				JSON.stringify({ musicVolume: this.musicVolume, sfxVolume: this.sfxVolume })
			);
		} catch {
			// INFO: localStorage unavailable, settings still live in memory.
		}
	}
}

export const storeAudio = new StoreAudio();
