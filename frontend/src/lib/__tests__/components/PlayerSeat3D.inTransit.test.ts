// The ring layout effect measures pose.x/z and pose.spinDeg untracked, so a
// foreign writer that moves a ring card would go unnoticed until some reactive
// input of that effect changes. The claim behind the untrack is that a card
// animation always flips `cardRegistry.isInTransit` around its write. This
// proves that flip really invalidates the effect and starts a correcting tween
// — without it, the untrack would strand a card at whatever pose another owner
// left it in.

import { describe, it, expect, vi, afterEach } from "vitest";
import { gsap } from "gsap";
import { tick } from "svelte";
import MockThrelte from "./MockThrelte.svelte";

vi.mock("@threlte/core", () => ({
	T: new Proxy({}, { get: () => MockThrelte }),
	useTask: vi.fn()
}));

function makeFakeTexture() {
	return {
		repeat: { set: vi.fn() },
		offset: { x: 0 },
		needsUpdate: false,
		dispose: vi.fn(),
		clone: () => makeFakeTexture()
	};
}

vi.mock("$components/game/three/avatarTexture", async (importOriginal) => ({
	...(await importOriginal<typeof import("$components/game/three/avatarTexture")>()),
	loadAvatarTexture: vi.fn(() => Promise.resolve(makeFakeTexture()))
}));

import { render, cleanup } from "@testing-library/svelte";
import PlayerSeat3D from "$components/game/three/PlayerSeat3D.svelte";
import { CardRegistry, CARD_REGISTRY_KEY } from "$components/game/animation/cardRegistry.svelte";

describe("PlayerSeat3D ring pose ownership", () => {
	afterEach(() => {
		cleanup();
		gsap.globalTimeline.clear();
	});

	it("re-corrects a foreign pose write when the in-transit flag flips", async () => {
		const registry = new CardRegistry();
		const seat = { x: 0, z: 0, rotationY: 0.5 };
		const player = { username: "hank", card_count: 1, is_bot: false };

		render(PlayerSeat3D, {
			props: { player, seat, color: "#00ff00" },
			context: new Map([[CARD_REGISTRY_KEY, registry]])
		});
		await tick();
		await tick();

		const key = "ring:hank:0";
		const pose = registry.getPose(key)!;
		expect(pose).toBeDefined();
		expect(gsap.getTweensOf(pose)).toHaveLength(0);
		const targetX = pose.x;

		// A foreign write with no other reactive input touched: the untracked
		// read must not observe it on its own.
		pose.x = targetX + 0.4;
		await tick();
		expect(gsap.getTweensOf(pose)).toHaveLength(0);

		// The flag an animation owner flips around its write is the only signal
		// the effect gets.
		registry.markInTransit(key, true);
		await tick();
		expect(gsap.getTweensOf(pose)).toHaveLength(0);

		registry.markInTransit(key, false);
		await tick();

		const correcting = gsap.getTweensOf(pose)[0];
		expect(correcting).toBeDefined();
		expect(correcting.vars.x).toBeCloseTo(targetX);
	});
});
