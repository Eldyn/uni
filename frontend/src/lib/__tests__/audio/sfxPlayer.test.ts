import { describe, it, expect, vi, beforeEach, afterEach } from "vitest";

const { FakeHowl } = vi.hoisted(() => {
	class FakeHowl {
		static instances: FakeHowl[] = [];

		src: string[];
		#soundIdCounter = 0;
		#onceCallbacks = new Map<string, Map<number, () => void>>();

		play = vi.fn(() => ++this.#soundIdCounter);
		stop = vi.fn();
		rate = vi.fn();
		volume = vi.fn();
		loop = vi.fn();
		unload = vi.fn();

		once = vi.fn((event: string, cb: () => void, id: number) => {
			if (!this.#onceCallbacks.has(event)) this.#onceCallbacks.set(event, new Map());
			this.#onceCallbacks.get(event)!.set(id, cb);
		});

		constructor(opts: { src: string[] }) {
			this.src = opts.src;
			FakeHowl.instances.push(this);
		}

		/** Test helper: simulate the given sound instance finishing playback. */
		triggerEnd(soundId: number) {
			this.#onceCallbacks.get("end")?.get(soundId)?.();
		}

		/** Test helper: simulate a load/play failure for the given sound instance. */
		triggerError(event: "loaderror" | "playerror", soundId: number) {
			this.#onceCallbacks.get(event)?.get(soundId)?.();
		}
	}

	return { FakeHowl };
});

vi.mock("howler", () => ({ Howl: FakeHowl, Howler: { volume: vi.fn() } }));

vi.mock("$data/audioCatalogs", () => ({
	SFX_CATALOG: {
		"sfx.click": {
			id: "sfx.click",
			variants: ["/click1.mp3", "/click2.mp3"],
			pitchRange: [0.9, 1.1],
			volume: 0.8
		},
		"sfx.throttled": {
			id: "sfx.throttled",
			variants: ["/throttled.mp3"],
			minIntervalMs: 200
		},
		"sfx.capped": {
			id: "sfx.capped",
			variants: ["/capped.mp3"],
			maxConcurrent: 2
		},
		"sfx.empty": {
			id: "sfx.empty",
			variants: []
		}
	}
}));

import { SfxPlayer } from "$lib/audio/sfxPlayer";

describe("SfxPlayer", () => {
	beforeEach(() => {
		FakeHowl.instances = [];
	});

	afterEach(() => {
		vi.restoreAllMocks();
	});

	it("unknown sfx id is a safe no-op, no Howl constructed, no throw", () => {
		const player = new SfxPlayer();
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		expect(() => player.playSfx("sfx.nope")).not.toThrow();
		expect(FakeHowl.instances).toHaveLength(0);
		expect(warn).toHaveBeenCalled();
	});

	it("warns only once per unknown id, even across many calls", () => {
		const player = new SfxPlayer();
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		player.playSfx("sfx.nope");
		player.playSfx("sfx.nope");
		player.playSfx("sfx.nope");

		expect(warn).toHaveBeenCalledTimes(1);
	});

	it("plays a dynamically resolved mod definition", () => {
		const player = new SfxPlayer((id) =>
			id === "mod:cue"
				? {
						id,
						variants: ["blob:unit"],
						volume: 0.5,
						pitchRange: [1, 1],
						format: ["m4a"],
						priority: 7
					}
				: undefined
		);
		player.playSfx("mod:cue");
		expect(FakeHowl.instances).toHaveLength(1);
		expect(FakeHowl.instances[0].play).toHaveBeenCalledOnce();
	});

	it("drops a lower-priority cue when the 24-voice cap is full", () => {
		const player = new SfxPlayer((id) => ({
			id,
			variants: [`/${id}.mp3`],
			priority: id === "mod:low" ? 1 : 5
		}));
		for (let index = 0; index < 24; index += 1) player.playSfx(`mod:${index}`);
		player.playSfx("mod:low");
		expect(FakeHowl.instances).toHaveLength(24);
	});

	it("stops the oldest lowest-priority voice to admit an equal one", () => {
		const player = new SfxPlayer((id) => ({
			id,
			variants: [`/${id}.mp3`],
			priority: 5
		}));
		for (let index = 0; index < 25; index += 1) player.playSfx(`mod:${index}`);
		expect(FakeHowl.instances).toHaveLength(25);
		expect(FakeHowl.instances[0].stop).toHaveBeenCalledOnce();
	});
});

describe("SfxPlayer in-flight accounting", () => {
	beforeEach(() => {
		FakeHowl.instances = [];
	});

	afterEach(() => {
		vi.restoreAllMocks();
	});

	it("releases the in-flight slot on loaderror/playerror, not just on end", () => {
		const player = new SfxPlayer();

		player.playSfx("sfx.capped");
		player.playSfx("sfx.capped");

		const howl = FakeHowl.instances[0];
		expect(howl.play).toHaveBeenCalledTimes(2);

		// A third call is dropped, both slots still counted as in flight.
		player.playSfx("sfx.capped");
		expect(howl.play).toHaveBeenCalledTimes(2);

		// One instance fails to load instead of ever firing "end", its slot
		// must still be released, or it leaks permanently.
		howl.triggerError("loaderror", 1);
		player.playSfx("sfx.capped");
		expect(howl.play).toHaveBeenCalledTimes(3);
	});

	it("empty variants list is a safe no-op", () => {
		const player = new SfxPlayer();
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		expect(() => player.playSfx("sfx.empty")).not.toThrow();
		expect(FakeHowl.instances).toHaveLength(0);
		expect(warn).toHaveBeenCalled();
	});

	it("respects minIntervalMs throttling, a second rapid call is dropped", () => {
		const dateSpy = vi.spyOn(Date, "now").mockReturnValue(1000);
		const player = new SfxPlayer();

		player.playSfx("sfx.throttled");
		player.playSfx("sfx.throttled");

		expect(FakeHowl.instances).toHaveLength(1);
		expect(FakeHowl.instances[0].play).toHaveBeenCalledTimes(1);

		dateSpy.mockReturnValue(1300);
		player.playSfx("sfx.throttled");
		expect(FakeHowl.instances[0].play).toHaveBeenCalledTimes(2);
	});

	it("respects maxConcurrent, an Nth+1 call is dropped while N are in flight", () => {
		const player = new SfxPlayer();

		player.playSfx("sfx.capped");
		player.playSfx("sfx.capped");
		player.playSfx("sfx.capped");

		const howl = FakeHowl.instances[0];
		expect(howl.play).toHaveBeenCalledTimes(2);

		// Freeing up a voice via onend lets a subsequent call through again.
		howl.triggerEnd(1);
		player.playSfx("sfx.capped");
		expect(howl.play).toHaveBeenCalledTimes(3);
	});

	it("uses opts.pitch when given instead of randomPitch", () => {
		const player = new SfxPlayer();
		vi.spyOn(Math, "random").mockReturnValue(0); // would pick pitchRange[0] and variants[0] if used

		player.playSfx("sfx.click", { pitch: 1.5 });

		const howl = FakeHowl.instances[0];
		expect(howl.rate).toHaveBeenCalledWith(1.5, 1);
	});

	it("picks pitch from pitchRange via randomPitch when opts.pitch is absent", () => {
		const player = new SfxPlayer();
		vi.spyOn(Math, "random").mockReturnValue(0.5);

		player.playSfx("sfx.click");

		const howl = FakeHowl.instances[0];
		// pitchRange [0.9, 1.1], Math.random() = 0.5 -> midpoint = 1.0
		expect(howl.rate).toHaveBeenCalledWith(1, 1);
	});

	it("does not create a second Howl instance for a reused variant src (cache hit)", () => {
		const player = new SfxPlayer();
		vi.spyOn(Math, "random").mockReturnValue(0); // always picks variants[0]

		player.playSfx("sfx.click");
		player.playSfx("sfx.click");

		expect(FakeHowl.instances).toHaveLength(1);
		expect(FakeHowl.instances[0].play).toHaveBeenCalledTimes(2);
	});

	it("passes the returned sound id to rate() and volume() so overlapping plays don't clobber each other", () => {
		const player = new SfxPlayer();
		vi.spyOn(Math, "random").mockReturnValue(0);

		player.playSfx("sfx.click", { pitch: 1.2, volume: 0.5 });
		player.playSfx("sfx.click", { pitch: 0.8, volume: 0.3 });

		const howl = FakeHowl.instances[0];
		expect(howl.rate).toHaveBeenNthCalledWith(1, 1.2, 1);
		expect(howl.volume).toHaveBeenNthCalledWith(1, 0.5, 1);
		expect(howl.rate).toHaveBeenNthCalledWith(2, 0.8, 2);
		expect(howl.volume).toHaveBeenNthCalledWith(2, 0.3, 2);
	});
});

describe("SfxPlayer voice lifecycle hooks", () => {
	beforeEach(() => {
		FakeHowl.instances = [];
	});

	afterEach(() => {
		vi.restoreAllMocks();
	});

	function hookedPlayer(onVoiceEnd: (id: string) => void) {
		return new SfxPlayer(
			(id) => (id.startsWith("mod:") ? { id, variants: [`/${id}.mp3`] } : undefined),
			{ onVoiceEnd }
		);
	}

	it("reports the cue id once when its voice ends", () => {
		const ended: string[] = [];
		const player = hookedPlayer((id) => ended.push(id));

		player.playSfx("mod:cue");
		FakeHowl.instances[0].triggerEnd(1);

		expect(ended).toEqual(["mod:cue"]);
	});

	it("reports a voice that fails to load, like one that ends", () => {
		const ended: string[] = [];
		const player = hookedPlayer((id) => ended.push(id));

		player.playSfx("mod:cue");
		FakeHowl.instances[0].triggerError("loaderror", 1);

		expect(ended).toEqual(["mod:cue"]);
	});

	it("never reports the same voice twice when end and an error both arrive", () => {
		const ended: string[] = [];
		const player = hookedPlayer((id) => ended.push(id));

		player.playSfx("mod:cue");
		const howl = FakeHowl.instances[0];
		howl.triggerError("playerror", 1);
		howl.triggerEnd(1);

		expect(ended).toEqual(["mod:cue"]);
	});

	it("reports every distinct voice of the same cue", () => {
		const ended: string[] = [];
		const player = hookedPlayer((id) => ended.push(id));

		player.playSfx("mod:cue");
		player.playSfx("mod:cue");
		const howl = FakeHowl.instances[0];
		howl.triggerEnd(1);
		howl.triggerEnd(2);

		expect(ended).toEqual(["mod:cue", "mod:cue"]);
	});

	it("reports a voice that admission stops, and drops nothing else", () => {
		const ended: string[] = [];
		const player = new SfxPlayer((id) => ({ id, variants: [`/${id}.mp3`], priority: 5 }), {
			onVoiceEnd: (id) => ended.push(id)
		});
		for (let index = 0; index < 24; index += 1) player.playSfx(`mod:${index}`);
		player.playSfx("mod:new");

		expect(ended).toEqual(["mod:0"]);
	});

	it("stays silent about a cue that never starts", () => {
		const ended: string[] = [];
		const player = new SfxPlayer(
			(id) =>
				id === "mod:capped" ? { id, variants: ["/capped.mp3"], maxConcurrent: 1 } : undefined,
			{ onVoiceEnd: (id) => ended.push(id) }
		);

		expect(player.playSfx("mod:unknown")).toBe(false);
		expect(player.playSfx("mod:capped")).toBe(true);
		expect(player.playSfx("mod:capped")).toBe(false);

		expect(ended).toEqual([]);
	});
});

describe("SfxPlayer.forgetSource", () => {
	beforeEach(() => {
		FakeHowl.instances = [];
	});

	it("unloads and drops the cached Howl of a revoked blob URL", () => {
		const player = new SfxPlayer(() => ({ id: "mod:cue", variants: ["blob:revoked"] }));

		player.playSfx("mod:cue");
		player.forgetSource("blob:revoked");
		player.playSfx("mod:cue");

		expect(FakeHowl.instances).toHaveLength(2);
		expect(FakeHowl.instances[0].unload).toHaveBeenCalledOnce();
	});

	it("is a no-op for a source it never cached", () => {
		const player = new SfxPlayer();

		expect(() => player.forgetSource("blob:absent")).not.toThrow();
		expect(FakeHowl.instances).toHaveLength(0);
	});
});

describe("SfxPlayer: loop playback", () => {
	beforeEach(() => {
		FakeHowl.instances = [];
	});

	it("startLoop plays the clip looping at the requested volume, without pitch jitter", () => {
		const player = new SfxPlayer();
		vi.spyOn(Math, "random").mockReturnValue(0.99);

		player.startLoop("loop.1", "sfx.click", 0.5);

		const howl = FakeHowl.instances[0];
		expect(howl.play).toHaveBeenCalledTimes(1);
		expect(howl.loop).toHaveBeenCalledWith(true, 1);
		expect(howl.volume).toHaveBeenCalledWith(0.5, 1);
		expect(howl.rate).not.toHaveBeenCalled();
	});

	it("startLoop shares the cached Howl of a one-shot playing the same src", () => {
		const player = new SfxPlayer();
		vi.spyOn(Math, "random").mockReturnValue(0);

		player.playSfx("sfx.click");
		player.startLoop("loop.1", "sfx.click", 0.5);

		expect(FakeHowl.instances).toHaveLength(1);
	});

	it("startLoop bypasses one-shot throttling and concurrency caps", () => {
		const player = new SfxPlayer();

		player.playSfx("sfx.capped");
		player.playSfx("sfx.capped");
		player.startLoop("loop.1", "sfx.capped", 1);
		player.startLoop("loop.2", "sfx.capped", 1);

		const howl = FakeHowl.instances[0];
		expect(howl.play).toHaveBeenCalledTimes(4);
	});

	it("unknown id warns once and does not play", () => {
		const player = new SfxPlayer();
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		player.startLoop("loop.1", "sfx.nope", 1);
		player.startLoop("loop.2", "sfx.nope", 1);

		expect(FakeHowl.instances).toHaveLength(0);
		expect(warn).toHaveBeenCalledTimes(1);
	});

	it("empty variants list is a safe no-op with a warning", () => {
		const player = new SfxPlayer();
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});

		expect(() => player.startLoop("loop.1", "sfx.empty", 1)).not.toThrow();
		expect(FakeHowl.instances).toHaveLength(0);
		expect(warn).toHaveBeenCalled();
	});

	it("stopLoop stops and unloops the running sound", () => {
		const player = new SfxPlayer();

		player.startLoop("loop.1", "sfx.click", 0.5);
		player.stopLoop("loop.1");

		const howl = FakeHowl.instances[0];
		expect(howl.loop).toHaveBeenCalledWith(false, 1);
		expect(howl.stop).toHaveBeenCalledWith(1);
	});

	it("stopping an unknown loop id is a no-op", () => {
		const player = new SfxPlayer();

		expect(() => player.stopLoop("loop.absent")).not.toThrow();
	});

	it("the loop handle is dropped on stop, a repeated stop plays nothing", () => {
		const player = new SfxPlayer();

		player.startLoop("loop.1", "sfx.click", 0.5);
		player.stopLoop("loop.1");
		const howl = FakeHowl.instances[0];
		howl.stop.mockClear();

		player.stopLoop("loop.1");

		expect(howl.stop).not.toHaveBeenCalled();
	});

	it("setLoopVolume retunes the running loop on its own sound id", () => {
		const player = new SfxPlayer();

		player.startLoop("loop.1", "sfx.click", 0.5);
		player.setLoopVolume("loop.1", 0.9);

		const howl = FakeHowl.instances[0];
		expect(howl.volume).toHaveBeenLastCalledWith(0.9, 1);
	});

	it("setLoopVolume on an unknown id is a no-op", () => {
		const player = new SfxPlayer();

		expect(() => player.setLoopVolume("loop.absent", 0.9)).not.toThrow();
	});
});
