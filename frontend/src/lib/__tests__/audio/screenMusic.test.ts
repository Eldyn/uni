// The Workshop screen's music: the screen maps to a track the catalogue
// really has, and asking for the same track again (a tab mount, a query
// change) does not stop or restart it.

import { beforeEach, describe, expect, it, vi } from "vitest";

const { FakeHowl, HowlerMock } = vi.hoisted(() => {
	class FakeHowl {
		static instances: FakeHowl[] = [];
		play = vi.fn();
		stop = vi.fn();
		fade = vi.fn();
		unload = vi.fn();

		constructor() {
			FakeHowl.instances.push(this);
		}
	}
	return {
		FakeHowl,
		HowlerMock: { ctx: {}, masterGain: {}, volume: vi.fn() }
	};
});

vi.mock("howler", () => ({ Howl: FakeHowl, Howler: HowlerMock }));

import { SCREEN_MUSIC } from "$data/audioCatalogs";
import { MUSIC_CATALOG } from "$data/audioCatalogs";
import { resolveMusicForContext } from "$lib/audio/audioLogic";
import { MusicPlayer } from "$lib/audio/musicPlayer";

describe("Workshop screen music", () => {
	beforeEach(() => {
		FakeHowl.instances = [];
	});

	it("maps every screen that has music to a track the catalogue holds", () => {
		for (const [screen, trackId] of Object.entries(SCREEN_MUSIC)) {
			expect(trackId, screen).toBeTruthy();
			expect(MUSIC_CATALOG[trackId as string], screen).toBeDefined();
		}
	});

	it("gives the Workshop screen a track", () => {
		const trackId = resolveMusicForContext("workshop");
		expect(trackId).toBe("music.fuzzsong");
		expect(MUSIC_CATALOG[trackId as string]).toBeDefined();
	});

	it("keeps playing when the tab mounts, because the same id is asked again", () => {
		const trackId = resolveMusicForContext("workshop") as string;
		const player = new MusicPlayer();
		void player.playTrack(trackId);
		const first = FakeHowl.instances[0];
		expect(first).toBeDefined();

		// INFO: a tab mount re-runs the screen effect and asks for the same id.
		void player.playTrack(resolveMusicForContext("workshop") as string);
		expect(first.stop).not.toHaveBeenCalled();
		expect(FakeHowl.instances).toHaveLength(1);
	});
});
