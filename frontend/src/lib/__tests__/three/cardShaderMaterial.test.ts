import { afterEach, describe, expect, it } from "vitest";
import { DoubleSide, Texture, Vector4 } from "three";
import {
	CARD_SHADER_PROGRAM_PREFIX,
	createCardShaderMaterial,
	updateCardShaderFrame
} from "$components/game/three/cardShaderMaterial";

const BODY = "vec4 modFragment(vec2 uv, vec4 face) { return face; }";
const face = new Texture();

let material = createCardShaderMaterial({
	source: BODY,
	hash: "abc",
	face,
	params: []
});

afterEach(() => {
	material.dispose();
});

describe("createCardShaderMaterial", () => {
	it("wires the engine uniforms, the face and the mod body", () => {
		expect(material.uniforms.uFace.value).toBe(face);
		expect(material.uniforms.uFaceRect.value).toBeInstanceOf(Vector4);
		expect(material.uniforms.uTurned.value).toBe(0);
		expect(material.uniforms.uTime.value).toBe(0);

		const rows = material.uniforms.uParams.value as Vector4[];
		expect(rows).toHaveLength(8);
		for (const row of rows) {
			expect(row).toBeInstanceOf(Vector4);
			expect(row.toArray()).toEqual([0, 0, 0, 0]);
		}

		expect(material.fragmentShader).toContain(BODY);
		expect(material.vertexShader).toContain("vUv = uv;");
		expect(material.uniforms.uCardTint.value).toBeInstanceOf(Vector4);
		expect(material.uniforms.uCardTint.value.toArray()).toEqual([1, 1, 1, 1]);
		expect(material.transparent).toBe(true);
		expect(material.toneMapped).toBe(false);
		expect(material.side).toBe(DoubleSide);
	});

	it("pads authored rows into the eight slots", () => {
		const seeded = createCardShaderMaterial({
			source: BODY,
			hash: "def",
			face,
			params: [[1, 2, 3, 4], [5]]
		});
		const rows = seeded.uniforms.uParams.value as Vector4[];
		expect(rows[0].toArray()).toEqual([1, 2, 3, 4]);
		expect(rows[1].toArray()).toEqual([5, 0, 0, 0]);
		expect(rows[7].toArray()).toEqual([0, 0, 0, 0]);
		seeded.dispose();
	});

	it("keys the program cache by the verified hash", () => {
		expect(material.customProgramCacheKey()).toBe(`${CARD_SHADER_PROGRAM_PREFIX}abc`);
	});
});

describe("updateCardShaderFrame", () => {
	it("writes the clock, the face rect, the turn flag and live rows", () => {
		updateCardShaderFrame(material, {
			uTime: 2.5,
			uDelta: 0.016,
			uAge: 1.25,
			params: [[9, 8]],
			tint: [0.5, 0.25, 0.75],
			opacity: 0.4,
			faceRect: { x: 0.1, y: 0.2, z: 0.3, w: 0.4 },
			turned: true
		});

		expect(material.uniforms.uTime.value).toBe(2.5);
		expect(material.uniforms.uDelta.value).toBe(0.016);
		expect(material.uniforms.uAge.value).toBe(1.25);
		const rows = material.uniforms.uParams.value as Vector4[];
		expect(rows[0].toArray()).toEqual([9, 8, 0, 0]);
		expect(material.uniforms.uCardTint.value.toArray()).toEqual([0.5, 0.25, 0.75, 0.4]);
		expect(material.uniforms.uTurned.value).toBe(1);
		const rect = material.uniforms.uFaceRect.value as Vector4;
		expect([rect.x, rect.y, rect.z, rect.w]).toEqual([0.1, 0.2, 0.3, 0.4]);
	});

	it("keeps the current rows when the frame omits them", () => {
		updateCardShaderFrame(material, {
			uTime: 1,
			uDelta: 0.01,
			uAge: 1,
			params: [[4, 4]],
			turned: false
		});
		updateCardShaderFrame(material, { uTime: 2, uDelta: 0.01, uAge: 2 });

		const rows = material.uniforms.uParams.value as Vector4[];
		expect(rows[0].toArray()).toEqual([4, 4, 0, 0]);
		expect(material.uniforms.uTurned.value).toBe(0);
	});
});
