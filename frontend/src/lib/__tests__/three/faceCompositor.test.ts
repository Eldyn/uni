import { beforeEach, describe, expect, it } from "vitest";
import {
	clearFaceCompositorCache,
	composeCardFace,
	faceCompositorCacheSize,
	type ComposeCardFaceInput,
	type CompositorContribution,
	type CompositorKindDef,
	type CompositorMemberDef,
	type CompositorPropertyDef
} from "$components/game/three/faceCompositor";
import { resolveFace } from "$components/game/three/faceResolution";

const revealedProperty: CompositorPropertyDef = {
	id: "uni:revealed",
	scope: "card",
	type: "boolean",
	default: false
};

const pointsProperty: CompositorPropertyDef = {
	id: "uni:points",
	scope: "card",
	type: "int",
	default: 0
};

function numberedKind(over: Partial<CompositorKindDef> = {}): CompositorKindDef {
	return {
		string_id: "uni:red_5",
		face: { kind: "text", color: "red", label: "5", art_version: 1 },
		slots: [
			{ name: "color", attribute: "uni:color" },
			{ name: "value", attribute: "uni:value" }
		],
		slot_members: { color: "uni:red", value: "uni:five" },
		contribute: null,
		...over
	};
}

function harness(
	members: Record<string, CompositorMemberDef> = {},
	properties: Record<string, CompositorPropertyDef> = {}
) {
	return {
		member: (id: string) => members[id],
		property: (id: string) => properties[id],
		properties: () => Object.values(properties)
	};
}

function compose(over: Partial<ComposeCardFaceInput> = {}) {
	return composeCardFace({
		kind: "uni:red_5",
		kindDef: numberedKind(),
		members: {},
		properties: {},
		defsGeneration: "gen-1",
		tier: "high",
		lookups: harness(),
		...over
	});
}

function contribution(over: Partial<CompositorContribution> = {}): CompositorContribution {
	return { parameters: {}, surfaces: {}, band: "base", explicitOverride: false, ...over };
}

beforeEach(() => {
	clearFaceCompositorCache();
});

describe("faceCompositor: fallback", () => {
	it("returns the baked face with no layers when nothing contributes", () => {
		const composed = compose();
		const kind = numberedKind();

		expect(composed.layers).toEqual([]);
		expect(composed.face).toEqual(resolveFace(kind.face, "high"));
		expect(composed.diagnostics).toEqual([]);
		expect(composed.members).toEqual([
			{ slot: "color", member: "uni:red", attribute: "uni:color" },
			{ slot: "value", member: "uni:five", attribute: "uni:value" }
		]);
	});

	it("falls back to the defs face when the kind has no contributions", () => {
		const kind: CompositorKindDef = {
			string_id: "uni:reverse",
			face: { kind: "text", color: "blue", label: "reverse", art_version: 1 },
			slots: [{ name: "color", attribute: "uni:color" }],
			slot_members: { color: "uni:blue" },
			contribute: null
		};

		const composed = compose({ kind: "uni:reverse", kindDef: kind });

		expect(composed.face).toEqual(resolveFace(kind.face, "high"));
		expect(composed.face.fallback).toBe("procedural");
		expect(composed.layers).toEqual([]);
	});

	it("is deterministic and cache-stable for the same state", () => {
		const first = compose();
		const key = first.cacheKey;
		const second = compose();

		expect(second).toBe(first);
		clearFaceCompositorCache();
		expect(compose().cacheKey).toBe(key);
	});
});

describe("faceCompositor: shader layers", () => {
	it("carries the resolved shader address and raw parameters", () => {
		const composed = compose({
			lookups: harness({
				"uni:red": {
					id: "uni:red",
					attribute: "uni:color",
					contribute: {
						color: contribution({
							shader: "glow",
							shader_url: "/assets/uni/glow/shader/high/abc123",
							shader_hash: "abc123",
							parameters: [[1, 2], [3]],
							band: "attribute"
						})
					}
				}
			})
		});

		expect(composed.layers).toHaveLength(1);
		const layer = composed.layers[0];
		expect(layer.shader).toBe("glow");
		expect(layer.shaderUrl).toBe("/assets/uni/glow/shader/high/abc123");
		expect(layer.shaderHash).toBe("abc123");
		expect(layer.parameters).toEqual([[1, 2], [3]]);
	});

	it("keeps an unresolved token without a server address", () => {
		const composed = compose({
			lookups: harness({
				"uni:red": {
					id: "uni:red",
					attribute: "uni:color",
					contribute: { color: contribution({ shader: "ghost", band: "attribute" }) }
				}
			})
		});

		expect(composed.layers[0].shader).toBe("ghost");
		expect(composed.layers[0].shaderUrl).toBeUndefined();
		expect(composed.layers[0].shaderHash).toBeUndefined();
	});
});

describe("faceCompositor: contributions", () => {
	it("turns a member contribution into a layer", () => {
		const composed = compose({
			lookups: harness({
				"uni:red": {
					id: "uni:red",
					attribute: "uni:color",
					contribute: {
						color: contribution({ tint: "#e5383b", band: "attribute" })
					}
				}
			})
		});

		expect(composed.layers).toHaveLength(1);
		expect(composed.layers[0]).toMatchObject({
			slot: "color",
			band: "attribute",
			source: "uni:red",
			tint: "#e5383b"
		});
		expect(composed.layers[0].surface).toBeUndefined();
	});

	it("composes the server defs shape and redraws only the changed card", () => {
		// INFO: every field here is the wire spelling `defs.kinds[]` publishes:
		//       slots with their surface, slot_members, and a contribution with
		//       explicit_override and a surface map.
		const kindDef = numberedKind({
			contribute: {
				color: contribution({
					tint: "#111111",
					band: "base",
					surfaces: { left: { mask: "masks/left", channel: "red" } }
				})
			}
		});
		const lookups = harness(
			{
				"uni:red": {
					id: "uni:red",
					attribute: "uni:color",
					display_name: "Red",
					contribute: {
						color: contribution({
							tint: "#e5383b",
							band: "runtime",
							when: "$card.uni:revealed",
							explicit_override: true
						})
					}
				}
			},
			{ "uni:revealed": revealedProperty }
		);
		const otherKind = numberedKind({
			string_id: "uni:blue_7",
			face: { kind: "text", color: "blue", label: "7", art_version: 1 }
		});
		const otherInput = { kind: "uni:blue_7", kindDef: otherKind, lookups };

		const hidden = compose({ kindDef, lookups });
		const other = compose(otherInput);
		expect(hidden.layers[0]).toMatchObject({ tint: "#111111", band: "base" });
		expect(hidden.layers[0].surfaces.left).toEqual({
			mask: "masks/left",
			channel: "red"
		});
		expect(other.kind).toBe("uni:blue_7");
		expect(other.face.label).toBe("7");
		expect(other.layers).toEqual([]);

		// A `card_changed` for `uni:revealed` recomposes this card only; the
		// other card keeps the same cached composition.
		const revealed = compose({
			kindDef,
			lookups,
			properties: { "uni:revealed": true }
		});
		expect(revealed.layers[0]).toMatchObject({
			slot: "color",
			band: "runtime",
			source: "uni:red",
			tint: "#e5383b"
		});
		expect(revealed.cacheKey).not.toBe(hidden.cacheKey);
		expect(other.cacheKey).not.toBe(hidden.cacheKey);
		expect(compose(otherInput)).toBe(other);
	});

	it("expands an `all` contribution over every slot binding", () => {
		const composed = compose({
			kindDef: numberedKind({
				contribute: { all: contribution({ tint: "#111111" }) }
			})
		});

		expect(composed.layers.map((layer) => layer.slot)).toEqual(["color", "value"]);
		expect(composed.layers.every((layer) => layer.source === "uni:red_5")).toBe(true);
	});

	it("lets the higher band win between a kind and a member", () => {
		const kindDef = numberedKind({
			contribute: { color: contribution({ tint: "#111111", band: "base" }) }
		});
		const lookups = harness({
			"uni:red": {
				id: "uni:red",
				contribute: { color: contribution({ tint: "#e5383b", band: "attribute" }) }
			}
		});

		expect(compose({ kindDef, lookups }).layers[0]).toMatchObject({
			tint: "#e5383b",
			band: "attribute"
		});

		const overridden = numberedKind({
			contribute: { color: contribution({ tint: "#222222", band: "override" }) }
		});
		expect(
			compose({ kindDef: overridden, lookups, defsGeneration: "gen-2" }).layers[0]
		).toMatchObject({
			tint: "#222222",
			band: "override"
		});

		const runtime = numberedKind({
			contribute: { color: contribution({ tint: "#333333", band: "runtime" }) }
		});
		expect(compose({ kindDef: runtime, lookups, defsGeneration: "gen-3" }).layers[0]).toMatchObject(
			{
				tint: "#333333",
				band: "runtime"
			}
		);
	});

	it("breaks a same-band tie with explicit_override", () => {
		const lookups = harness({
			"uni:red": {
				id: "uni:red",
				contribute: { color: contribution({ tint: "#111111", band: "attribute" }) }
			},
			"uni:blue": {
				id: "uni:blue",
				contribute: {
					color: contribution({ tint: "#222222", band: "attribute", explicitOverride: true })
				}
			}
		});
		const kindDef = numberedKind({ slot_members: { color: "uni:red" } });

		const composed = compose({
			kindDef,
			members: { color: "uni:blue" },
			lookups
		});

		expect(composed.layers[0]).toMatchObject({ tint: "#222222", source: "uni:blue" });
		expect(composed.diagnostics).toEqual([]);
	});
});

describe("faceCompositor: `when`", () => {
	it("skips a false `when` and leaves the next winner", () => {
		const kindDef = numberedKind({
			contribute: { color: contribution({ tint: "#111111", band: "base" }) }
		});
		const lookups = harness(
			{
				"uni:red": {
					id: "uni:red",
					contribute: {
						color: contribution({
							tint: "#e5383b",
							band: "attribute",
							when: "$card.uni:revealed"
						})
					}
				}
			},
			{ "uni:revealed": revealedProperty }
		);

		const hidden = compose({ kindDef, lookups });
		expect(hidden.layers[0]).toMatchObject({ tint: "#111111", band: "base" });

		const revealed = compose({
			kindDef,
			lookups,
			properties: { "uni:revealed": true }
		});
		expect(revealed.layers[0]).toMatchObject({ tint: "#e5383b", band: "attribute" });
		expect(revealed.cacheKey).not.toBe(hidden.cacheKey);
	});

	it("skips an invalid expression without throwing", () => {
		const kindDef = numberedKind({
			contribute: {
				color: contribution({ tint: "#111111", when: "1 +" })
			}
		});

		const composed = compose({ kindDef });

		expect(composed.layers).toEqual([]);
		expect(composed.diagnostics).toHaveLength(1);
		expect(composed.diagnostics[0]).toMatchObject({
			phase: "parse",
			slot: "color",
			owner: "uni:red_5"
		});
		expect(composed.diagnostics[0].message).toContain("expected an expression after '+'");

		// The diagnostic is cached per defs generation, so the render path
		// never re-parses or throws on the second call.
		expect(compose({ kindDef })).toBe(composed);
	});

	it("skips a `when` whose check fails without throwing", () => {
		const kindDef = numberedKind({
			contribute: {
				color: contribution({ tint: "#111111", band: "base" })
			}
		});
		const lookups = harness(
			{
				"uni:red": {
					id: "uni:red",
					contribute: {
						color: contribution({
							tint: "#e5383b",
							band: "attribute",
							when: "$card.uni:reveled"
						})
					}
				}
			},
			{ "uni:revealed": revealedProperty }
		);

		const composed = compose({ kindDef, lookups });

		expect(composed.layers[0]).toMatchObject({ tint: "#111111", band: "base" });
		expect(composed.diagnostics).toHaveLength(1);
		expect(composed.diagnostics[0]).toMatchObject({
			phase: "check",
			slot: "color",
			owner: "uni:red"
		});
		expect(composed.diagnostics[0].message).toContain('unknown property "uni:reveled"');
	});
});

describe("faceCompositor: cache key", () => {
	it("changes when a member changes and with it the layers", () => {
		const lookups = harness({
			"uni:red": { id: "uni:red", contribute: { color: contribution({ tint: "#e5383b" }) } },
			"uni:blue": { id: "uni:blue", contribute: { color: contribution({ tint: "#3a86ff" }) } }
		});

		const red = compose({ lookups });
		const blue = compose({ members: { color: "uni:blue" }, lookups });

		expect(blue.cacheKey).not.toBe(red.cacheKey);
		expect(red.layers[0].tint).toBe("#e5383b");
		expect(blue.layers[0].tint).toBe("#3a86ff");
	});

	it("hashes only the properties a `when` reads", () => {
		const kindDef = numberedKind({
			contribute: {
				color: contribution({ tint: "#111111", when: "$card.uni:revealed" })
			}
		});
		const lookups = harness(
			{},
			{
				"uni:revealed": revealedProperty,
				"uni:points": pointsProperty
			}
		);
		const base = { kindDef, lookups, properties: { "uni:revealed": true, "uni:points": 1 } };

		const first = compose(base);
		const unrelated = compose({
			...base,
			properties: { "uni:revealed": true, "uni:points": 99 }
		});
		const read = compose({
			...base,
			properties: { "uni:revealed": false, "uni:points": 1 }
		});

		expect(unrelated).toBe(first);
		expect(unrelated.cacheKey).toBe(first.cacheKey);
		expect(read.cacheKey).not.toBe(first.cacheKey);
		expect(read.layers).toEqual([]);
	});

	it("includes the defs generation and tier", () => {
		const first = compose();
		clearFaceCompositorCache();
		const generation = compose({ defsGeneration: "gen-2" });
		const tier = compose({ tier: "low" });

		expect(generation.cacheKey).not.toBe(first.cacheKey);
		expect(tier.cacheKey).not.toBe(first.cacheKey);
	});

	it("bounds and clears its cache", () => {
		for (let index = 0; index < 300; index += 1) {
			compose({ defsGeneration: `gen-${index}` });
		}
		expect(faceCompositorCacheSize()).toBeLessThanOrEqual(256);

		clearFaceCompositorCache();
		expect(faceCompositorCacheSize()).toBe(0);
	});
});
