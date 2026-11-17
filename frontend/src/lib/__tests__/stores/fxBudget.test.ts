import { describe, it, expect, vi, afterEach } from "vitest";
import {
	clampEnvInt,
	readEnvInt,
	storeFxBudget,
	DEFAULT_FX_BUDGET,
	MIN_FX_BUDGET
} from "$stores/fxBudget.svelte";
import { EntityRuntime } from "$components/game/entity/entityRuntime.svelte";
import { AfflictionManager } from "$components/game/affliction/afflictionManager";
import { kindTarget } from "$components/game/affliction/compose";

describe("fxBudget env parsing (clamp + floor)", () => {
	afterEach(() => vi.unstubAllEnvs());

	it("falls back on blank / non-finite values", () => {
		expect(clampEnvInt(undefined, 64)).toBe(64);
		expect(clampEnvInt(null, 64)).toBe(64);
		expect(clampEnvInt("", 64)).toBe(64);
		expect(clampEnvInt("not-a-number", 64)).toBe(64);
		expect(clampEnvInt(Number.NaN, 64)).toBe(64);
		expect(clampEnvInt(Number.POSITIVE_INFINITY, 64)).toBe(64);
	});

	it("clamps non-positive overrides up to the positive floor", () => {
		expect(clampEnvInt("0", 64)).toBe(MIN_FX_BUDGET);
		expect(clampEnvInt(0, 64)).toBe(MIN_FX_BUDGET);
		expect(clampEnvInt("-5", 64)).toBe(MIN_FX_BUDGET);
	});

	it("floors a fractional override to an integer", () => {
		expect(clampEnvInt("3.9", 64)).toBe(3);
		expect(clampEnvInt(7.8, 8)).toBe(7);
	});

	it("keeps a valid positive integer as-is", () => {
		expect(clampEnvInt("12", 64)).toBe(12);
		expect(clampEnvInt(64, 8)).toBe(64);
	});

	it("readEnvInt reads a VITE_-prefixed override and clamps it", () => {
		vi.stubEnv("VITE_UNI_FX_MAX_ENTITIES", "0");
		expect(readEnvInt("UNI_FX_MAX_ENTITIES", 64)).toBe(MIN_FX_BUDGET);

		vi.stubEnv("VITE_UNI_FX_MAX_ENTITIES", "7.8");
		expect(readEnvInt("UNI_FX_MAX_ENTITIES", 64)).toBe(7);

		vi.stubEnv("VITE_UNI_FX_MAX_ENTITIES", "");
		expect(readEnvInt("UNI_FX_MAX_ENTITIES", 64)).toBe(64);
	});
});

describe("fxBudget particle caps", () => {
	afterEach(() => {
		vi.unstubAllEnvs();
		storeFxBudget.maxParticles = DEFAULT_FX_BUDGET.maxParticles;
		storeFxBudget.maxParticleSystems = DEFAULT_FX_BUDGET.maxParticleSystems;
	});

	it("documents the particle cap baselines", () => {
		expect(DEFAULT_FX_BUDGET.maxParticles).toBe(2000);
		expect(DEFAULT_FX_BUDGET.maxParticleSystems).toBe(8);
	});

	it("exposes particle caps on the store, floored at one", () => {
		expect(storeFxBudget.maxParticles).toBeGreaterThanOrEqual(MIN_FX_BUDGET);
		expect(storeFxBudget.maxParticleSystems).toBeGreaterThanOrEqual(MIN_FX_BUDGET);
		expect(Number.isInteger(storeFxBudget.maxParticles)).toBe(true);
		expect(Number.isInteger(storeFxBudget.maxParticleSystems)).toBe(true);
	});

	it("reads a VITE_-prefixed particle override and clamps it", () => {
		vi.stubEnv("VITE_UNI_FX_MAX_PARTICLES", "0");
		expect(readEnvInt("UNI_FX_MAX_PARTICLES", DEFAULT_FX_BUDGET.maxParticles)).toBe(MIN_FX_BUDGET);

		vi.stubEnv("VITE_UNI_FX_MAX_PARTICLES", "-12");
		expect(readEnvInt("UNI_FX_MAX_PARTICLES", DEFAULT_FX_BUDGET.maxParticles)).toBe(MIN_FX_BUDGET);

		vi.stubEnv("VITE_UNI_FX_MAX_PARTICLES", "512.9");
		expect(readEnvInt("UNI_FX_MAX_PARTICLES", DEFAULT_FX_BUDGET.maxParticles)).toBe(512);

		vi.stubEnv("VITE_UNI_FX_MAX_PARTICLES", "");
		expect(readEnvInt("UNI_FX_MAX_PARTICLES", DEFAULT_FX_BUDGET.maxParticles)).toBe(2000);
	});

	it("reads a VITE_-prefixed particle-systems override and clamps it", () => {
		vi.stubEnv("VITE_UNI_FX_MAX_PARTICLE_SYSTEMS", "0");
		expect(readEnvInt("UNI_FX_MAX_PARTICLE_SYSTEMS", DEFAULT_FX_BUDGET.maxParticleSystems)).toBe(
			MIN_FX_BUDGET
		);

		vi.stubEnv("VITE_UNI_FX_MAX_PARTICLE_SYSTEMS", "4");
		expect(readEnvInt("UNI_FX_MAX_PARTICLE_SYSTEMS", DEFAULT_FX_BUDGET.maxParticleSystems)).toBe(4);

		vi.stubEnv("VITE_UNI_FX_MAX_PARTICLE_SYSTEMS", "not-a-number");
		expect(readEnvInt("UNI_FX_MAX_PARTICLE_SYSTEMS", DEFAULT_FX_BUDGET.maxParticleSystems)).toBe(8);
	});

	it("a lowered particle budget is honoured by consumers reading the store", () => {
		storeFxBudget.maxParticles = 1;
		storeFxBudget.maxParticleSystems = 1;
		expect(storeFxBudget.maxParticles).toBe(MIN_FX_BUDGET);
		expect(storeFxBudget.maxParticleSystems).toBe(MIN_FX_BUDGET);
	});
});

describe("fxBudget camera impulse cap", () => {
	afterEach(() => {
		vi.unstubAllEnvs();
		storeFxBudget.maxCameraImpulses = DEFAULT_FX_BUDGET.maxCameraImpulses;
	});

	it("documents the camera impulse cap baseline", () => {
		expect(DEFAULT_FX_BUDGET.maxCameraImpulses).toBe(4);
	});

	it("exposes the camera impulse cap on the store, floored at one", () => {
		expect(storeFxBudget.maxCameraImpulses).toBeGreaterThanOrEqual(MIN_FX_BUDGET);
		expect(Number.isInteger(storeFxBudget.maxCameraImpulses)).toBe(true);
	});

	it("reads a VITE_-prefixed camera impulse override and clamps it", () => {
		vi.stubEnv("VITE_UNI_FX_MAX_CAMERA_IMPULSES", "0");
		expect(readEnvInt("UNI_FX_MAX_CAMERA_IMPULSES", DEFAULT_FX_BUDGET.maxCameraImpulses)).toBe(
			MIN_FX_BUDGET
		);

		vi.stubEnv("VITE_UNI_FX_MAX_CAMERA_IMPULSES", "-12");
		expect(readEnvInt("UNI_FX_MAX_CAMERA_IMPULSES", DEFAULT_FX_BUDGET.maxCameraImpulses)).toBe(
			MIN_FX_BUDGET
		);

		vi.stubEnv("VITE_UNI_FX_MAX_CAMERA_IMPULSES", "6.9");
		expect(readEnvInt("UNI_FX_MAX_CAMERA_IMPULSES", DEFAULT_FX_BUDGET.maxCameraImpulses)).toBe(6);

		vi.stubEnv("VITE_UNI_FX_MAX_CAMERA_IMPULSES", "");
		expect(readEnvInt("UNI_FX_MAX_CAMERA_IMPULSES", DEFAULT_FX_BUDGET.maxCameraImpulses)).toBe(4);
	});

	it("falls back to the baseline when the camera impulse override is malformed", () => {
		vi.stubEnv("VITE_UNI_FX_MAX_CAMERA_IMPULSES", "not-a-number");
		expect(readEnvInt("UNI_FX_MAX_CAMERA_IMPULSES", DEFAULT_FX_BUDGET.maxCameraImpulses)).toBe(4);
	});

	it("a lowered camera impulse budget is honoured by consumers reading the store", () => {
		storeFxBudget.maxCameraImpulses = 1;
		expect(storeFxBudget.maxCameraImpulses).toBe(MIN_FX_BUDGET);
	});
});

describe("fxBudget model cache cap", () => {
	afterEach(() => {
		vi.unstubAllEnvs();
		storeFxBudget.maxModels = DEFAULT_FX_BUDGET.maxModels;
	});

	it("documents the model cap baseline", () => {
		expect(DEFAULT_FX_BUDGET.maxModels).toBe(32);
	});

	it("exposes the model cap on the store, floored at one", () => {
		expect(storeFxBudget.maxModels).toBeGreaterThanOrEqual(MIN_FX_BUDGET);
		expect(Number.isInteger(storeFxBudget.maxModels)).toBe(true);
	});

	it("reads a VITE_-prefixed model override and clamps it", () => {
		vi.stubEnv("VITE_UNI_FX_MAX_MODELS", "0");
		expect(readEnvInt("UNI_FX_MAX_MODELS", DEFAULT_FX_BUDGET.maxModels)).toBe(MIN_FX_BUDGET);

		vi.stubEnv("VITE_UNI_FX_MAX_MODELS", "-12");
		expect(readEnvInt("UNI_FX_MAX_MODELS", DEFAULT_FX_BUDGET.maxModels)).toBe(MIN_FX_BUDGET);

		vi.stubEnv("VITE_UNI_FX_MAX_MODELS", "12.9");
		expect(readEnvInt("UNI_FX_MAX_MODELS", DEFAULT_FX_BUDGET.maxModels)).toBe(12);

		vi.stubEnv("VITE_UNI_FX_MAX_MODELS", "");
		expect(readEnvInt("UNI_FX_MAX_MODELS", DEFAULT_FX_BUDGET.maxModels)).toBe(32);
	});
});

describe("fxBudget shader cache cap", () => {
	afterEach(() => {
		vi.unstubAllEnvs();
		storeFxBudget.maxShaders = DEFAULT_FX_BUDGET.maxShaders;
	});

	it("documents the shader cap baseline", () => {
		expect(DEFAULT_FX_BUDGET.maxShaders).toBe(16);
	});

	it("exposes the shader cap on the store, floored at one", () => {
		expect(storeFxBudget.maxShaders).toBeGreaterThanOrEqual(MIN_FX_BUDGET);
		expect(Number.isInteger(storeFxBudget.maxShaders)).toBe(true);
	});

	it("reads a VITE_-prefixed shader override and clamps it", () => {
		vi.stubEnv("VITE_UNI_FX_MAX_SHADERS", "0");
		expect(readEnvInt("UNI_FX_MAX_SHADERS", DEFAULT_FX_BUDGET.maxShaders)).toBe(MIN_FX_BUDGET);

		vi.stubEnv("VITE_UNI_FX_MAX_SHADERS", "-4");
		expect(readEnvInt("UNI_FX_MAX_SHADERS", DEFAULT_FX_BUDGET.maxShaders)).toBe(MIN_FX_BUDGET);

		vi.stubEnv("VITE_UNI_FX_MAX_SHADERS", "12.9");
		expect(readEnvInt("UNI_FX_MAX_SHADERS", DEFAULT_FX_BUDGET.maxShaders)).toBe(12);

		vi.stubEnv("VITE_UNI_FX_MAX_SHADERS", "");
		expect(readEnvInt("UNI_FX_MAX_SHADERS", DEFAULT_FX_BUDGET.maxShaders)).toBe(16);
	});
});

describe("fxBudget consumers honour injected budget values", () => {
	afterEach(() => {
		storeFxBudget.maxEntities = DEFAULT_FX_BUDGET.maxEntities;
		storeFxBudget.maxAfflictions = DEFAULT_FX_BUDGET.maxAfflictions;
		storeFxBudget.screenStackMax = DEFAULT_FX_BUDGET.screenStackMax;
	});

	it("an EntityRuntime built from storeFxBudget.maxEntities enforces the lowered cap", () => {
		const warn = vi.spyOn(console, "warn").mockImplementation(() => {});
		storeFxBudget.maxEntities = 1;
		const runtime = new EntityRuntime({ maxEntities: storeFxBudget.maxEntities });
		runtime.define("dice", { components: { "lifetime.untilDespawn": {} } });

		expect(runtime.spawn("dice")).toBeGreaterThan(0);
		expect(runtime.spawn("dice")).toBe(0);
		expect(runtime.liveCount).toBe(1);
		warn.mockRestore();
	});

	it("an AfflictionManager built from storeFxBudget caps drops the lowest additive", () => {
		storeFxBudget.maxAfflictions = 1;
		storeFxBudget.screenStackMax = 1;
		const manager = new AfflictionManager({
			caps: {
				maxAfflictions: storeFxBudget.maxAfflictions,
				screenStackMax: storeFxBudget.screenStackMax
			}
		});

		manager.activate({
			presentationId: "lo",
			target: "card:c1",
			priority: 1,
			activationSeq: 0,
			modifiers: [{ kind: "particles.emitter", n: 1 }]
		});
		manager.activate({
			presentationId: "hi",
			target: "card:c1",
			priority: 2,
			activationSeq: 0,
			modifiers: [{ kind: "particles.emitter", n: 2 }]
		});

		const resolved = manager.resolve(kindTarget("particles.emitter", "card:c1")) as { n: number }[];
		expect(resolved).toHaveLength(1);
		expect(resolved[0].n).toBe(2);
	});
});
