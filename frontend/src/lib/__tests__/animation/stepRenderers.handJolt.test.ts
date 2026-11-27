import { describe, expect, it, vi } from "vitest";
import type { gsap } from "gsap";
import {
	handJoltRenderer,
	MAX_JOLTED_CARDS
} from "$components/game/animation/stepRenderers/handJolt";
import { screenFlashRenderer } from "$components/game/animation/stepRenderers/screenFlash";
import {
	createDefaultFlightPose,
	type FlightPose,
	type RenderContext
} from "$components/game/animation/renderContext";
import { storeDamageFx } from "$stores/damageFx.svelte";
import { storeAnimation } from "$stores/animation.svelte";

function contextWith(
	poses: Map<string, FlightPose>,
	ids: (username: string) => string[],
	overrides: Partial<RenderContext> = {}
): RenderContext {
	return {
		getPose: (id: string, start: FlightPose) => {
			let pose = poses.get(id);
			if (!pose) {
				pose = { ...start };
				poses.set(id, pose);
			}
			return pose;
		},
		resolveAnchor: () => [0, 0, 0],
		bumpPose: vi.fn(),
		handCardIds: ids,
		...overrides
	};
}

function handOf(count: number): Map<string, FlightPose> {
	const poses = new Map<string, FlightPose>();
	for (let index = 0; index < count; index++) {
		poses.set(`ring:bob:${index}`, createDefaultFlightPose({ x: index - 1, z: 2, spinDeg: 5 }));
	}
	return poses;
}

describe("handJoltRenderer", () => {
	it("trembles every listed card and settles on the captured pose", () => {
		const poses = handOf(3);
		const ctx = contextWith(poses, (user) =>
			user === "bob" ? ["ring:bob:0", "ring:bob:1", "ring:bob:2"] : []
		);
		const handle = handJoltRenderer(
			{ op: "handJolt", target: "seat:bob", payload: { amplitude: 0.2, duration: 0.5 } },
			ctx
		);
		const timeline = handle.blocking as gsap.core.Timeline;
		expect(timeline.duration()).toBeCloseTo(0.5, 5);
		timeline.progress(0.2, false);
		const moved = [...poses.values()].some((pose, index) => pose.x !== index - 1);
		expect(moved).toBe(true);
		timeline.progress(1, false);
		[...poses.values()].forEach((pose, index) => {
			expect(pose.x).toBeCloseTo(index - 1, 9);
			expect(pose.z).toBeCloseTo(2, 9);
			expect(pose.spinDeg).toBeCloseTo(5, 9);
		});
		expect(ctx.bumpPose).toHaveBeenCalled();
	});

	it("scatters cards away from the seat anchor and springs them back", () => {
		const poses = handOf(3);
		const ctx = contextWith(poses, () => ["ring:bob:0", "ring:bob:2"], {
			resolveAnchor: () => [0, 0, 0]
		});
		const timeline = handJoltRenderer(
			{
				op: "handJolt",
				target: "seat:bob",
				payload: { mode: "scatter", amplitude: 1, duration: 1 }
			},
			ctx
		).blocking as gsap.core.Timeline;
		timeline.progress(0.3, false);
		const left = poses.get("ring:bob:0") as FlightPose;
		const right = poses.get("ring:bob:2") as FlightPose;
		expect(Math.hypot(left.x, left.z)).toBeGreaterThan(Math.hypot(-1, 2));
		expect(Math.hypot(right.x, right.z)).toBeGreaterThan(Math.hypot(1, 2));
		expect(left.y).toBeGreaterThan(0);
		timeline.progress(1, false);
		expect(left.x).toBeCloseTo(-1, 9);
		expect(left.y).toBeCloseTo(0, 9);
		expect(right.z).toBeCloseTo(2, 9);
		expect(poses.get("ring:bob:1")?.x).toBe(0);
	});

	it("is a zero-length no-op while fast-forwarding, for a non-seat or an empty hand", () => {
		const poses = handOf(1);
		const listed = (): string[] => ["ring:bob:0"];
		expect(
			handJoltRenderer(
				{ op: "handJolt", target: "seat:bob" },
				contextWith(poses, listed, { fastForwarding: true })
			).blocking
		).toBeNull();
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});
		expect(
			handJoltRenderer({ op: "handJolt", target: "discard-pile" }, contextWith(poses, listed))
				.blocking
		).toBeNull();
		expect(warn).toHaveBeenCalled();
		warn.mockRestore();
		expect(
			handJoltRenderer(
				{ op: "handJolt", target: "seat:bob" },
				contextWith(poses, () => [])
			).blocking
		).toBeNull();
		expect(
			handJoltRenderer(
				{ op: "handJolt", target: "seat:bob" },
				{ ...contextWith(poses, listed), handCardIds: undefined }
			).blocking
		).toBeNull();
	});

	it("stays still while animations are off", () => {
		const previous = storeAnimation.enabled;
		storeAnimation.enabled = false;
		try {
			const poses = handOf(1);
			const handle = handJoltRenderer(
				{ op: "handJolt", target: "seat:bob" },
				contextWith(poses, () => ["ring:bob:0"])
			);
			expect(handle.blocking).toBeNull();
		} finally {
			storeAnimation.enabled = previous;
		}
	});

	it("holds each card until the jolt ends or is skipped", () => {
		const poses = handOf(2);
		const holdPose = vi.fn();
		const ids = ["ring:bob:0", "ring:bob:1"];
		const handle = handJoltRenderer(
			{ op: "handJolt", target: "seat:bob" },
			contextWith(poses, () => ids, { holdPose })
		);
		expect(holdPose.mock.calls).toEqual([
			["ring:bob:0", true],
			["ring:bob:1", true]
		]);
		holdPose.mockClear();
		handle.skip();
		expect(holdPose.mock.calls).toEqual([
			["ring:bob:0", false],
			["ring:bob:1", false]
		]);
		expect(poses.get("ring:bob:0")?.x).toBeCloseTo(-1, 9);
		holdPose.mockClear();
		handle.skip();
		expect(holdPose).not.toHaveBeenCalled();
	});

	it("releases the holds when the jolt completes naturally", () => {
		const poses = handOf(2);
		const holdPose = vi.fn();
		const ids = ["ring:bob:0", "ring:bob:1"];
		const handle = handJoltRenderer(
			{ op: "handJolt", target: "seat:bob" },
			contextWith(poses, () => ids, { holdPose })
		);
		holdPose.mockClear();
		(handle.blocking as gsap.core.Timeline).progress(1, false);
		expect(holdPose.mock.calls).toEqual([
			["ring:bob:0", false],
			["ring:bob:1", false]
		]);
	});

	it("caps the number of jolted cards", () => {
		const count = MAX_JOLTED_CARDS + 10;
		const poses = handOf(count);
		const ids = [...poses.keys()];
		const getPose = vi.fn((id: string) => poses.get(id) as FlightPose);
		handJoltRenderer(
			{ op: "handJolt", target: "seat:bob" },
			contextWith(poses, () => ids, { getPose })
		);
		expect(getPose).toHaveBeenCalledTimes(MAX_JOLTED_CARDS);
	});
});

describe("screenFlashRenderer", () => {
	it("forwards a clamped flash and never blocks", () => {
		const flash = vi.spyOn(storeDamageFx, "flash").mockImplementation(() => {});
		const timeline = screenFlashRenderer(
			{
				op: "screenFlash",
				target: "screen",
				payload: { color: "#ff2200", intensity: 3, duration: 9, punch: 1 }
			},
			contextWith(new Map(), () => [])
		);
		expect(timeline.duration()).toBe(0);
		expect(flash).toHaveBeenCalledWith({
			color: "#ff2200",
			intensity: 1,
			duration: 2,
			punch: 0.45
		});
		flash.mockRestore();
	});

	it("uses the defaults and stays silent while fast-forwarding", () => {
		const flash = vi.spyOn(storeDamageFx, "flash").mockImplementation(() => {});
		screenFlashRenderer(
			{ op: "screenFlash", target: "screen" },
			contextWith(new Map(), () => [])
		);
		expect(flash).toHaveBeenCalledWith({
			color: undefined,
			intensity: 0.7,
			duration: 0.5,
			punch: 0
		});
		flash.mockClear();
		screenFlashRenderer(
			{ op: "screenFlash", target: "screen" },
			contextWith(new Map(), () => [], { fastForwarding: true })
		);
		expect(flash).not.toHaveBeenCalled();
		flash.mockRestore();
	});
});
