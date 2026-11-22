import { describe, expect, it } from "vitest";
import { AnimationClip, AnimationMixer, Group, LoopOnce, NumberKeyframeTrack } from "three";
import { ModelClipController } from "$components/game/three/modelClipController";
import { parseModelPlayback } from "$components/game/three/modelPlayback";

function clip(name: string, duration = 1): AnimationClip {
	return new AnimationClip(name, duration, [
		new NumberKeyframeTrack(".position[x]", [0, duration], [0, 1])
	]);
}

function controller(): ModelClipController {
	const root = new Group();
	const clips = [clip("idle", 1), clip("hit", 0.5)];
	return new ModelClipController(new AnimationMixer(root), clips);
}

const playback = parseModelPlayback(undefined, undefined, undefined);

describe("parseModelPlayback", () => {
	it("defaults to repeat, speed 1 and fade 0.15", () => {
		expect(playback).toEqual({ loop: "repeat", speed: 1, fade: 0.15 });
	});

	it("clamps speed and fade and accepts a known loop", () => {
		expect(parseModelPlayback("once", 9, 9)).toEqual({ loop: "once", speed: 4, fade: 1 });
		expect(parseModelPlayback("bogus", -1, -1)).toEqual({
			loop: "repeat",
			speed: 0,
			fade: 0
		});
	});
});

describe("ModelClipController", () => {
	it("plays a named clip and reports an unknown clip", () => {
		const value = controller();
		expect(value.play("hit", playback)).toBe(true);
		expect(value.play("missing", playback)).toBe(false);
	});

	it("sets loop and speed on the action", () => {
		const value = controller();
		value.play("hit", { loop: "once", speed: 2, fade: 0 });
		const action = value.currentAction;
		expect(action?.loop).toBe(LoopOnce);
		expect(action?.clampWhenFinished).toBe(true);
		expect(action?.timeScale).toBe(2);
	});

	it("crossfades from the current action", () => {
		const value = controller();
		value.play("idle", { loop: "repeat", speed: 1, fade: 0 });
		value.update(0.1);
		const first = value.currentAction;
		value.play("hit", { loop: "repeat", speed: 1, fade: 0.2 });
		const second = value.currentAction;
		expect(second).not.toBe(first);
		value.update(0.1);
		expect(first?.getEffectiveWeight()).toBeLessThan(1);
		expect(second?.getEffectiveWeight()).toBeGreaterThan(0);
	});

	it("restarts the same clip when play is called", () => {
		const value = controller();
		value.play("idle", playback);
		value.update(0.4);
		const action = value.currentAction;
		value.play("idle", { loop: "repeat", speed: 1, fade: 0 });
		expect(value.currentAction).toBe(action);
		expect(action?.time).toBe(0);
	});

	it("updates the mixer and stops every action", () => {
		const value = controller();
		value.play("idle", playback);
		value.update(0.2);
		expect(value.currentAction?.time).toBeGreaterThan(0);
		value.stop();
		expect(value.currentAction).toBeNull();
	});
});
