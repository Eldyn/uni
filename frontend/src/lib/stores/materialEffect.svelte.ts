/**
 * @file materialEffect.svelte.ts
 * @brief Live per-card `uParams` override for a compiled mod shader.
 *
 * A card registers its authored parameter rows when its shader material is
 * built. A `materialEffect` beat then tweens the published rows; the card's
 * render loop reads `paramsFor` every frame, so the tween only writes here.
 * A card without a registered shader has no entry and a beat cannot animate
 * it.
 */

import { gsap } from "gsap";
import { parseShaderParams } from "$components/game/fx/modShader";

export interface MaterialEffectPayload {
	params: number[][];
	duration: number;
	ease: string;
	revert: boolean;
}

interface MaterialEffectEntry {
	/** The authored rows the card falls back to when an override reverts. */
	base: number[][];
	/** Live override rows; undefined means "use `base`". */
	rows: number[][] | undefined;
	/** Bumped on every write so a reader can tell the rows moved. */
	revision: number;
}

const DEFAULT_DURATION = 0.3;
const MAX_DURATION = 10;

function copyRows(rows: number[][]): number[][] {
	return rows.map((row) => [...row]);
}

function interpolateRows(from: number[][], to: number[][], t: number): number[][] {
	return to.map((targetRow, rowIndex) => {
		const sourceRow = from[rowIndex] ?? [];
		return targetRow.map((target, columnIndex) => {
			const source = sourceRow[columnIndex] ?? 0;
			return source + (target - source) * t;
		});
	});
}

/** Parses one `materialEffect` payload; null when it carries no usable rows. */
export function parseMaterialEffectPayload(payload: unknown): MaterialEffectPayload | null {
	if (typeof payload !== "object" || payload === null) return null;
	const record = payload as Record<string, unknown>;
	const params = parseShaderParams(record.params);
	if (params.length === 0) return null;

	const rawDuration =
		typeof record.duration === "number" && Number.isFinite(record.duration)
			? record.duration
			: DEFAULT_DURATION;
	const duration = Math.min(MAX_DURATION, Math.max(0, rawDuration));
	const ease =
		typeof record.ease === "string" && record.ease.length > 0 ? record.ease : "power1.out";
	const revert = typeof record.revert === "boolean" ? record.revert : true;
	return { params, duration, ease, revert };
}

class StoreMaterialEffect {
	#entries = $state<Record<string, MaterialEffectEntry>>({});
	#tweens = new Map<string, gsap.core.Timeline>();

	get activeCount(): number {
		return Object.keys(this.#entries).length;
	}

	/** True while the card has a compiled mod shader to animate. */
	has(cardId: string): boolean {
		return this.#entries[cardId] !== undefined;
	}

	/** Seeds a card's authored rows; a later registration replaces the base. */
	register(cardId: string, base: number[][]): void {
		const existing = this.#entries[cardId];
		if (existing !== undefined) {
			existing.base = copyRows(base);
			return;
		}
		this.#entries[cardId] = { base: copyRows(base), rows: undefined, revision: 0 };
	}

	/** Drops the card and kills any live tween, so its rows stop being read. */
	unregister(cardId: string): void {
		this.#tweens.get(cardId)?.kill();
		this.#tweens.delete(cardId);
		delete this.#entries[cardId];
	}

	/** The rows a material should apply now: the live override or the base. */
	paramsFor(cardId: string): number[][] | undefined {
		const entry = this.#entries[cardId];
		if (entry === undefined) return undefined;
		return copyRows(entry.rows ?? entry.base);
	}

	revisionFor(cardId: string): number {
		return this.#entries[cardId]?.revision ?? 0;
	}

	/**
	 * @brief Tweens the card's rows from their current values to the target.
	 *
	 * A complete with `revert` clears the override so the authored rows win
	 * again. An unknown card returns an empty timeline: the caller checks
	 * `has` and warns.
	 */
	animate(cardId: string, payload: MaterialEffectPayload): gsap.core.Timeline {
		const timeline = gsap.timeline();
		const entry = this.#entries[cardId];
		if (entry === undefined) return timeline;

		this.#tweens.get(cardId)?.kill();
		this.#tweens.delete(cardId);

		const from = copyRows(entry.rows ?? entry.base);
		const to = copyRows(payload.params);
		entry.rows = from;
		entry.revision += 1;

		if (!(payload.duration > 0)) {
			entry.rows = payload.revert ? undefined : to;
			entry.revision += 1;
			return timeline;
		}

		const cursor = { t: 0 };
		timeline.to(cursor, {
			t: 1,
			duration: payload.duration,
			ease: payload.ease,
			onUpdate: () => {
				entry.rows = interpolateRows(from, to, cursor.t);
				entry.revision += 1;
			},
			onComplete: () => {
				this.#tweens.delete(cardId);
				entry.rows = payload.revert ? undefined : to;
				entry.revision += 1;
			}
		});
		this.#tweens.set(cardId, timeline);
		return timeline;
	}

	/** Stops every tween and drops every card's registration. */
	clear(): void {
		for (const tween of this.#tweens.values()) tween.kill();
		this.#tweens.clear();
		this.#entries = {};
	}
}

export const storeMaterialEffect = new StoreMaterialEffect();
