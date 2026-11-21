import { describe, expect, it, beforeEach } from "vitest";
import {
	assembleFragmentShader,
	clearShaderFailures,
	markShaderFailed,
	parseShaderParams,
	shaderFailed,
	SHADER_VERTEX
} from "$components/game/fx/modShader";

const BODY = "vec4 modFragment(vec2 uv, vec4 face) { return face; }";

describe("parseShaderParams", () => {
	it("rejects a non-array", () => {
		expect(parseShaderParams(undefined)).toEqual([]);
		expect(parseShaderParams({ 0: [1, 2] })).toEqual([]);
		expect(parseShaderParams("nope")).toEqual([]);
	});

	it("keeps at most eight rows of four numbers", () => {
		const rows = Array.from({ length: 10 }, () => [1, 2, 3, 4, 5]);
		expect(parseShaderParams(rows)).toHaveLength(8);
		for (const row of parseShaderParams(rows)) expect(row).toEqual([1, 2, 3, 4]);
	});

	it("drops non-array rows and zeros bad components", () => {
		expect(parseShaderParams([[1, Number.NaN, "x", 4], "bad", [5]])).toEqual([[1, 0, 0, 4], [5]]);
	});
});

describe("assembleFragmentShader", () => {
	it("declares the mod block exactly once", () => {
		const source = assembleFragmentShader(BODY);
		expect(source.match(/uniform vec4 uParams\[8\];/g)).toHaveLength(1);
	});

	it("puts the mod body before the engine main", () => {
		const source = assembleFragmentShader(BODY);
		expect(source.indexOf(BODY)).toBeGreaterThan(source.indexOf("vec4 sampleFace()"));
		expect(source.indexOf(BODY)).toBeLessThan(source.indexOf("void main()"));
	});

	it("declares the face varyings once", () => {
		const source = assembleFragmentShader(BODY);
		expect(source.match(/varying vec2 vUv;/g)).toHaveLength(1);
		expect(source).toContain("uniform sampler2D uFace;");
		expect(source).toContain("uniform float uTurned;");
		expect(source).toContain("uniform vec4 uCardTint;");
	});

	it("applies the card tint and opacity before the alpha test", () => {
		const source = assembleFragmentShader(BODY);
		expect(source).toContain("diffuseColor *= uCardTint;");
		expect(source.indexOf("diffuseColor *= uCardTint;")).toBeLessThan(
			source.indexOf("if (diffuseColor.a < 0.5)")
		);
	});

	it("keeps the shared vertex stage a plain quad", () => {
		expect(SHADER_VERTEX).toContain("vUv = uv;");
		expect(SHADER_VERTEX).toContain("gl_Position = projectionMatrix");
	});
});

describe("shader failure registry", () => {
	beforeEach(() => clearShaderFailures());

	it("remembers a failed hash", () => {
		expect(shaderFailed("abc")).toBe(false);
		markShaderFailed("abc");
		expect(shaderFailed("abc")).toBe(true);
	});

	it("clears every failure", () => {
		markShaderFailed("abc");
		clearShaderFailures();
		expect(shaderFailed("abc")).toBe(false);
	});
});
