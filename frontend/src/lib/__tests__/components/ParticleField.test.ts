// ParticleField's Threlte surface is mocked (no GL context), so the tests
// drive the captured `useTask` callback directly and inspect the real
// BufferGeometry/ShaderMaterial the component hands to its instanced mesh.
// They pin the pool -> attribute upload path, the fixed instance capacity from
// the FX budget, the final retirement frame's invalidate, and the
// storeParticles sink lifecycle (no field mounted => spawn is a no-op).

import { describe, it, expect, vi, beforeEach, afterEach } from "vitest";
import MockTintMaterial from "./MockTintMaterial.svelte";
import { meshInstances, resetMockState } from "./drawPileMockState";

const { invalidateSpy } = vi.hoisted(() => ({ invalidateSpy: vi.fn() }));

vi.mock("@threlte/core", () => ({
	T: new Proxy({}, { get: () => MockTintMaterial }),
	useTask: vi.fn(),
	useThrelte: () => ({ invalidate: invalidateSpy })
}));

import { render, cleanup } from "@testing-library/svelte";
import { useTask } from "@threlte/core";
import * as THREE from "three";
import ParticleField from "$components/game/three/particles/ParticleField.svelte";
import { storeParticles } from "$components/game/three/particles/particles.svelte";
import {
	buildParticleFragmentShader,
	buildParticleVertexShader
} from "$components/game/three/particles/particleShader";
import {
	PARTICLE_EMITTER_DEFAULTS,
	type ParticleEmitter
} from "$components/game/three/particles/particleEmitter";
import { storeFxBudget } from "$stores/fxBudget.svelte";

let previousMaxParticles = 0;
let previousMaxSystems = 0;

function emitter(overrides: Partial<ParticleEmitter> = {}): ParticleEmitter {
	return { ...PARTICLE_EMITTER_DEFAULTS, ...overrides };
}

async function flush(): Promise<void> {
	await new Promise((resolve) => setTimeout(resolve, 10));
}

function meshArgs(): unknown[] {
	const mesh = meshInstances.find((entry) => Array.isArray(entry.args));
	return mesh?.args as unknown[];
}

function fieldGeometry(): THREE.BufferGeometry {
	return meshArgs()[0] as THREE.BufferGeometry;
}

function fieldMaterial(): THREE.ShaderMaterial {
	return meshArgs()[1] as THREE.ShaderMaterial;
}

function instanceArray(name: string): Float32Array {
	return fieldGeometry().getAttribute(name).array as Float32Array;
}

function liveSizes(): number[] {
	return Array.from(instanceArray("aSize")).filter((size) => size > 0);
}

function latestTask(): (delta: number) => void {
	const calls = vi.mocked(useTask).mock.calls;
	return calls[calls.length - 1][0] as unknown as (delta: number) => void;
}

beforeEach(() => {
	resetMockState();
	vi.mocked(useTask).mockClear();
	invalidateSpy.mockClear();
	previousMaxParticles = storeFxBudget.maxParticles;
	previousMaxSystems = storeFxBudget.maxParticleSystems;
});

afterEach(() => {
	cleanup();
	storeParticles.clear();
	storeFxBudget.maxParticles = previousMaxParticles;
	storeFxBudget.maxParticleSystems = previousMaxSystems;
	vi.restoreAllMocks();
});

describe("ParticleField", () => {
	it("builds one instanced quad pool sized by storeFxBudget.maxParticles", async () => {
		storeFxBudget.maxParticles = 4;

		render(ParticleField);
		await flush();

		expect(storeParticles.sinkCount).toBe(1);
		expect(meshArgs()[2]).toBe(4);
		expect(fieldMaterial()).toBeInstanceOf(THREE.ShaderMaterial);
		expect(fieldMaterial().transparent).toBe(true);
		expect(fieldMaterial().depthWrite).toBe(false);
		expect(fieldMaterial().toneMapped).toBe(false);
		// Premultiplied: one draw mixes covering and additive particles.
		expect(fieldMaterial().blending).toBe(THREE.CustomBlending);
		expect(fieldMaterial().blendSrc).toBe(THREE.OneFactor);
		expect(fieldMaterial().blendDst).toBe(THREE.OneMinusSrcAlphaFactor);
	});

	it("uploads a spawned burst and respects the pool capacity", async () => {
		storeFxBudget.maxParticles = 4;
		render(ParticleField);
		await flush();

		storeParticles.spawn(
			emitter({ count: 10, speed: 0, gravity: 0, lifetime: 1, color: "#00ff00", size: 0.5 }),
			[1, 2, 3]
		);
		latestTask()(0.016);

		expect(liveSizes()).toHaveLength(4);
		const positions = instanceArray("aPosition");
		expect([positions[0], positions[1], positions[2]]).toEqual([1, 2, 3]);
		const colors = instanceArray("aColor");
		expect(colors[0]).toBeCloseTo(0, 6);
		expect(colors[1]).toBeCloseTo(1, 6);
		expect(colors[2]).toBeCloseTo(0, 6);
		expect(invalidateSpy).toHaveBeenCalled();
	});

	it("blends colour and size over life and uploads the style", async () => {
		storeFxBudget.maxParticles = 1;
		render(ParticleField);
		await flush();

		storeParticles.spawn(
			emitter({
				count: 1,
				speed: 0,
				gravity: 0,
				lifetime: 1,
				color: "#ffffff",
				colorEnd: "#000000",
				size: 0.2,
				grow: 3,
				shape: "ring",
				additive: true
			}),
			[0, 0, 0]
		);
		latestTask()(0.05);
		latestTask()(0.05);
		latestTask()(0.05);
		latestTask()(0.05);
		latestTask()(0.05);
		latestTask()(0.05);
		latestTask()(0.05);
		latestTask()(0.05);
		latestTask()(0.05);
		latestTask()(0.05);

		const progress = instanceArray("aProgress")[0];
		expect(progress).toBeCloseTo(0.5, 5);
		expect(instanceArray("aColor")[0]).toBeCloseTo(0.5, 5);
		expect(instanceArray("aSize")[0]).toBeCloseTo(0.2 * 2, 5);
		const style = instanceArray("aStyle");
		expect([style[0], style[1]]).toEqual([3, 1]);
	});

	it("invalidates the frame that retires the last particle, then idles", async () => {
		storeFxBudget.maxParticles = 8;
		render(ParticleField);
		await flush();

		storeParticles.spawn(emitter({ count: 4, lifetime: 0.05 }), [0, 0, 0]);
		const step = latestTask();

		step(0.016);
		expect(liveSizes()).toHaveLength(4);

		invalidateSpy.mockClear();
		step(0.1);
		expect(liveSizes()).toHaveLength(0);
		expect(invalidateSpy).toHaveBeenCalledTimes(1);

		// Pool already empty: no further work and no extra invalidate.
		invalidateSpy.mockClear();
		step(0.016);
		expect(invalidateSpy).not.toHaveBeenCalled();
	});

	it("clears every instance immediately through the controller", async () => {
		storeFxBudget.maxParticles = 8;
		render(ParticleField);
		await flush();

		storeParticles.spawn(emitter({ count: 4 }), [0, 0, 0]);
		latestTask()(0.016);
		expect(liveSizes()).toHaveLength(4);

		storeParticles.clear();

		expect(liveSizes()).toHaveLength(0);
		expect(invalidateSpy).toHaveBeenCalled();
	});

	it("is a no-op while no field is mounted, and unregisters on destroy", async () => {
		expect(storeParticles.sinkCount).toBe(0);
		expect(() => storeParticles.spawn(emitter(), [0, 0, 0])).not.toThrow();
		expect(() => storeParticles.clear()).not.toThrow();

		render(ParticleField);
		await flush();
		expect(storeParticles.sinkCount).toBe(1);

		cleanup();
		expect(storeParticles.sinkCount).toBe(0);
		expect(() => storeParticles.spawn(emitter(), [0, 0, 0])).not.toThrow();
	});

	it("stops registering sinks beyond storeFxBudget.maxParticleSystems", () => {
		storeFxBudget.maxParticleSystems = 1;
		const first = { spawn: vi.fn(), clear: vi.fn() };
		const second = { spawn: vi.fn(), clear: vi.fn() };

		const unregisterFirst = storeParticles.register(first);
		storeParticles.register(second);

		expect(storeParticles.sinkCount).toBe(1);
		storeParticles.spawn(emitter(), [0, 0, 0]);
		expect(first.spawn).toHaveBeenCalledTimes(1);
		expect(second.spawn).not.toHaveBeenCalled();

		unregisterFirst();
		expect(storeParticles.sinkCount).toBe(0);
	});
});

describe("particle shader sources", () => {
	const BARE_INT_FLOAT_CONST = /const\s+float\s+\w+\s*=\s*-?\d+\s*;/;
	const UNRESOLVED_TOKEN = /__[A-Z0-9_]+__/;

	it("declares the per-instance attributes the field writes", () => {
		const vertex = buildParticleVertexShader();
		expect(vertex).toContain("attribute vec3 aPosition;");
		expect(vertex).toContain("attribute vec3 aColor;");
		expect(vertex).toContain("attribute float aSize;");
		expect(vertex).toContain("attribute float aProgress;");
		expect(vertex).toContain("attribute vec3 aVelocity;");
		expect(vertex).toContain("attribute vec2 aStyle;");
		expect(vertex).toContain("cameraRight");
		expect(vertex).toContain("cameraUp");
		// World-space placement must survive the field being mounted under a
		// transform: the instance position goes through modelMatrix.
		expect(vertex).toContain("modelMatrix * vec4(aPosition, 1.0)");
	});

	it("writes premultiplied colour with zero alpha for additive particles", () => {
		const fragment = buildParticleFragmentShader();
		expect(fragment).toContain("gl_FragColor = vec4(color * alpha, alpha * (1.0 - additive));");
	});

	it("resolves every build-time token and avoids bare-int float consts", () => {
		for (const source of [buildParticleVertexShader(), buildParticleFragmentShader()]) {
			expect(UNRESOLVED_TOKEN.test(source)).toBe(false);
			expect(BARE_INT_FLOAT_CONST.test(source)).toBe(false);
		}
	});

	it("declares each precision exactly once", () => {
		const vertex = buildParticleVertexShader();
		const fragment = buildParticleFragmentShader();
		expect(vertex.match(/precision\s+\w+\s+float;/g)).toHaveLength(1);
		expect(fragment.match(/precision\s+\w+\s+float;/g)).toHaveLength(1);
	});
});
