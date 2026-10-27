import { describe, it, expect, beforeEach, afterEach, vi } from "vitest";
import { gsap } from "gsap";
import { storeCameraImpulse } from "$stores/cameraImpulse.svelte";
import { storeRenderSettings } from "$stores/renderSettings.svelte";
import { storeFxBudget } from "$stores/fxBudget.svelte";
import { storeAnimation } from "$stores/animation.svelte";
import { storeWebglCapability } from "$stores/webglCapability.svelte";
import { storePresentation } from "$stores/presentation.svelte";
import {
	punchOffset,
	shakeOffset,
	zoomFactorAt,
	type CameraPunch,
	type CameraShake,
	type CameraZoom
} from "$components/game/three/camera/cameraImpulse";
import { ZERO_CAMERA_OFFSET } from "$components/game/layout/cameraRig";

const originalReducedMotion = storeWebglCapability.reducedMotion;
const originalAnimationEnabled = storeAnimation.enabled;
const originalQuality = storePresentation.quality;
const originalCameraImpulses = storeRenderSettings.cameraImpulses;
const originalMaxCameraImpulses = storeFxBudget.maxCameraImpulses;

/** Drives GSAP's root clock by hand so the impulse envelopes are deterministic. */
function advance(seconds: number): void {
	gsap.updateRoot(gsap.globalTimeline.time() + seconds);
}

function firePunch(strength = 0.5, duration = 0.2): number | null {
	const impulse: CameraPunch = { kind: "punch", axis: "view", strength, duration };
	return storeCameraImpulse.fire(impulse);
}

/** The rest every test starts and ends on. */
function expectAtRest(): void {
	expect(storeCameraImpulse.offset).toEqual(ZERO_CAMERA_OFFSET);
	expect(storeCameraImpulse.zoom).toBe(1);
}

describe("storeCameraImpulse", () => {
	beforeEach(() => {
		gsap.ticker.lagSmoothing(false);
		storeWebglCapability.reducedMotion = false;
		storeAnimation.enabled = true;
		storePresentation.quality = "high";
		storeRenderSettings.cameraImpulses = true;
		storeFxBudget.maxCameraImpulses = 4;
		storeCameraImpulse.clear();
	});

	afterEach(() => {
		storeCameraImpulse.clear();
		storeWebglCapability.reducedMotion = originalReducedMotion;
		storeAnimation.enabled = originalAnimationEnabled;
		storePresentation.quality = originalQuality;
		storeRenderSettings.cameraImpulses = originalCameraImpulses;
		storeFxBudget.maxCameraImpulses = originalMaxCameraImpulses;
		vi.restoreAllMocks();
	});

	it("starts at rest with no live impulse", () => {
		expectAtRest();
		expect(storeCameraImpulse.activeCount).toBe(0);
	});

	it("registers a fired impulse with a distinct id", () => {
		const first = firePunch();
		const second = firePunch();
		expect(first).not.toBeNull();
		expect(second).not.toBeNull();
		expect(first).not.toBe(second);
		expect(storeCameraImpulse.activeCount).toBe(2);
	});

	it("moves the camera through the punch envelope and settles back at rest", () => {
		const impulse: CameraPunch = { kind: "punch", axis: "view", strength: 0.5, duration: 0.2 };
		storeCameraImpulse.fire(impulse);

		advance(0.1);
		expect(storeCameraImpulse.offset.y).toBeLessThan(0);
		expect(storeCameraImpulse.offset.y).toBeCloseTo(punchOffset(impulse, 0.5).y, 5);

		advance(0.11);
		expectAtRest();
		expect(storeCameraImpulse.activeCount).toBe(0);
	});

	it("moves the camera through the shake envelope and settles back at rest", () => {
		const impulse: CameraShake = { kind: "shake", intensity: 0.5, duration: 0.5, hz: 17 };
		storeCameraImpulse.fire(impulse);

		advance(0.25);
		const expected = shakeOffset(impulse, 0.5);
		expect(expected.x).not.toBe(0);
		expect(storeCameraImpulse.offset.x).toBeCloseTo(expected.x, 5);

		advance(0.26);
		expectAtRest();
		expect(storeCameraImpulse.activeCount).toBe(0);
	});

	it("multiplies concurrent zoom factors and keeps the offset at rest", () => {
		const zoomIn: CameraZoom = { kind: "zoom", factor: 1.5, duration: 0.5 };
		const zoomOut: CameraZoom = { kind: "zoom", factor: 0.8, duration: 0.5 };
		storeCameraImpulse.fire(zoomIn);
		storeCameraImpulse.fire(zoomOut);

		advance(0.25);
		const expected = zoomFactorAt(zoomIn, 0.5) * zoomFactorAt(zoomOut, 0.5);
		expect(expected).not.toBe(1);
		expect(storeCameraImpulse.zoom).toBeCloseTo(expected, 5);
		expect(storeCameraImpulse.offset).toEqual(ZERO_CAMERA_OFFSET);

		advance(0.26);
		expectAtRest();
		expect(storeCameraImpulse.activeCount).toBe(0);
	});

	it("clamps the composed zoom into 0.5..2", () => {
		const zoomIn: CameraZoom = { kind: "zoom", factor: 2, duration: 0.5 };
		storeCameraImpulse.fire(zoomIn);
		storeCameraImpulse.fire(zoomIn);
		advance(0.25);
		// Two peak zooms compose to 4; the camera must not get that close.
		expect(storeCameraImpulse.zoom).toBe(2);

		storeCameraImpulse.clear();
		const zoomOut: CameraZoom = { kind: "zoom", factor: 0.5, duration: 0.5 };
		storeCameraImpulse.fire(zoomOut);
		storeCameraImpulse.fire(zoomOut);
		advance(0.25);
		expect(storeCameraImpulse.zoom).toBe(0.5);
	});

	it("drops the oldest impulse at the cap", () => {
		storeFxBudget.maxCameraImpulses = 2;
		const first = firePunch(0.9, 10);
		const second = firePunch(0.2, 10);
		advance(3);

		const third = firePunch(0.5, 10);
		expect(storeCameraImpulse.activeCount).toBe(2);
		// The oldest gave way: cancelling the dropped id changes nothing.
		storeCameraImpulse.cancel(first!);
		expect(storeCameraImpulse.activeCount).toBe(2);
		// The composition holds only the survivor's peak (the newcomer is at
		// progress 0, i.e. at rest).
		expect(storeCameraImpulse.offset.y).toBeCloseTo(
			punchOffset({ kind: "punch", axis: "view", strength: 0.2, duration: 10 }, 0.3).y,
			5
		);
		storeCameraImpulse.cancel(second!);
		expect(storeCameraImpulse.activeCount).toBe(1);
		expect(third).not.toBeNull();
	});

	it("cancel stops one impulse and returns the camera to rest", () => {
		const id = firePunch(0.5, 10);
		advance(1);
		expect(storeCameraImpulse.offset.y).toBeLessThan(0);

		storeCameraImpulse.cancel(id!);
		expect(storeCameraImpulse.activeCount).toBe(0);
		expectAtRest();

		advance(2);
		expectAtRest();
	});

	it("clear stops every live impulse", () => {
		firePunch(0.5, 10);
		firePunch(0.4, 10);
		advance(1);
		expect(storeCameraImpulse.activeCount).toBe(2);
		expect(storeCameraImpulse.offset.y).toBeLessThan(0);

		storeCameraImpulse.clear();
		expect(storeCameraImpulse.activeCount).toBe(0);
		expectAtRest();

		advance(2);
		expectAtRest();
	});

	it("retires a zero-duration impulse without keeping its finished tween", () => {
		const toSpy = vi.spyOn(gsap, "to");
		storeCameraImpulse.fire({ kind: "punch", axis: "view", strength: 0.5, duration: 0 });
		const tween = toSpy.mock.results[toSpy.mock.results.length - 1]!.value as gsap.core.Tween;

		// The zero-length tween finishes inside `fire`, so the impulse is
		// retired at once: nothing is live and the camera never left its mark.
		expect(storeCameraImpulse.activeCount).toBe(0);
		expectAtRest();

		// The finished tween must not be tracked: a dead entry would leak for
		// the rest of the session, so `clear` has nothing left to kill.
		const killSpy = vi.spyOn(tween, "kill");
		storeCameraImpulse.clear();
		expect(killSpy).not.toHaveBeenCalled();

		advance(1);
		expect(storeCameraImpulse.activeCount).toBe(0);
		expectAtRest();
	});

	it("no-ops while any gate is engaged", () => {
		const gates: [string, () => void][] = [
			["the saved toggle is off", () => (storeRenderSettings.cameraImpulses = false)],
			["reduced motion is on", () => (storeWebglCapability.reducedMotion = true)],
			["animations are off", () => (storeAnimation.enabled = false)],
			["the quality tier is low", () => (storePresentation.quality = "low")]
		];
		for (const [name, engage] of gates) {
			storeCameraImpulse.clear();
			engage();
			expect(firePunch(), name).toBeNull();
			expect(storeCameraImpulse.activeCount, name).toBe(0);
			expectAtRest();
			advance(0.1);
			expectAtRest();
		}
	});

	it("no-ops when the camera-impulse budget is zero", () => {
		storeFxBudget.maxCameraImpulses = 0;
		expect(firePunch()).toBeNull();
		expect(storeCameraImpulse.activeCount).toBe(0);
		expectAtRest();
	});
});
