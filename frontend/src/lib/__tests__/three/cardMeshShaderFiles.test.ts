import { describe, it, expect } from "vitest";
import type { WebGLProgramParametersWithUniforms } from "three";
import { patchCardShader } from "$components/game/three/CardMesh3D.svelte";
import { CARD_ART_PX } from "$components/game/three/cardFaceAtlas";
import { CARD_HEIGHT, CARD_WIDTH } from "$components/game/three/units";

function patchStub() {
	const stub = {
		uniforms: {},
		vertexShader: "before\n#include <uv_vertex>\nafter",
		fragmentShader: "before#include <map_pars_fragment>mid#include <map_fragment>after"
	} as unknown as WebGLProgramParametersWithUniforms;

	patchCardShader(stub);
	return { stub };
}

describe("CardMesh3D patchCardShader", () => {
	it("feeds the per-card rects and glint from vertex attributes", () => {
		const { stub } = patchStub();
		const vertex = stub.vertexShader;

		expect(vertex).toContain("attribute vec4 aUvRectFront;");
		expect(vertex).toContain("attribute vec4 aUvRectBack;");
		expect(vertex).toContain("attribute vec2 aGlint;");
		expect(vertex).toContain("varying vec4 vUvRectFront;");
		expect(vertex).toContain("varying vec4 vUvRectBack;");
		expect(vertex).toContain("varying vec2 vGlint;");
		expect(vertex.indexOf("vUvRectFront = aUvRectFront;")).toBeGreaterThan(
			vertex.indexOf("#include <uv_vertex>")
		);
		expect(vertex.indexOf("vGlint = aGlint;")).toBeGreaterThan(
			vertex.indexOf("#include <uv_vertex>")
		);
	});

	it("keeps the glint aspect and pixels as constants of the shared material", () => {
		const { stub } = patchStub();
		const uniforms = stub.uniforms as Record<string, { value: unknown }>;

		expect(uniforms.uGlintAspect.value).toBeCloseTo(CARD_WIDTH / CARD_HEIGHT);
		expect(uniforms.uGlintPixels.value).toEqual([CARD_ART_PX.width, CARD_ART_PX.height]);
		expect(uniforms.uUvRectFront).toBeUndefined();
		expect(uniforms.uGlintPhase).toBeUndefined();
		expect(uniforms.uGlintStrength.value).toBe(0.85);
	});

	it("halves the glint strength on the light scene", () => {
		const stub = {
			uniforms: {},
			vertexShader: "before\n#include <uv_vertex>\nafter",
			fragmentShader: "before#include <map_pars_fragment>mid#include <map_fragment>after"
		} as unknown as WebGLProgramParametersWithUniforms;
		patchCardShader(stub, "light");
		const uniforms = stub.uniforms as Record<string, { value: unknown }>;
		expect(uniforms.uGlintStrength.value).toBe(0.45);
	});

	it("declares the varyings in the fragment shader instead of per-card uniforms", () => {
		const { stub } = patchStub();
		const fragment = stub.fragmentShader;

		expect(fragment).toContain("varying vec4 vUvRectFront;");
		expect(fragment).toContain("varying vec4 vUvRectBack;");
		expect(fragment).toContain("varying vec2 vGlint;");
		expect(fragment).not.toContain("uniform vec4 uUvRectFront;");
		expect(fragment).toContain("uniform float uGlintStrength;");
		expect(fragment).not.toContain("uniform float uGlintPhase;");
		expect(fragment).toContain("uniform float uGlintAspect;");
	});

	it("declares the glint helper after the map uniforms and calls it from the map fragment", () => {
		const { stub } = patchStub();
		const shader = stub.fragmentShader;

		expect(shader.indexOf("glintContribution(vec4 rect")).toBeGreaterThan(
			shader.indexOf("#include <map_pars_fragment>")
		);
		expect(shader).toContain("diffuseColor.rgb += glintContribution(rect, baseUv) * vGlint.x");
		expect(shader).toContain("clamp(vGlint.y / GLINT_SWEEP_PORTION, 0.0, 1.0)");
		expect(shader).not.toContain("#include <map_fragment>");
	});

	it("selects the front or back rect varying under gl_FrontFacing", () => {
		const { stub } = patchStub();
		expect(stub.fragmentShader).toContain(
			"vec4 rect = gl_FrontFacing ? vUvRectFront : vUvRectBack;"
		);
	});
});
