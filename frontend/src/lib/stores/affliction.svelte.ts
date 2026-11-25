/**
 * @file affliction.svelte.ts
 * @brief Reactive owner of the match's affliction subsystem.
 *
 * Wraps the pure `AfflictionManager` + `PresentationTriggers` with the two seams
 * a live match needs:
 *
 *  - **Reactivity.** `AfflictionManager` is plain TS, so this store subclasses it
 *    to bump a `$state` revision on every activation/expiry. `override()` reads
 *    that revision, so `CardMesh3D`'s `$derived` face lookup recomputes when a
 *    presentation installs or expires.
 *  - **defs bootstrap (ruling 2).** `bind()` subscribes to the raw `match_event`
 *    fan-out, defines `defs.entities[]` in the shared `EntityRuntime`, and
 *    registers `defs.presentations[]` through `PresentationTriggers`. Disposal
 *    cancels pending expiry timers and detaches the subscription.
 *
 * The cosmetic RNG seed is per-client and persisted locally (never in
 * `storeGame.state`), following the audio-store persistence shape.
 */

import { untrack } from "svelte";
import { AfflictionManager } from "$components/game/affliction/afflictionManager";
import { kindTarget, type AfflictionModifier } from "$components/game/affliction/compose";
import { OverrideChannel, type FaceOverride } from "$components/game/affliction/overrideChannel";
import {
	PresentationTriggers,
	wirePresentationTriggers,
	type MatchEventSubscriber,
	type PresentationDef
} from "$components/game/affliction/triggers";
import { CosmeticRng } from "$components/game/affliction/cosmeticRng";
import { STANDARD_TILE_VALUES } from "$components/game/three/cardFaceAtlas";
import { EntityRuntime } from "$components/game/entity/entityRuntime.svelte";
import { storeAudio } from "$stores/audio.svelte";
import { storeFxBudget } from "$stores/fxBudget.svelte";

const COSMETIC_SEED_KEY = "uni:fx:cosmetic-seed";

function isRecord(value: unknown): value is Record<string, unknown> {
	return typeof value === "object" && value !== null && !Array.isArray(value);
}

/**
 * @brief The per-client cosmetic seed. Persisted so a client's cosmetic
 * randomness is stable across reloads; generated from `crypto.randomUUID`
 * (falling back to a timestamp) on first use. Never enters game state.
 */
export function cosmeticSeed(): string {
	try {
		const stored = localStorage.getItem(COSMETIC_SEED_KEY);
		if (stored) return stored;
		const fresh = globalThis.crypto?.randomUUID?.() ?? `uni-fx-${Date.now()}-${Math.random()}`;
		localStorage.setItem(COSMETIC_SEED_KEY, fresh);
		return fresh;
	} catch {
		return "uni-fx-default-seed";
	}
}

/** `AfflictionManager` with a reactive revision for renderer reactivity. */
class ReactiveAfflictionManager extends AfflictionManager {
	revision = $state(0);

	override activate(a: Parameters<AfflictionManager["activate"]>[0]): void {
		super.activate(a);
		this.revision += 1;
	}

	override expire(presentationId: string): void {
		super.expire(presentationId);
		this.revision += 1;
	}
}

export class AfflictionStore {
	#manager = new ReactiveAfflictionManager({
		caps: {
			maxAfflictions: storeFxBudget.maxAfflictions,
			screenStackMax: storeFxBudget.screenStackMax
		}
	});
	#triggers = new PresentationTriggers(this.#manager);
	#rng = new CosmeticRng(cosmeticSeed());
	#channel = new OverrideChannel(this.#manager, undefined, (source) => this.#resolveSource(source));
	// Caller-owned loop ids, keyed by the composition key `audio.loop@target`.
	#audioLoops = new Map<string, string>();
	// INFO: App-lifetime effect: it reads the manager revision and replays the
	//       composed `audio.loop` map into storeAudio whenever a presentation
	//       activates or expires. The dispose handle is intentionally unused,
	//       mirroring storeAudio's own root effect.
	#stopAudioSync = $effect.root(() => {
		$effect(() => {
			void this.#manager.revision;
			this.#syncAudioLoops();
		});
	});
	#unsubscribe: (() => void) | null = null;
	// INFO: A redial re-sends the same `defs` frame; the digest guards the
	//       additive registrations (an `always` presentation installs eagerly).
	#lastDefsDigest: string | null = null;

	get manager(): AfflictionManager {
		return this.#manager;
	}

	get triggers(): PresentationTriggers {
		return this.#triggers;
	}

	get channel(): OverrideChannel {
		return this.#channel;
	}

	/** Reduced-motion / animation gate (T8 `PresentationTriggers.enabled`). */
	get enabled(): boolean {
		return this.#triggers.enabled;
	}

	set enabled(value: boolean) {
		this.#triggers.enabled = value;
	}

	/**
	 * @brief The active face override for a card, or `undefined`. Reading the
	 * manager's revision makes this reactive, so renderer `$derived`s recompute
	 * when an affliction installs or expires.
	 */
	override(cardId: string): FaceOverride | undefined {
		void this.#manager.revision;
		return this.#channel.override(cardId);
	}

	/**
	 * @brief The composed `screen.effect` modifiers of every active affliction,
	 * flattened for the screen-effect bridge. Each target resolves through the
	 * composition (its array already in descending priority order); targets
	 * keep their stable activation order. The flattened list is capped at the
	 * live `storeFxBudget.screenStackMax`. Reading the manager's revision makes
	 * this reactive, so consumers recompute on activate and expire.
	 */
	get screenEffects(): readonly AfflictionModifier[] {
		void this.#manager.revision;
		const cap = Math.max(0, Math.floor(storeFxBudget.screenStackMax));
		const out: AfflictionModifier[] = [];
		const seen = new Set<string>();
		for (const a of this.#manager.active()) {
			if (out.length >= cap) break;
			const key = kindTarget("screen.effect", a.target);
			// Several afflictions share a target; its composition resolves once.
			if (seen.has(key)) continue;
			seen.add(key);
			const resolved = this.#manager.resolve(key);
			// Additive composition resolves to an array; a target held by an
			// exclusive owner resolves each of the owner's modifiers bare.
			const modifiers = Array.isArray(resolved)
				? (resolved as AfflictionModifier[])
				: isRecord(resolved) && resolved.kind === "screen.effect"
					? [resolved as AfflictionModifier]
					: [];
			for (const m of modifiers) {
				if (out.length >= cap) break;
				out.push(m);
			}
		}
		return out;
	}

	/**
	 * @brief Subscribes to the raw `match_event` fan-out: `defs` frames bootstrap
	 * entities/presentations, every frame advances the trigger evaluator.
	 * @param seed A `defs` payload that arrived before anyone was subscribed
	 *   (the frame lands while the lobby is still up, the board mounts later).
	 *   It is ingested here so entity defs are not lost.
	 * @returns A disposer (idempotent).
	 */
	bind(runtime: EntityRuntime, subscribe: MatchEventSubscriber, seed?: unknown): () => void {
		this.dispose();
		if (seed !== undefined && seed !== null) this.ingestDefs(seed, runtime);
		this.#unsubscribe = wirePresentationTriggers(this.#triggers, (cb) =>
			subscribe((type, payload) => {
				if (type === "defs") this.ingestDefs(payload, runtime);
				cb(type, payload);
			})
		);
		return () => this.dispose();
	}

	/** Defines `defs.entities[]` and registers `defs.presentations[]`. */
	ingestDefs(payload: unknown, runtime?: EntityRuntime): void {
		if (!isRecord(payload)) return;
		const digest = typeof payload.defs_digest === "string" ? payload.defs_digest : "";
		if (digest !== "" && digest === this.#lastDefsDigest) return;
		if (digest !== "") this.#lastDefsDigest = digest;
		if (Array.isArray(payload.entities) && runtime) {
			for (const entity of payload.entities) this.#defineEntity(runtime, entity);
		}
		if (Array.isArray(payload.presentations)) {
			for (const presentation of payload.presentations) {
				this.#registerPresentation(presentation);
			}
		}
	}

	/** Cancels pending expiry timers, drops every registration and clears active
	 *  afflictions, then detaches the match-event subscription. Idempotent. */
	dispose(): void {
		this.#triggers.dispose();
		this.#manager.clear();
		// INFO: A loop is owned by its composition key, so every entry can die
		//       here; the sync effect never restarts them (the active list is
		//       empty from this point until a rebind).
		for (const loopId of [...this.#audioLoops.keys()]) storeAudio.stopLoop(loopId);
		this.#audioLoops.clear();
		this.#unsubscribe?.();
		this.#unsubscribe = null;
		// INFO: cleared so a rebind re-seeds even when the next match carries the
		//       same mod content (identical digest).
		this.#lastDefsDigest = null;
	}

	#resolveSource(source: string): FaceOverride | undefined {
		if (source !== "seeded-random-tile") return undefined;
		const tile = this.#rng.pick([...STANDARD_TILE_VALUES]);
		return tile === undefined ? undefined : { texture: tile };
	}

	/**
	 * @brief Syncs storeAudio's loops with the composed `audio.loop` map:
	 * the exclusive owner per target plays (`clip`), expiry/teardown stops it.
	 * `untrack` keeps `sfxVolume` reads out of the effect so a volume change
	 * retunes live loops without restarting them.
	 */
	#syncAudioLoops(): void {
		const desired = new Map<string, string>();
		for (const a of this.#manager.active()) {
			for (const m of a.modifiers ?? []) {
				if (m?.kind !== "audio.loop") continue;
				const key = kindTarget(m.kind, a.target);
				if (this.#manager.resolve(key) !== m) continue;
				if (typeof m.clip === "string" && m.clip !== "") desired.set(key, m.clip);
			}
		}

		untrack(() => {
			for (const [key, playing] of this.#audioLoops) {
				if (desired.get(key) === playing) continue;
				this.#audioLoops.delete(key);
				storeAudio.stopLoop(key);
			}
			for (const [key, clip] of desired) {
				if (this.#audioLoops.get(key) === clip) continue;
				storeAudio.startLoop(key, clip);
				this.#audioLoops.set(key, clip);
			}
		});
	}

	#defineEntity(runtime: EntityRuntime, raw: unknown): void {
		if (!isRecord(raw) || typeof raw.id !== "string") return;
		const components = isRecord(raw.components) ? raw.components : {};
		runtime.define(raw.id, { components });
	}

	#registerPresentation(raw: unknown): void {
		if (!isRecord(raw) || typeof raw.id !== "string" || typeof raw.target !== "string") return;
		const def: PresentationDef = {
			id: raw.id,
			target: raw.target,
			priority: typeof raw.priority === "number" ? raw.priority : 0,
			modifiers: Array.isArray(raw.modifiers)
				? (raw.modifiers as PresentationDef["modifiers"])
				: [],
			triggers: Array.isArray(raw.triggers) ? (raw.triggers as PresentationDef["triggers"]) : []
		};
		try {
			this.#triggers.register(def);
		} catch (err) {
			console.warn(`[affliction] presentation "${raw.id}" failed to register — dropped.`, err);
		}
	}
}

export const storeAffliction = new AfflictionStore();
