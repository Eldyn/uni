import { beforeEach, describe, expect, it } from "vitest";
import {
	clearFaceCompositorCache,
	composeCardFace,
	type ComposeCardFaceInput,
	type CompositorContribution,
	type CompositorKindDef,
	type CompositorMemberDef
} from "$components/game/three/faceCompositor";
import { renderedFaceFromComposed } from "$components/game/three/renderedFace";
import { CARD_COLOR_MAP } from "$lib/palette";

const kindDef: CompositorKindDef = {
	string_id: "uni:red_5",
	face: { kind: "text", color: "red", label: "5", art_version: 1 },
	slots: [{ name: "color", attribute: "uni:color" }],
	slot_members: { color: "uni:red" },
	contribute: null
};

function contribution(tint: string): CompositorContribution {
	return {
		tint,
		parameters: {},
		surfaces: {},
		band: "attribute",
		explicitOverride: false
	};
}

const members: Record<string, CompositorMemberDef> = {
	"uni:red": {
		id: "uni:red",
		attribute: "uni:color",
		contribute: { color: contribution("#e5383b") }
	},
	"uni:blue": {
		id: "uni:blue",
		attribute: "uni:color",
		contribute: { color: contribution("#3a86ff") }
	}
};

function compose(over: Partial<ComposeCardFaceInput> = {}) {
	return composeCardFace({
		kind: "uni:red_5",
		kindDef,
		members: {},
		properties: {},
		defsGeneration: "gen-1",
		tier: "high",
		lookups: {
			member: (id) => members[id],
			property: () => undefined
		},
		...over
	});
}

beforeEach(() => {
	clearFaceCompositorCache();
});

describe("renderedFaceFromComposed", () => {
	it("uses the top layer's tint as the effective face colour", () => {
		const composed = compose({ members: { color: "uni:blue" } });

		const face = renderedFaceFromComposed(composed, "red");

		expect(face.color).toBe("#3a86ff");
		expect(face.tint).toBe("#3a86ff");
		expect(face.fallback).toBe(false);
		expect(face.cacheKey).toBe(composed.cacheKey);
	});

	it("changes colour and cache key when a member changes", () => {
		const red = renderedFaceFromComposed(compose({ members: { color: "uni:red" } }), "red");
		const blue = renderedFaceFromComposed(compose({ members: { color: "uni:blue" } }), "red");

		expect(red.color).toBe("#e5383b");
		expect(blue.color).toBe("#3a86ff");
		expect(blue.cacheKey).not.toBe(red.cacheKey);
	});

	it("keeps the baked fallback colour for a card with no contribution", () => {
		const composed = compose({
			kindDef: { ...kindDef, face: undefined },
			lookups: { member: () => undefined, property: () => undefined }
		});

		const face = renderedFaceFromComposed(composed, "red");

		expect(composed.layers).toEqual([]);
		expect(face.color).toBe(CARD_COLOR_MAP.red);
		expect(face.tint).toBeUndefined();
		expect(face.fallback).toBe(true);
		expect(face.cacheKey).toBe(composed.cacheKey);
	});

	it("keeps the fallback colour when the winning layer has no tint", () => {
		const composed = compose({
			lookups: {
				member: (id) =>
					id === "uni:red"
						? {
								id,
								attribute: "uni:color",
								contribute: {
									color: {
										sprite: "uni:spark",
										parameters: {},
										surfaces: {},
										band: "attribute",
										explicitOverride: false
									}
								}
							}
						: undefined,
				property: () => undefined
			}
		});

		const face = renderedFaceFromComposed(composed, "blue");

		expect(composed.layers).toHaveLength(1);
		expect(face.color).toBe(CARD_COLOR_MAP.blue);
		expect(face.tint).toBeUndefined();
		expect(face.fallback).toBe(true);
	});

	it("has no composed key when no defs kind resolved", () => {
		const face = renderedFaceFromComposed(undefined, "green");

		expect(face.color).toBe(CARD_COLOR_MAP.green);
		expect(face.cacheKey).toBeUndefined();
		expect(face.fallback).toBe(true);
	});
});

describe("renderedFaceFromComposed: shaders", () => {
	function shaderMember(url?: string): CompositorMemberDef {
		return {
			id: "uni:red",
			attribute: "uni:color",
			contribute: {
				color: {
					shader: "glow",
					...(url === undefined ? {} : { shader_url: url }),
					shader_hash: "abc123",
					parameters: [[1, 2], [3]],
					surfaces: {},
					band: "base"
				}
			}
		};
	}

	function composeWithShader(url?: string) {
		return compose({
			lookups: {
				member: (id) => (id === "uni:red" ? shaderMember(url) : members[id]),
				property: () => undefined
			}
		});
	}

	it("exposes the topmost resolved shader with parsed rows", () => {
		const composed = composeWithShader("/assets/uni/glow/shader/high/abc123");
		const face = renderedFaceFromComposed(composed, "red");

		expect(face.shader).toEqual({
			url: "/assets/uni/glow/shader/high/abc123",
			hash: "abc123",
			params: [[1, 2], [3]]
		});
	});

	it("ignores a shader layer with no server-resolved URL", () => {
		const composed = composeWithShader();
		const face = renderedFaceFromComposed(composed, "red");

		expect(face.shader).toBeUndefined();
	});

	it("has no shader when nothing contributes one", () => {
		const face = renderedFaceFromComposed(compose({ members: { color: "uni:red" } }), "red");
		expect(face.shader).toBeUndefined();
	});
});
