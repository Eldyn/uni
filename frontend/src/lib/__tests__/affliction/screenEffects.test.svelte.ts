/**
 * The affliction side of the screen-effect bridge: the manager hands read-only
 * consumers a frozen snapshot, and `storeAffliction.screenEffects` flattens the
 * composed `screen.effect` arrays — stable target order, descending priority
 * within a target — capped at the live screen budget. Named `.svelte.ts` so the
 * reactivity test can use `$effect.root`.
 */

import { describe, it, expect, vi, beforeEach, afterEach } from "vitest";
import { flushSync } from "svelte";
import { AfflictionManager } from "$components/game/affliction/afflictionManager";
import type { ActiveAffliction, AfflictionModifier } from "$components/game/affliction/compose";
import { AfflictionStore } from "$stores/affliction.svelte";
import { EntityRuntime } from "$components/game/entity/entityRuntime.svelte";
import type { MatchEventSubscriber } from "$components/game/affliction/triggers";
import { storeFxBudget } from "$stores/fxBudget.svelte";

vi.mock("$stores/audio.svelte", () => ({
	storeAudio: { startLoop: vi.fn(), stopLoop: vi.fn() }
}));

function aff(
	fields: Pick<ActiveAffliction, "presentationId" | "target" | "modifiers"> &
		Partial<ActiveAffliction>
): ActiveAffliction {
	return { priority: 0, activationSeq: 0, expiry: null, ...fields };
}

function screenMod(effect: string, extra: Record<string, unknown> = {}): AfflictionModifier {
	return { kind: "screen.effect", effect, ...extra };
}

/** A controllable stand-in for `storeGame.onMatchEvent`. */
function fakeFeed(): {
	subscribe: MatchEventSubscriber;
	emit: (type: string, payload: unknown) => void;
} {
	let handler: ((type: string, payload: unknown) => void) | null = null;
	return {
		subscribe: (cb) => {
			handler = cb;
			return () => {
				handler = null;
			};
		},
		emit: (type, payload) => handler?.(type, payload)
	};
}

function boundStore(): { store: AfflictionStore; feed: ReturnType<typeof fakeFeed> } {
	const store = new AfflictionStore();
	const feed = fakeFeed();
	store.bind(new EntityRuntime(), feed.subscribe);
	return { store, feed };
}

const originalScreenStackMax = storeFxBudget.screenStackMax;

beforeEach(() => {
	storeFxBudget.screenStackMax = 3;
});

afterEach(() => {
	storeFxBudget.screenStackMax = originalScreenStackMax;
});

describe("AfflictionManager.active snapshot", () => {
	it("returns a frozen copy that cannot mutate manager state", () => {
		const mgr = new AfflictionManager();
		mgr.activate(
			aff({ presentationId: "p1", target: "table", modifiers: [screenMod("vignette")] })
		);

		const snapshot = mgr.active();
		expect(snapshot).toHaveLength(1);
		expect(Object.isFrozen(snapshot)).toBe(true);
		expect(() =>
			(snapshot as ActiveAffliction[]).push(
				aff({ presentationId: "p2", target: "table", modifiers: [] })
			)
		).toThrow(TypeError);
		// The refused push changed nothing in the manager either.
		expect(mgr.active()).toHaveLength(1);
	});

	it("does not alias later activations or expiries", () => {
		const mgr = new AfflictionManager();
		mgr.activate(aff({ presentationId: "p1", target: "table", modifiers: [] }));
		const snapshot = mgr.active();

		mgr.activate(aff({ presentationId: "p2", target: "hand", modifiers: [] }));
		expect(snapshot).toHaveLength(1);
		expect(mgr.active()).toHaveLength(2);

		mgr.expire("p2");
		expect(mgr.active()).toHaveLength(1);
	});
});

describe("storeAffliction.screenEffects", () => {
	it("flattens composed targets in stable order, descending priority within a target", () => {
		const { store, feed } = boundStore();
		feed.emit("defs", {
			presentations: [
				{ id: "p:lo", target: "table", priority: 1, modifiers: [screenMod("vignette")] },
				{ id: "p:hi", target: "table", priority: 5, modifiers: [screenMod("chromatic")] },
				{ id: "p:hand", target: "hand", priority: 3, modifiers: [screenMod("grain")] }
			]
		});
		flushSync();

		// "table" was activated first, so its composed array (priority-sorted by
		// the engine) comes first; "hand" follows in stable target order.
		expect(store.screenEffects.map((m) => m.effect)).toEqual(["chromatic", "vignette", "grain"]);
	});

	it("caps the flattened list at screenStackMax", () => {
		storeFxBudget.screenStackMax = 2;
		const { store, feed } = boundStore();
		feed.emit("defs", {
			presentations: [
				{ id: "p:lo", target: "table", priority: 1, modifiers: [screenMod("vignette")] },
				{ id: "p:hi", target: "table", priority: 5, modifiers: [screenMod("chromatic")] },
				{ id: "p:hand", target: "hand", priority: 3, modifiers: [screenMod("grain")] }
			]
		});
		flushSync();

		expect(store.screenEffects.map((m) => m.effect)).toEqual(["chromatic", "vignette"]);
	});

	it("follows a runtime budget change without any reactivation", () => {
		const { store, feed } = boundStore();
		feed.emit("defs", {
			presentations: [
				{ id: "p:a", target: "table", modifiers: [screenMod("vignette")] },
				{ id: "p:b", target: "hand", modifiers: [screenMod("grain")] },
				{ id: "p:c", target: "discard", modifiers: [screenMod("blur")] },
				{ id: "p:d", target: "seat:me", modifiers: [screenMod("chromatic")] }
			]
		});
		flushSync();

		expect(store.screenEffects).toHaveLength(3);
		storeFxBudget.screenStackMax = 4;
		expect(store.screenEffects).toHaveLength(4);
	});

	it("ignores presentations without a screen.effect modifier", () => {
		const { store, feed } = boundStore();
		feed.emit("defs", {
			presentations: [
				{ id: "p:face", target: "card:1", modifiers: [{ kind: "face.override", texture: "bomb" }] },
				{ id: "p:fx", target: "table", modifiers: [screenMod("vignette")] }
			]
		});
		flushSync();

		expect(store.screenEffects.map((m) => m.effect)).toEqual(["vignette"]);
	});

	it("drops an expired affliction's modifier", () => {
		vi.useFakeTimers();
		try {
			const { store, feed } = boundStore();
			feed.emit("defs", {
				presentations: [
					{
						id: "p:temp",
						target: "table",
						modifiers: [screenMod("vignette")],
						triggers: [{ duration: 5 }]
					},
					{ id: "p:perm", target: "hand", modifiers: [screenMod("grain")] }
				]
			});
			flushSync();
			expect(store.screenEffects.map((m) => m.effect)).toEqual(["vignette", "grain"]);

			vi.advanceTimersByTime(6000);
			flushSync();
			expect(store.screenEffects.map((m) => m.effect)).toEqual(["grain"]);
		} finally {
			vi.useRealTimers();
		}
	});

	it("is reactive: an effect consumer recomputes on activate and expire", () => {
		const { store, feed } = boundStore();
		const captured: string[][] = [];
		const stop = $effect.root(() => {
			$effect(() => {
				captured.push(store.screenEffects.map((m) => String(m.effect)));
			});
		});
		flushSync();
		expect(captured).toEqual([[]]);

		feed.emit("defs", {
			presentations: [{ id: "p:v", target: "table", modifiers: [screenMod("vignette")] }]
		});
		flushSync();
		expect(captured).toEqual([[], ["vignette"]]);

		store.manager.expire("p:v");
		flushSync();
		expect(captured).toEqual([[], ["vignette"], []]);
		stop();
	});
});
