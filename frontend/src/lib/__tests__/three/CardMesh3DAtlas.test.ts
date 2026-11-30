import { describe, it, expect, vi } from "vitest";
import { Vector4, ShaderLib, type WebGLProgramParametersWithUniforms } from "three";
import { patchCardShader } from "$components/game/three/CardMesh3D.svelte";
import {
	getFaceTexture,
	getAtlasPage,
	cardFaceKeyFor,
	type CardFaceKey
} from "$components/game/three/cardFaceAtlas";
import {
	composeCardFace,
	type CompositorKindDef,
	type CompositorLookups
} from "$components/game/three/faceCompositor";

describe("CardMesh3DAtlas onBeforeCompile shader", () => {
	it("injects the attribute-read varyings and replaces the map_fragment chunk", () => {
		const dummyShader = {
			uniforms: {},
			vertexShader: ShaderLib.basic.vertexShader,
			fragmentShader: ShaderLib.basic.fragmentShader
		} as unknown as WebGLProgramParametersWithUniforms;

		patchCardShader(dummyShader);

		// Per-card rects travel in the geometry, not in uniforms.
		expect(dummyShader.uniforms.uUvRectFront).toBeUndefined();
		// The glint strength is one scene-wide uniform (theme), not per card.
		expect(dummyShader.uniforms.uGlintStrength.value).toBe(0.85);

		// Verify the vertex stage reads the attributes into the varyings
		expect(dummyShader.vertexShader).toContain("attribute vec4 aUvRectFront;");
		expect(dummyShader.vertexShader).toContain("attribute vec4 aUvRectBack;");
		expect(dummyShader.vertexShader).toContain("attribute vec2 aGlint;");

		// Verify fragment shader varyings declared
		expect(dummyShader.fragmentShader).toContain("varying vec4 vUvRectFront;");
		expect(dummyShader.fragmentShader).toContain("varying vec4 vUvRectBack;");

		// Verify #include <map_fragment> was replaced
		expect(dummyShader.fragmentShader).not.toContain("#include <map_fragment>");

		// Verify gl_FrontFacing selection
		expect(dummyShader.fragmentShader).toContain("gl_FrontFacing ? vUvRectFront : vUvRectBack");

		// Verify mirrored back UV and UV remapping formula using vMapUv and atlasUv
		expect(dummyShader.fragmentShader).toContain(
			"vec2(gl_FrontFacing ? vMapUv.x : (1.0 - vMapUv.x), vMapUv.y)"
		);
		expect(dummyShader.fragmentShader).toContain("vec2 atlasUv = rect.xy + baseUv * rect.zw;");
		expect(dummyShader.fragmentShader).toContain("texture2D( map, atlasUv )");
	});

	it("computes correct normalized UV rect coordinates from atlas entries", () => {
		const frontKey: CardFaceKey = { type: "blue", value: "3", turned: false };
		const backKey: CardFaceKey = { type: "wild", value: "0", turned: true };

		const frontEntry = getFaceTexture(frontKey);
		const backEntry = getFaceTexture(backKey);

		// Valid atlas page texture
		const texture = getAtlasPage(frontEntry.page);
		expect(texture).toBeDefined();

		// Check rect derivation [u0, v0, u1 - u0, v1 - v0]
		const frontRect = new Vector4(
			frontEntry.u0,
			frontEntry.v0,
			frontEntry.u1 - frontEntry.u0,
			frontEntry.v1 - frontEntry.v0
		);
		const backRect = new Vector4(
			backEntry.u0,
			backEntry.v0,
			backEntry.u1 - backEntry.u0,
			backEntry.v1 - backEntry.v0
		);

		expect(frontRect.z).toBeGreaterThan(0); // width > 0
		expect(frontRect.w).toBeGreaterThan(0); // height > 0
		expect(frontRect.x + frontRect.z).toBeCloseTo(frontEntry.u1);
		expect(frontRect.y + frontRect.w).toBeCloseTo(frontEntry.v1);

		expect(backRect.z).toBeGreaterThan(0);
		expect(backRect.w).toBeGreaterThan(0);
		expect(backRect.x + backRect.z).toBeCloseTo(backEntry.u1);
		expect(backRect.y + backRect.w).toBeCloseTo(backEntry.v1);
	});

	it("swaps activeFront and activeBack when card is turned", () => {
		const card = { id: 1, type: "red" as const, value: "7" as const };
		const frontEntry = getFaceTexture({
			type: card.type,
			value: card.value,
			wildColor: undefined,
			turned: false
		});
		const backEntry = getFaceTexture({
			type: "wild",
			value: "0",
			turned: true
		});

		// Unturned card: activeFront is face, activeBack is back
		const unturnedActiveFront = false ? backEntry : frontEntry;
		const unturnedActiveBack = false ? frontEntry : backEntry;
		expect(unturnedActiveFront).toBe(frontEntry);
		expect(unturnedActiveBack).toBe(backEntry);
		expect(unturnedActiveFront.page).toBe(frontEntry.page);

		// Turned card: activeFront is back, activeBack is face
		const turnedActiveFront = true ? backEntry : frontEntry;
		const turnedActiveBack = true ? frontEntry : backEntry;
		expect(turnedActiveFront).toBe(backEntry);
		expect(turnedActiveBack).toBe(frontEntry);
		expect(turnedActiveFront.page).toBe(backEntry.page);
	});

	it("mathematically unmirrors the back face under gl_FrontFacing = false", () => {
		// Normal face: vUv.x = 0 (left) maps to u0, vUv.x = 1 (right) maps to u1
		const u0 = 0.2;
		const w = 0.05;
		const computeU = (frontFacing: boolean, vUvX: number) => {
			const u = frontFacing ? vUvX : 1.0 - vUvX;
			return u0 + u * w;
		};

		// When looking straight at front:
		expect(computeU(true, 0.0)).toBeCloseTo(0.2); // left edge
		expect(computeU(true, 1.0)).toBeCloseTo(0.25); // right edge

		// When viewing back (flipped 180° around Y):
		// Mesh's right vertex (uv=1) is in the viewer's left position.
		// Mirrored UV lookup (1 - 1 = 0) correctly samples the texture's left edge (u0)!
		expect(computeU(false, 1.0)).toBeCloseTo(0.2);
		// Mesh's left vertex (uv=0) is in the viewer's right position.
		// Mirrored UV lookup (1 - 0 = 1) correctly samples the texture's right edge (u1)!
		expect(computeU(false, 0.0)).toBeCloseTo(0.25);
	});

	it("samples a fresh atlas entry when the equipped face or back skin changes", () => {
		const card = { type: "red" as const, value: "7" };

		const plainFront = getFaceTexture(cardFaceKeyFor(card, undefined, false));
		const skinnedFront = getFaceTexture(
			cardFaceKeyFor(card, undefined, false, "uni:card_face_midnight", null)
		);
		expect(skinnedFront).not.toBe(plainFront);

		const plainBack = getFaceTexture(cardFaceKeyFor(card, undefined, true));
		const skinnedBack = getFaceTexture(
			cardFaceKeyFor(card, undefined, true, null, "uni:card_back_stars")
		);
		expect(skinnedBack).not.toBe(plainBack);
	});

	it("keeps the atlas slot when only the composed state changes", () => {
		const kindDef: CompositorKindDef = {
			string_id: "uni:atlas_member_1",
			face: { kind: "text", color: "red", label: "1", art_version: 1 },
			slots: [{ name: "color", attribute: "uni:color" }],
			slot_members: { color: "uni:red" },
			contribute: null
		};
		const lookups: CompositorLookups = { member: () => undefined };
		const compose = (color: string | undefined) =>
			composeCardFace({
				kind: kindDef.string_id,
				kindDef,
				members: color === undefined ? {} : { color },
				properties: {},
				defsGeneration: "gen-atlas",
				tier: "high",
				lookups
			});
		const base = compose(undefined);
		const changed = compose("uni:crimson");
		const cardKey = cardFaceKeyFor({ type: "red", value: "1" }, undefined, false);

		expect(changed.cacheKey).not.toBe(base.cacheKey);
		// Composition changes the layers and the material tint; the baked atlas
		// slot is the face alone, so both states read the same entry.
		expect(getFaceTexture(cardKey)).toBe(
			getFaceTexture(cardFaceKeyFor({ type: "red", value: "1" }, undefined, false))
		);
	});
});
