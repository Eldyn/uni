import { describe, it, expect, beforeEach, afterEach } from "vitest";
import { storeDamageFx } from "$stores/damageFx.svelte";
import { storeCameraImpulse } from "$stores/cameraImpulse.svelte";
import { storeAnimation } from "$stores/animation.svelte";
import { storeRenderSettings } from "$stores/renderSettings.svelte";
import { storeWebglCapability } from "$stores/webglCapability.svelte";
import { storePresentation } from "$stores/presentation.svelte";

const originalReducedMotion = storeWebglCapability.reducedMotion;
const originalAnimationEnabled = storeAnimation.enabled;
const originalQuality = storePresentation.quality;
const originalCameraImpulses = storeRenderSettings.cameraImpulses;

describe("storeDamageFx", () => {
	beforeEach(() => {
		storeWebglCapability.reducedMotion = false;
		storeAnimation.enabled = true;
		storePresentation.quality = "high";
		storeRenderSettings.cameraImpulses = true;
		storeDamageFx.reset();
	});

	afterEach(() => {
		storeDamageFx.reset();
		storeWebglCapability.reducedMotion = originalReducedMotion;
		storeAnimation.enabled = originalAnimationEnabled;
		storePresentation.quality = originalQuality;
		storeRenderSettings.cameraImpulses = originalCameraImpulses;
	});

	it("initializes with zero flashOpacity and the camera at rest", () => {
		expect(storeDamageFx.flashOpacity).toBe(0);
		expect(storeCameraImpulse.offset).toEqual({ x: 0, y: 0, z: 0 });
		expect(storeCameraImpulse.zoom).toBe(1);
	});

	it("triggers the damage flash and a knockback punch", () => {
		storeDamageFx.triggerDamage(4);
		expect(storeDamageFx.flashOpacity).toBeGreaterThan(0);
		expect(storeDamageFx.flashOpacity).toBeLessThanOrEqual(1);
		expect(storeCameraImpulse.activeCount).toBe(1);
	});

	it("still flashes but skips the punch while camera impulses are gated", () => {
		storeRenderSettings.cameraImpulses = false;
		storeDamageFx.triggerDamage(4);
		expect(storeDamageFx.flashOpacity).toBeGreaterThan(0);
		expect(storeCameraImpulse.activeCount).toBe(0);
	});

	it("does not trigger when storeAnimation.enabled is false", () => {
		storeAnimation.enabled = false;
		storeDamageFx.triggerDamage(4);
		expect(storeDamageFx.flashOpacity).toBe(0);
		expect(storeCameraImpulse.activeCount).toBe(0);
		expect(storeCameraImpulse.offset).toEqual({ x: 0, y: 0, z: 0 });
	});

	it("reset clears flashOpacity and the camera impulse", () => {
		storeDamageFx.triggerDamage(2);
		expect(storeCameraImpulse.activeCount).toBe(1);

		storeDamageFx.reset();
		expect(storeDamageFx.flashOpacity).toBe(0);
		expect(storeCameraImpulse.activeCount).toBe(0);
		expect(storeCameraImpulse.offset).toEqual({ x: 0, y: 0, z: 0 });
	});
});
