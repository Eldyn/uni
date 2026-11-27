import { describe, it, expect, beforeEach, afterEach } from "vitest";
import {
	DEFAULT_FLASH_EDGE_RGB,
	DEFAULT_FLASH_INNER_RGB,
	DEFAULT_FLASH_RGB,
	flashEdgeRgb,
	flashInnerRgb,
	flashRgb,
	storeDamageFx
} from "$stores/damageFx.svelte";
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

	it("plays an authored tinted flash with an optional punch", () => {
		storeDamageFx.flash({ color: "#00ff80", intensity: 0.6, duration: 0.4, punch: 0 });
		expect(storeDamageFx.flashOpacity).toBeCloseTo(0.6, 5);
		expect(storeDamageFx.flashColor).toBe("0, 255, 128");
		expect(storeCameraImpulse.activeCount).toBe(0);
		storeDamageFx.flash({ intensity: 2, duration: 0.4, punch: 0.2 });
		expect(storeDamageFx.flashOpacity).toBe(1);
		expect(storeDamageFx.flashColor).toBe(DEFAULT_FLASH_RGB);
		expect(storeCameraImpulse.activeCount).toBe(1);
	});

	it("skips the authored flash while animations are off", () => {
		storeAnimation.enabled = false;
		storeDamageFx.flash({ intensity: 0.8, duration: 0.4, punch: 0.2 });
		expect(storeDamageFx.flashOpacity).toBe(0);
		expect(storeCameraImpulse.activeCount).toBe(0);
	});

	it("resets the tint for a draw-damage flash after an authored one", () => {
		storeDamageFx.flash({ color: "#0000ff", intensity: 0.5, duration: 0.4, punch: 0 });
		storeDamageFx.triggerDamage(2);
		expect(storeDamageFx.flashColor).toBe(DEFAULT_FLASH_RGB);
		expect(storeDamageFx.flashInnerColor).toBe(DEFAULT_FLASH_INNER_RGB);
		expect(storeDamageFx.flashEdgeColor).toBe(DEFAULT_FLASH_EDGE_RGB);
	});

	it("parses a flash tint and falls back to red", () => {
		expect(flashRgb("#102030")).toBe("16, 32, 48");
		expect(flashRgb("red")).toBe(DEFAULT_FLASH_RGB);
		expect(flashRgb(undefined)).toBe(DEFAULT_FLASH_RGB);
	});

	it("darkens the edge stop for a custom tint and keeps the old draw edge", () => {
		expect(flashEdgeRgb("#00ff80")).toBe("0, 179, 90");
		expect(flashEdgeRgb(undefined)).toBe(DEFAULT_FLASH_EDGE_RGB);
		expect(flashInnerRgb("#00ff80")).toBe("0, 255, 128");
		expect(flashInnerRgb(undefined)).toBe(DEFAULT_FLASH_INNER_RGB);
		storeDamageFx.flash({ color: "#00ff80", intensity: 0.5, duration: 0.4, punch: 0 });
		expect(storeDamageFx.flashEdgeColor).toBe("0, 179, 90");
		expect(storeDamageFx.flashInnerColor).toBe("0, 255, 128");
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
