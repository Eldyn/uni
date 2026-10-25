import { describe, expect, it, beforeEach } from "vitest";
import { storeModSounds } from "$stores/modSounds.svelte";

const HASH = "74f81fe167d99b4cb41d6d0ccda82278caee9f3e2f25d5e5a3936ff3dcec60d0";

function payload(): unknown {
	return {
		mods: [
			{
				id: "sfxmod",
				sounds: [
					{
						id: "sfxmod:apple",
						takes: [
							{
								url: "/assets/sfxmod/sfx/sound/low/abcd1234",
								hash: HASH,
								codec: "aac",
								bytes: 5,
								duration_ms: 500
							}
						],
						gain: 1,
						pitch_range: [1, 1],
						channel: "board",
						cooldown_ms: 0,
						max_concurrent: 4,
						priority: 5
					}
				]
			}
		]
	};
}

describe("storeModSounds", () => {
	beforeEach(() => {
		storeModSounds.clear();
	});

	it("installs the sounds listing of a defs packet", () => {
		storeModSounds.ingestDefs(payload());
		expect(storeModSounds.has("sfxmod:apple")).toBe(true);
		expect(storeModSounds.cue("sfxmod:apple")?.channel).toBe("board");
		// The definition exists only after the bytes are verified and decoded.
		expect(storeModSounds.definitionFor("sfxmod:apple")).toBeUndefined();
	});

	it("clears the registry and drops the definition", () => {
		storeModSounds.ingestDefs(payload());
		storeModSounds.clear();
		expect(storeModSounds.has("sfxmod:apple")).toBe(false);
	});

	it("a core id is never registered from a mod listing", () => {
		storeModSounds.ingestDefs({
			mods: [
				{
					id: "sfxmod",
					sounds: [{ id: "sfxmod:sfx.ui.tick", takes: [] }]
				}
			]
		});
		expect(storeModSounds.has("sfxmod:sfx.ui.tick")).toBe(false);
	});
});
