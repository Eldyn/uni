import { z } from "zod";
import { SKIN_FACE_NAMES } from "$lib/cards/skinFaces";
import type { AvatarSlot, Catalogue, Socket } from "./types";
import {
	AVATAR_LOOK_SLOTS,
	COSMETIC_SLOTS,
	FX_SLOTS,
	MAX_EXTRA_MASKS,
	RARITIES,
	REGIONS_PER_FILE
} from "./types";

/** Slots a "still" asset must declare a socket for. */
const PART_SLOTS: readonly AvatarSlot[] = ["eyes", "mouth", "head_top", "mask", "bodywear"];
/** Slots whose coverage needs a starter item (shape, eyes, mouth). */
const STARTER_SLOTS: readonly AvatarSlot[] = ["shape", "eyes", "mouth"];
const SOCKETS: readonly Socket[] = ["eyes", "mouth", "head_top", "body_center"];
const AVATAR_SLOTS = [...AVATAR_LOOK_SLOTS, ...COSMETIC_SLOTS, ...FX_SLOTS] as const;

/** A namespaced id is `<namespace>:<name>`; both parts must be non-empty. */
const NAMESPACED_ID = /^[^:]+:.+$/;
const HEX = /^#[0-9a-fA-F]{6}$/;

const socketOffset = z.tuple([z.number(), z.number()]);

const shapeSocketsSchema = z.record(
	z.string(),
	z.object({
		eyes: socketOffset,
		mouth: socketOffset,
		head_top: socketOffset,
		body_center: socketOffset
	})
);

const extraMasks = z.array(z.string()).max(MAX_EXTRA_MASKS).optional();

const CONTENT_REFERENCE = /^content:[0-9a-f]{64}$/;
const BUILT_IN_PNG = /^[\w+\-/]+\.png$/;

/** A built-in PNG under `/assets/` (no leading slash, no `..`) or a content hash. */
function isSkinFacePath(path: string): boolean {
	if (CONTENT_REFERENCE.test(path)) return true;
	return BUILT_IN_PNG.test(path) && !path.startsWith("/") && !path.split("/").includes("..");
}

const skinFacesSchema = z
	.partialRecord(
		z.enum(SKIN_FACE_NAMES),
		z.string().refine(isSkinFacePath, {
			message: "a face must be a .png path under /assets/ or content:<sha256>"
		})
	)
	.refine((faces) => Object.keys(faces).length > 0, { message: "faces must not be empty" });

const itemAssetSchema = z.discriminatedUnion("kind", [
	z.object({ kind: z.literal("strip"), path: z.string(), masks: extraMasks }),
	z.object({
		kind: z.literal("still"),
		path: z.string(),
		bob: z.array(z.tuple([z.number(), z.number()])).length(5),
		masks: extraMasks,
		faces: skinFacesSchema.optional()
	})
]);

const isoDate = z.string().refine((value) => !Number.isNaN(Date.parse(value)), {
	message: "must be an ISO date"
});

const STRICT_UTC_TIMESTAMP = /^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z$/;

export function isStrictUtcTimestamp(value: string): boolean {
	if (!STRICT_UTC_TIMESTAMP.test(value)) return false;
	const parsed = new Date(value);
	if (Number.isNaN(parsed.getTime())) return false;
	return parsed.toISOString().replace(".000Z", "Z") === value;
}

// INFO: the server accepts only this exact form for sale and availability dates.
const strictSaleDate = z.string().refine(isStrictUtcTimestamp, {
	message: "must be a UTC timestamp like 2026-12-01T00:00:00Z"
});

/** Version floor for an entry: `major.minor.patch`, nothing else. */
export const minClientSchema = z.string().regex(/^\d+\.\d+\.\d+$/, "must be major.minor.patch");

/** Feature names the client must know before it shows an entry. */
export const requiresSchema = z.array(z.string().min(1, "feature names must not be empty"));

export const GATING_ON_STARTER_MESSAGE = "a starter cannot set min_client or requires";

const saleSchema = z.object({
	price: z.number().int().nonnegative(),
	from: strictSaleDate,
	until: strictSaleDate
});

const curationSchema = z.object({
	hero: z.array(z.string()),
	rows: z.array(
		z.object({
			title: z.string(),
			itemIds: z.array(z.string()),
			from: isoDate.optional(),
			until: isoDate.optional()
		})
	)
});

const itemSchema = z.object({
	id: z.string().regex(NAMESPACED_ID, "id must be namespaced, e.g. uni:eyes_dot"),
	slot: z.enum(AVATAR_SLOTS),
	name: z.string(),
	asset: itemAssetSchema,
	regions: z.union([
		z.literal(0),
		z.literal(1),
		z.literal(2),
		z.literal(3),
		z.literal(4),
		z.literal(5),
		z.literal(6)
	]),
	tint: z.enum(["mask", "multiply", "none"]).optional(),
	default_colors: z.array(z.string()).optional(),
	rarity: z.enum(RARITIES),
	price: z.number().int().nonnegative(),
	socket: z.enum(SOCKETS).optional(),
	shapes: z.array(z.string()).optional(),
	starter: z.boolean().optional(),
	hidden: z.boolean().optional(),
	unlisted: z.boolean().optional(),
	available_from: strictSaleDate.optional(),
	available_until: strictSaleDate.optional(),
	added: strictSaleDate.optional(),
	sale: saleSchema.optional(),
	secret: z.object({ hint: z.string() }).optional(),
	min_client: minClientSchema.optional(),
	requires: requiresSchema.optional()
});

const swatchSchema = z.object({
	id: z.string(),
	hex: z.string().regex(HEX, "hex must be #rrggbb"),
	price: z.number().int().nonnegative().optional(),
	rarity: z.enum(RARITIES).optional(),
	hidden: z.boolean().optional(),
	unlisted: z.boolean().optional(),
	/** The reset sentinel: it carries no colour of its own. */
	pattern: z.literal("none").optional()
});

const paletteSchema = z.object({
	id: z.string(),
	name: z.string(),
	swatches: z.array(swatchSchema),
	price: z.number().int().nonnegative(),
	starter: z.boolean().optional(),
	min_client: minClientSchema.optional(),
	requires: requiresSchema.optional()
});

const baseCatalogueSchema = z.object({
	version: z.literal(1),
	shape_sockets: shapeSocketsSchema,
	palettes: z.array(paletteSchema),
	items: z.array(itemSchema),
	curation: curationSchema
});

export interface ParseCatalogueOptions {
	/** Rule-set ids a hero pick may name besides item ids. */
	ruleSetIds?: ReadonlySet<string>;
}

/** Cross-field catalogue rules: ids, starters, featured, sockets, windows. */
function refineCatalogue(
	catalogue: z.infer<typeof baseCatalogueSchema>,
	ctx: z.RefinementCtx,
	ruleSetIds: ReadonlySet<string> = new Set()
) {
	const seenIds = new Set<string>();
	catalogue.items.forEach((item, index) => {
		if (seenIds.has(item.id)) {
			ctx.addIssue({
				code: "custom",
				message: `duplicate item id "${item.id}"`,
				path: ["items", index, "id"]
			});
		}
		seenIds.add(item.id);
	});

	for (const slot of STARTER_SLOTS) {
		if (!catalogue.items.some((item) => item.slot === slot && item.starter === true)) {
			ctx.addIssue({
				code: "custom",
				message: `slot "${slot}" needs a starter item`,
				path: ["items"]
			});
		}
	}

	catalogue.curation.hero.forEach((id, index) => {
		if (!seenIds.has(id) && !ruleSetIds.has(id)) {
			ctx.addIssue({
				code: "custom",
				message: `hero id "${id}" is not an item or rule set`,
				path: ["curation", "hero", index]
			});
		}
	});
	catalogue.curation.rows.forEach((row, rowIndex) => {
		row.itemIds.forEach((id, index) => {
			if (!seenIds.has(id)) {
				ctx.addIssue({
					code: "custom",
					message: `row "${row.title}" id "${id}" is not an item`,
					path: ["curation", "rows", rowIndex, "itemIds", index]
				});
			}
		});
	});

	const swatchIds = new Set(
		catalogue.palettes.flatMap((palette) => palette.swatches.map((swatch) => swatch.id))
	);

	catalogue.items.forEach((item, index) => {
		if (item.sale && Date.parse(item.sale.until) <= Date.parse(item.sale.from)) {
			ctx.addIssue({
				code: "custom",
				message: `item "${item.id}" sale must end after it starts`,
				path: ["items", index, "sale", "until"]
			});
		}
		if (item.sale && item.sale.price >= item.price) {
			ctx.addIssue({
				code: "custom",
				message: `item "${item.id}" sale price must be below its price`,
				path: ["items", index, "sale", "price"]
			});
		}
		if (item.asset.kind === "still" && item.asset.faces && item.slot !== "card_face") {
			ctx.addIssue({
				code: "custom",
				message: `item "${item.id}" is not a card_face and takes no faces`,
				path: ["items", index, "asset", "faces"]
			});
		}
		if (item.asset.kind === "still" && PART_SLOTS.includes(item.slot) && !item.socket) {
			ctx.addIssue({
				code: "custom",
				message: `still item "${item.id}" needs a socket`,
				path: ["items", index, "socket"]
			});
		}
		const capacity = REGIONS_PER_FILE * (1 + (item.asset.masks?.length ?? 0));
		if (item.regions > capacity) {
			ctx.addIssue({
				code: "custom",
				message: `item "${item.id}" has ${item.regions} regions but its files carry ${capacity}`,
				path: ["items", index, "regions"]
			});
		}
		if (item.tint === "multiply") {
			if (item.regions !== 1) {
				ctx.addIssue({
					code: "custom",
					message: `multiply item "${item.id}" needs exactly 1 region`,
					path: ["items", index, "tint"]
				});
			}
			if ((item.asset.masks?.length ?? 0) > 0) {
				ctx.addIssue({
					code: "custom",
					message: `multiply item "${item.id}" takes no extra mask files`,
					path: ["items", index, "tint"]
				});
			}
		}
		if (item.tint === "none") {
			const problem =
				item.regions !== 0
					? "needs 0 regions"
					: (item.asset.masks?.length ?? 0) > 0
						? "takes no extra mask files"
						: item.default_colors !== undefined
							? "takes no default colors"
							: null;
			if (problem) {
				ctx.addIssue({
					code: "custom",
					message: `none item "${item.id}" ${problem}`,
					path: ["items", index, "tint"]
				});
			}
		}
		if (item.default_colors !== undefined) {
			const limit =
				item.slot === "shape"
					? 0
					: item.slot === "motif"
						? Math.max(0, item.regions - 1)
						: item.regions;
			if (item.slot === "shape" || item.default_colors.length > limit) {
				ctx.addIssue({
					code: "custom",
					message: `item "${item.id}" holds at most ${limit} default colors`,
					path: ["items", index, "default_colors"]
				});
			}
			item.default_colors.forEach((entry, entryIndex) => {
				if (HEX.test(entry) || swatchIds.has(entry)) return;
				ctx.addIssue({
					code: "custom",
					message: `default color "${entry}" is neither #rrggbb nor a swatch id`,
					path: ["items", index, "default_colors", entryIndex]
				});
			});
		}
		if (item.starter && (item.min_client !== undefined || item.requires !== undefined)) {
			ctx.addIssue({
				code: "custom",
				message: `item "${item.id}": ${GATING_ON_STARTER_MESSAGE}`,
				path: ["items", index, "starter"]
			});
		}
		if (item.available_from && item.available_until && item.available_until < item.available_from) {
			ctx.addIssue({
				code: "custom",
				message: `item "${item.id}" available_until is before available_from`,
				path: ["items", index, "available_until"]
			});
		}
	});

	const seenSwatches = new Set<string>();
	catalogue.palettes.forEach((palette, paletteIndex) => {
		if (seenIds.has(palette.id)) {
			ctx.addIssue({
				code: "custom",
				message: `duplicate catalogue id "${palette.id}"`,
				path: ["palettes", paletteIndex, "id"]
			});
		}
		seenIds.add(palette.id);
		if (palette.starter && (palette.min_client !== undefined || palette.requires !== undefined)) {
			ctx.addIssue({
				code: "custom",
				message: `palette "${palette.id}": ${GATING_ON_STARTER_MESSAGE}`,
				path: ["palettes", paletteIndex, "starter"]
			});
		}
		palette.swatches.forEach((swatch, swatchIndex) => {
			if (seenSwatches.has(swatch.id)) {
				ctx.addIssue({
					code: "custom",
					message: `duplicate swatch id "${swatch.id}"`,
					path: ["palettes", paletteIndex, "swatches", swatchIndex, "id"]
				});
			}
			if (seenIds.has(swatch.id)) {
				ctx.addIssue({
					code: "custom",
					message: `duplicate catalogue id "${swatch.id}"`,
					path: ["palettes", paletteIndex, "swatches", swatchIndex, "id"]
				});
			}
			seenSwatches.add(swatch.id);
			seenIds.add(swatch.id);
		});
	});
}

export const CatalogueSchema = baseCatalogueSchema.superRefine((catalogue, ctx) =>
	refineCatalogue(catalogue, ctx)
);

/** Parse raw JSON into a validated catalogue; throws `ZodError` with path info. */
export function parseCatalogue(raw: unknown, options: ParseCatalogueOptions = {}): Catalogue {
	return baseCatalogueSchema
		.superRefine((catalogue, ctx) => refineCatalogue(catalogue, ctx, options.ruleSetIds))
		.parse(raw);
}
