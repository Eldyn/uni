import { describe, it, expect, beforeEach, afterEach, vi } from "vitest";
import {
	CARD_PALETTE_ATTRIBUTE,
	RenderSettings,
	SETTINGS_STORAGE_KEY
} from "$stores/renderSettings.svelte";
import { storeWebglCapability } from "$stores/webglCapability.svelte";
import { storeAnimation } from "$stores/animation.svelte";
import { storePresentation } from "$stores/presentation.svelte";

describe("RenderSettings store", () => {
	beforeEach(() => {
		localStorage.clear();
		vi.restoreAllMocks();
	});

	it("initializes with default values", () => {
		const store = new RenderSettings();
		expect(store.cardRenderMode).toBe("atlas");
		expect(["full", "capped"]).toContain(store.drawPileThickness);
		expect(store.clickToPlay).toBe(true);
		expect(store.syncCursorOnClick).toBe(true);
		expect(store.autoScrollOnEdgeCreep).toBe(true);
		expect(store.matRipple).toBe(true);
		expect(store.particles).toBe(true);
		expect(store.cameraImpulses).toBe(true);
		expect(store.screenEffects).toBe(true);
		expect(store.colourBlindCards).toBe(false);
	});

	it("persists updates to localStorage via property assignments", () => {
		const store = new RenderSettings();
		store.drawPileThickness = "capped";
		expect(localStorage.getItem(SETTINGS_STORAGE_KEY)).toContain('"drawPileThickness":"capped"');
		store.syncCursorOnClick = false;
		expect(localStorage.getItem(SETTINGS_STORAGE_KEY)).toContain('"syncCursorOnClick":false');
		store.cardRenderMode = "instanced";
		expect(localStorage.getItem(SETTINGS_STORAGE_KEY)).toContain('"cardRenderMode":"instanced"');
		store.clickToPlay = false;
		expect(localStorage.getItem(SETTINGS_STORAGE_KEY)).toContain('"clickToPlay":false');
		store.autoScrollOnEdgeCreep = false;
		expect(localStorage.getItem(SETTINGS_STORAGE_KEY)).toContain('"autoScrollOnEdgeCreep":false');
	});

	it("persists updates to localStorage via setter methods", () => {
		const store = new RenderSettings();
		store.setCardRenderMode("legacy");
		store.setDrawPileThickness("capped");
		store.setClickToPlay(false);
		store.setSyncCursorOnClick(false);
		store.setAutoScrollOnEdgeCreep(false);
		store.setMatRipple(false);
		store.setAmbientDust(true);
		store.setParticles(false);
		store.setCameraImpulses(false);
		store.setScreenEffects(false);
		store.setColourBlindCards(true);

		const persisted = JSON.parse(localStorage.getItem(SETTINGS_STORAGE_KEY)!);
		expect(persisted).toEqual({
			cardRenderMode: "legacy",
			drawPileThickness: "capped",
			clickToPlay: false,
			syncCursorOnClick: false,
			autoScrollOnEdgeCreep: false,
			matRipple: false,
			ambientDust: true,
			particles: false,
			cameraImpulses: false,
			screenEffects: false,
			colourBlindCards: true
		});
	});

	it("hydrates from valid localStorage, ignoring removed legacy keys", () => {
		localStorage.setItem(
			SETTINGS_STORAGE_KEY,
			JSON.stringify({
				cardRenderMode: "legacy",
				drawPileThickness: "capped",
				clickToPlay: false,
				syncCursorOnClick: false,
				autoScrollOnEdgeCreep: false,
				matRipple: false,
				ambientDust: true,
				particles: false,
				cameraImpulses: false,
				screenEffects: false,
				removedSettingKey: "legacy-value"
			})
		);
		const store = new RenderSettings();
		expect(store.cardRenderMode).toBe("legacy");
		expect(store.drawPileThickness).toBe("capped");
		expect(store.clickToPlay).toBe(false);
		expect(store.syncCursorOnClick).toBe(false);
		expect(store.autoScrollOnEdgeCreep).toBe(false);
		expect(store.matRipple).toBe(false);
		expect(store.ambientDust).toBe(true);
		expect(store.particles).toBe(false);
		expect(store.cameraImpulses).toBe(false);
		expect(store.screenEffects).toBe(false);
	});

	it("handles malformed JSON in localStorage gracefully", () => {
		localStorage.setItem(SETTINGS_STORAGE_KEY, "{corrupt-json");
		const store = new RenderSettings();
		expect(store.cardRenderMode).toBe("atlas");
		expect(["full", "capped"]).toContain(store.drawPileThickness);
		expect(store.clickToPlay).toBe(true);
		expect(store.syncCursorOnClick).toBe(true);
		expect(store.autoScrollOnEdgeCreep).toBe(true);
	});

	it("gracefully handles localStorage.setItem throwing quota exceptions", () => {
		const store = new RenderSettings();
		vi.spyOn(Storage.prototype, "setItem").mockImplementation(() => {
			throw new Error("QuotaExceededError");
		});

		expect(() => {
			store.cardRenderMode = "legacy";
		}).not.toThrow();
		expect(store.cardRenderMode).toBe("legacy");
	});

	it("merges matRipple and ambientDust defaults into a saved blob missing those keys", () => {
		localStorage.setItem(
			SETTINGS_STORAGE_KEY,
			JSON.stringify({
				cardRenderMode: "legacy",
				drawPileThickness: "capped",
				clickToPlay: false,
				syncCursorOnClick: false,
				autoScrollOnEdgeCreep: false
			})
		);
		const store = new RenderSettings();
		expect(store.matRipple).toBe(true);
		expect(typeof store.ambientDust).toBe("boolean");
		expect(store.particles).toBe(true);
		expect(store.cameraImpulses).toBe(true);
		expect(store.screenEffects).toBe(true);
	});

	it("round-trips the particles toggle through the persistence key", () => {
		const store = new RenderSettings();
		store.particles = false;
		expect(localStorage.getItem(SETTINGS_STORAGE_KEY)).toContain('"particles":false');

		const reloaded = new RenderSettings();
		expect(reloaded.particles).toBe(false);
		expect(reloaded.particlesActive).toBe(false);
	});

	it("round-trips the cameraImpulses toggle through the persistence key", () => {
		const store = new RenderSettings();
		store.cameraImpulses = false;
		expect(localStorage.getItem(SETTINGS_STORAGE_KEY)).toContain('"cameraImpulses":false');

		const reloaded = new RenderSettings();
		expect(reloaded.cameraImpulses).toBe(false);
		expect(reloaded.cameraImpulsesActive).toBe(false);
	});

	it("round-trips the screenEffects toggle through the persistence key", () => {
		const store = new RenderSettings();
		store.screenEffects = false;
		expect(localStorage.getItem(SETTINGS_STORAGE_KEY)).toContain('"screenEffects":false');

		const reloaded = new RenderSettings();
		expect(reloaded.screenEffects).toBe(false);
		expect(reloaded.screenEffectsActive).toBe(false);
	});
});

describe("RenderSettings colour-blind cards", () => {
	beforeEach(() => {
		localStorage.clear();
		document.documentElement.removeAttribute(CARD_PALETTE_ATTRIBUTE);
	});

	afterEach(() => {
		document.documentElement.removeAttribute(CARD_PALETTE_ATTRIBUTE);
	});

	it("defaults off, so dark mode keeps the shipped suits", () => {
		const store = new RenderSettings();
		expect(store.colourBlindCards).toBe(false);
		expect(document.documentElement.hasAttribute(CARD_PALETTE_ATTRIBUTE)).toBe(false);
	});

	it("persists the choice and restores it on the next load", () => {
		const store = new RenderSettings();
		store.setColourBlindCards(true);
		expect(localStorage.getItem(SETTINGS_STORAGE_KEY)).toContain('"colourBlindCards":true');

		const reloaded = new RenderSettings();
		expect(reloaded.colourBlindCards).toBe(true);
	});

	it("marks the html element for the DOM card tokens while on", () => {
		const store = new RenderSettings();
		store.colourBlindCards = true;
		expect(document.documentElement.getAttribute(CARD_PALETTE_ATTRIBUTE)).toBe("friendly");
	});

	it("clears the marker when turned off again", () => {
		const store = new RenderSettings();
		store.colourBlindCards = true;
		store.colourBlindCards = false;
		expect(document.documentElement.hasAttribute(CARD_PALETTE_ATTRIBUTE)).toBe(false);
	});

	it("applies the stored choice to the html element on load", () => {
		localStorage.setItem(SETTINGS_STORAGE_KEY, JSON.stringify({ colourBlindCards: true }));
		const store = new RenderSettings();
		expect(store.colourBlindCards).toBe(true);
		expect(document.documentElement.getAttribute(CARD_PALETTE_ATTRIBUTE)).toBe("friendly");
	});

	it("ignores a non-boolean stored value", () => {
		localStorage.setItem(SETTINGS_STORAGE_KEY, JSON.stringify({ colourBlindCards: "yes" }));
		const store = new RenderSettings();
		expect(store.colourBlindCards).toBe(false);
	});
});

describe("RenderSettings tier defaults", () => {
	const originalHardwareAccelerated = storeWebglCapability.hardwareAccelerated;
	const originalReducedMotion = storeWebglCapability.reducedMotion;

	beforeEach(() => {
		localStorage.clear();
	});

	afterEach(() => {
		storeWebglCapability.hardwareAccelerated = originalHardwareAccelerated;
		storeWebglCapability.reducedMotion = originalReducedMotion;
	});

	it("defaults ambientDust to true on the high device tier", () => {
		storeWebglCapability.hardwareAccelerated = true;
		storeWebglCapability.reducedMotion = false;
		expect(storeWebglCapability.deviceTier).toBe("high");

		const store = new RenderSettings();
		expect(store.ambientDust).toBe(true);
		expect(store.matRipple).toBe(true);
	});

	it("defaults ambientDust to false on the low device tier", () => {
		storeWebglCapability.hardwareAccelerated = false;
		storeWebglCapability.reducedMotion = false;
		expect(storeWebglCapability.deviceTier).toBe("low");

		const store = new RenderSettings();
		expect(store.ambientDust).toBe(false);
		expect(store.matRipple).toBe(true);
	});
});

describe("RenderSettings active getters", () => {
	const originalHardwareAccelerated = storeWebglCapability.hardwareAccelerated;
	const originalReducedMotion = storeWebglCapability.reducedMotion;
	const originalAnimationEnabled = storeAnimation.enabled;

	beforeEach(() => {
		localStorage.clear();
		storeWebglCapability.hardwareAccelerated = true;
		storeWebglCapability.reducedMotion = false;
		storeAnimation.enabled = true;
	});

	afterEach(() => {
		storeWebglCapability.hardwareAccelerated = originalHardwareAccelerated;
		storeWebglCapability.reducedMotion = originalReducedMotion;
		storeAnimation.enabled = originalAnimationEnabled;
	});

	it("both active getters are true when toggles are on and no gate is engaged", () => {
		const store = new RenderSettings();
		store.matRipple = true;
		store.ambientDust = true;
		expect(store.matRippleActive).toBe(true);
		expect(store.ambientDustActive).toBe(true);
	});

	it("both active getters are false under reduced motion while saved values stay true", () => {
		const store = new RenderSettings();
		store.matRipple = true;
		store.ambientDust = true;

		storeWebglCapability.reducedMotion = true;

		expect(store.matRippleActive).toBe(false);
		expect(store.ambientDustActive).toBe(false);
		expect(store.matRipple).toBe(true);
		expect(store.ambientDust).toBe(true);
	});

	it("matRippleActive is false when animations are disabled", () => {
		const store = new RenderSettings();
		store.matRipple = true;
		storeAnimation.enabled = false;

		expect(store.matRippleActive).toBe(false);
		expect(store.matRipple).toBe(true);
	});

	it("ambientDustActive is false when animations are disabled", () => {
		const store = new RenderSettings();
		store.ambientDust = true;
		storeAnimation.enabled = false;

		expect(store.ambientDustActive).toBe(false);
		expect(store.ambientDust).toBe(true);
	});
});

describe("RenderSettings particlesActive gates", () => {
	const originalHardwareAccelerated = storeWebglCapability.hardwareAccelerated;
	const originalReducedMotion = storeWebglCapability.reducedMotion;
	const originalAnimationEnabled = storeAnimation.enabled;
	const originalQuality = storePresentation.quality;

	beforeEach(() => {
		localStorage.clear();
		storeWebglCapability.hardwareAccelerated = true;
		storeWebglCapability.reducedMotion = false;
		storeAnimation.enabled = true;
		storePresentation.quality = "high";
	});

	afterEach(() => {
		storeWebglCapability.hardwareAccelerated = originalHardwareAccelerated;
		storeWebglCapability.reducedMotion = originalReducedMotion;
		storeAnimation.enabled = originalAnimationEnabled;
		storePresentation.quality = originalQuality;
	});

	it("is true when the toggle is on and no gate is engaged", () => {
		const store = new RenderSettings();
		expect(store.particles).toBe(true);
		expect(store.particlesActive).toBe(true);
	});

	it("is false when the toggle is off but stays false after re-enabling is persisted", () => {
		const store = new RenderSettings();
		store.particles = false;
		expect(store.particlesActive).toBe(false);

		store.particles = true;
		expect(store.particlesActive).toBe(true);
	});

	it("is false under reduced motion while the saved toggle stays true", () => {
		const store = new RenderSettings();
		storeWebglCapability.reducedMotion = true;

		expect(store.particlesActive).toBe(false);
		expect(store.particles).toBe(true);
	});

	it("is false when animations are disabled while the saved toggle stays true", () => {
		const store = new RenderSettings();
		storeAnimation.enabled = false;

		expect(store.particlesActive).toBe(false);
		expect(store.particles).toBe(true);
	});

	it("is false on the low quality tier while the saved toggle stays true", () => {
		const store = new RenderSettings();
		storePresentation.quality = "low";
		expect(storePresentation.tier).toBe("low");

		expect(store.particlesActive).toBe(false);
		expect(store.particles).toBe(true);
	});

	it("is true on the medium quality tier", () => {
		const store = new RenderSettings();
		storePresentation.quality = "medium";
		expect(storePresentation.tier).toBe("medium");

		expect(store.particlesActive).toBe(true);
	});

	it("is false on the low tier even when reduced motion and animation gates are clear", () => {
		const store = new RenderSettings();
		storePresentation.quality = "low";
		storeWebglCapability.reducedMotion = false;
		storeAnimation.enabled = true;

		expect(store.particlesActive).toBe(false);
	});
});

describe("RenderSettings cameraImpulsesActive gates", () => {
	const originalHardwareAccelerated = storeWebglCapability.hardwareAccelerated;
	const originalReducedMotion = storeWebglCapability.reducedMotion;
	const originalAnimationEnabled = storeAnimation.enabled;
	const originalQuality = storePresentation.quality;

	beforeEach(() => {
		localStorage.clear();
		storeWebglCapability.hardwareAccelerated = true;
		storeWebglCapability.reducedMotion = false;
		storeAnimation.enabled = true;
		storePresentation.quality = "high";
	});

	afterEach(() => {
		storeWebglCapability.hardwareAccelerated = originalHardwareAccelerated;
		storeWebglCapability.reducedMotion = originalReducedMotion;
		storeAnimation.enabled = originalAnimationEnabled;
		storePresentation.quality = originalQuality;
	});

	it("is true when the toggle is on and no gate is engaged", () => {
		const store = new RenderSettings();
		expect(store.cameraImpulses).toBe(true);
		expect(store.cameraImpulsesActive).toBe(true);
	});

	it("is false when the toggle is off and true again once it is switched back on", () => {
		const store = new RenderSettings();
		store.cameraImpulses = false;
		expect(store.cameraImpulsesActive).toBe(false);

		store.cameraImpulses = true;
		expect(store.cameraImpulsesActive).toBe(true);
	});

	it("is false under reduced motion while the saved toggle stays true", () => {
		const store = new RenderSettings();
		storeWebglCapability.reducedMotion = true;

		expect(store.cameraImpulsesActive).toBe(false);
		expect(store.cameraImpulses).toBe(true);
	});

	it("is false when animations are disabled while the saved toggle stays true", () => {
		const store = new RenderSettings();
		storeAnimation.enabled = false;

		expect(store.cameraImpulsesActive).toBe(false);
		expect(store.cameraImpulses).toBe(true);
	});

	it("is false on the low quality tier while the saved toggle stays true", () => {
		const store = new RenderSettings();
		storePresentation.quality = "low";
		expect(storePresentation.tier).toBe("low");

		expect(store.cameraImpulsesActive).toBe(false);
		expect(store.cameraImpulses).toBe(true);
	});

	it("is true on the medium quality tier", () => {
		const store = new RenderSettings();
		storePresentation.quality = "medium";
		expect(storePresentation.tier).toBe("medium");

		expect(store.cameraImpulsesActive).toBe(true);
	});

	it("is false on the low tier even when reduced motion and animation gates are clear", () => {
		const store = new RenderSettings();
		storePresentation.quality = "low";
		storeWebglCapability.reducedMotion = false;
		storeAnimation.enabled = true;

		expect(store.cameraImpulsesActive).toBe(false);
	});
});

describe("RenderSettings screenEffectsActive gates", () => {
	const originalHardwareAccelerated = storeWebglCapability.hardwareAccelerated;
	const originalReducedMotion = storeWebglCapability.reducedMotion;
	const originalAnimationEnabled = storeAnimation.enabled;
	const originalQuality = storePresentation.quality;

	beforeEach(() => {
		localStorage.clear();
		storeWebglCapability.hardwareAccelerated = true;
		storeWebglCapability.reducedMotion = false;
		storeAnimation.enabled = true;
		storePresentation.quality = "high";
	});

	afterEach(() => {
		storeWebglCapability.hardwareAccelerated = originalHardwareAccelerated;
		storeWebglCapability.reducedMotion = originalReducedMotion;
		storeAnimation.enabled = originalAnimationEnabled;
		storePresentation.quality = originalQuality;
	});

	it("is true when the toggle is on and no gate is engaged", () => {
		const store = new RenderSettings();
		expect(store.screenEffects).toBe(true);
		expect(store.screenEffectsActive).toBe(true);
	});

	it("is false when the toggle is off and true again once it is switched back on", () => {
		const store = new RenderSettings();
		store.screenEffects = false;
		expect(store.screenEffectsActive).toBe(false);

		store.screenEffects = true;
		expect(store.screenEffectsActive).toBe(true);
	});

	it("is false under reduced motion while the saved toggle stays true", () => {
		const store = new RenderSettings();
		storeWebglCapability.reducedMotion = true;

		expect(store.screenEffectsActive).toBe(false);
		expect(store.screenEffects).toBe(true);
	});

	it("is false when animations are disabled while the saved toggle stays true", () => {
		const store = new RenderSettings();
		storeAnimation.enabled = false;

		expect(store.screenEffectsActive).toBe(false);
		expect(store.screenEffects).toBe(true);
	});

	it("is false on the low quality tier while the saved toggle stays true", () => {
		const store = new RenderSettings();
		storePresentation.quality = "low";
		expect(storePresentation.tier).toBe("low");

		expect(store.screenEffectsActive).toBe(false);
		expect(store.screenEffects).toBe(true);
	});

	it("is true on the medium quality tier", () => {
		const store = new RenderSettings();
		storePresentation.quality = "medium";
		expect(storePresentation.tier).toBe("medium");

		expect(store.screenEffectsActive).toBe(true);
	});
});
