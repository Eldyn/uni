import { describe, it, expect, vi } from "vitest";
import { AfflictionStore } from "$stores/affliction.svelte";
import { EntityRuntime } from "$components/game/entity/entityRuntime.svelte";
import type { MatchEventSubscriber } from "$components/game/affliction/triggers";

vi.mock("$stores/audio.svelte", () => ({
	storeAudio: { startLoop: vi.fn(), stopLoop: vi.fn() }
}));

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

function bombDefs(digest = "digest-one") {
	return {
		defs_digest: digest,
		entities: [
			{
				id: "test:bomb_visual",
				def_hash: "abc",
				components: { "visual.sprite": { sprite: "bomb", size: 0.7 } }
			}
		],
		presentations: [
			{
				id: "test:bomb_chosen_flight",
				target: "screen",
				triggers: [{ on: "test:bomb_chosen" }]
			}
		]
	};
}

function alwaysDefs(digest = "digest-always") {
	return {
		defs_digest: digest,
		entities: [
			{
				id: "test:bomb_visual",
				def_hash: "abc",
				components: { "visual.sprite": { sprite: "bomb", size: 0.7 } }
			}
		],
		presentations: [{ id: "test:bomb_always", target: "screen" }]
	};
}

describe("AfflictionStore: defs that arrive before the board mounts", () => {
	it("seeds the runtime from a retained defs frame passed to bind", () => {
		const store = new AfflictionStore();
		const runtime = new EntityRuntime();
		const feed = fakeFeed();

		// The frame arrives while the lobby is up: nobody is bound yet.
		store.bind(runtime, feed.subscribe, bombDefs());

		expect(() => runtime.spawn("test:bomb_visual")).not.toThrow();
		expect(runtime.spawn("test:bomb_visual")).toBeGreaterThan(0);
	});

	it("registers the retained frame's presentation exactly once", () => {
		const store = new AfflictionStore();
		const runtime = new EntityRuntime();
		const feed = fakeFeed();
		const install = vi.spyOn(store.manager, "activate");

		store.bind(runtime, feed.subscribe, bombDefs());
		// The same frame replayed through the live subscription must not add a
		// second registration for the one event that follows.
		feed.emit("defs", bombDefs());
		feed.emit("test:bomb_chosen", { target: 1 });

		expect(install).toHaveBeenCalledTimes(1);
		expect(runtime.spawn("test:bomb_visual")).toBeGreaterThan(0);
	});

	it("ignores a repeated defs frame with the same digest", () => {
		const store = new AfflictionStore();
		const runtime = new EntityRuntime();
		const feed = fakeFeed();
		const install = vi.spyOn(store.manager, "activate");

		// An `always` presentation installs at registration, so a second
		// registration of a re-sent frame would show up as a second install.
		store.bind(runtime, feed.subscribe, alwaysDefs());
		feed.emit("defs", alwaysDefs());
		feed.emit("defs", alwaysDefs());

		expect(install).toHaveBeenCalledTimes(1);
		expect(runtime.spawn("test:bomb_visual")).toBeGreaterThan(0);
	});

	it("still ingests frames that arrive after bind, as before", () => {
		const store = new AfflictionStore();
		const runtime = new EntityRuntime();
		const feed = fakeFeed();

		store.bind(runtime, feed.subscribe);
		expect(runtime.spawn("test:bomb_visual")).toBe(0);

		feed.emit("defs", bombDefs());
		expect(runtime.spawn("test:bomb_visual")).toBeGreaterThan(0);
	});
});
