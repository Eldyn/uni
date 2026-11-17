export interface ContentDocument {
	catalogue: Record<string, unknown>;
	rules: Record<string, unknown>;
}

export const SHA = "b".repeat(64);

function starter(id: string, slot: string, path: string) {
	return {
		id,
		slot,
		name: id,
		asset: { kind: "strip", path },
		regions: 1,
		rarity: "common",
		price: 0,
		starter: true
	};
}

/** A small valid live document: three starters, one paid item, one rule set. */
export function liveDocument(
	overrides: { items?: unknown[]; hero?: string[] } = {}
): ContentDocument {
	return {
		catalogue: {
			version: 1,
			shape_sockets: {
				"uni:round": {
					eyes: [0, 0],
					mouth: [0, 10],
					head_top: [0, -20],
					body_center: [0, 40]
				}
			},
			palettes: [
				{
					id: "basic",
					name: "Basic",
					price: 0,
					starter: true,
					swatches: [{ id: "basic:red", hex: "#e84a4a" }]
				}
			],
			items: [
				starter("uni:round", "shape", "shapes/uni_round.png"),
				starter("uni:eyes_dot", "eyes", "eyes/uni_eyes_dot.png"),
				starter("uni:mouth_smile", "mouth", "mouth/uni_mouth_smile.png"),
				{
					id: "uni:eyes_live",
					slot: "eyes",
					name: "Live eyes",
					asset: { kind: "strip", path: `content:${SHA}` },
					regions: 1,
					rarity: "common",
					price: 100
				},
				...(overrides.items ?? [])
			],
			curation: { hero: overrides.hero ?? ["uni:rules_live"], rows: [] }
		},
		rules: {
			official: ["wild_skip"],
			items: [
				{
					id: "uni:rules_live",
					name: "Live rules",
					mods: ["live"],
					rarity: "common",
					price: 100,
					order: 10
				}
			]
		}
	};
}
