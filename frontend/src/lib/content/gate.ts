/** Feature names this client build understands. Names are added as features ship. */
export const KNOWN_FEATURES: ReadonlySet<string> = new Set();

export interface ContentDocument {
	catalogue: unknown;
	rules: unknown;
}

interface Gateable {
	id?: unknown;
	min_client?: unknown;
	requires?: unknown;
}

function isRecord(value: unknown): value is Record<string, unknown> {
	return typeof value === "object" && value !== null && !Array.isArray(value);
}

function versionParts(version: string): number[] {
	const core = version.split(/[-+]/)[0];
	return core.split(".").map((part) => Number.parseInt(part, 10) || 0);
}

/** Negative, zero or positive as `left` is older than, equal to or newer than `right`. */
export function compareVersions(left: string, right: string): number {
	const leftParts = versionParts(left);
	const rightParts = versionParts(right);
	for (let index = 0; index < 3; index++) {
		const difference = (leftParts[index] ?? 0) - (rightParts[index] ?? 0);
		if (difference !== 0) return difference;
	}
	return 0;
}

function isHidden(entry: unknown, appVersion: string, features: ReadonlySet<string>): boolean {
	if (!isRecord(entry)) return false;
	const { min_client: minClient, requires } = entry as Gateable;
	if (typeof minClient === "string" && compareVersions(appVersion, minClient) < 0) return true;
	return Array.isArray(requires) && requires.some((feature) => !features.has(String(feature)));
}

function swatchIdsOf(palette: unknown): string[] {
	if (!isRecord(palette) || !Array.isArray(palette.swatches)) return [];
	return palette.swatches.flatMap((swatch) =>
		isRecord(swatch) && typeof swatch.id === "string" ? [swatch.id] : []
	);
}

function pointsAtHiddenSwatch(item: unknown, hiddenSwatches: ReadonlySet<string>): boolean {
	if (!isRecord(item) || !Array.isArray(item.default_colors)) return false;
	return item.default_colors.some((color) => hiddenSwatches.has(String(color)));
}

/**
 * Remove every entry this client cannot show: a `min_client` above the app
 * version, or a `requires` feature it does not know. Runs on raw JSON before
 * parsing, so the parser never sees entries it could not understand. Hidden
 * ids also leave the hero and the rows.
 * @returns a filtered copy; the input is not changed.
 */
export function gateContent<T extends ContentDocument>(
	content: T,
	appVersion: string,
	features: ReadonlySet<string> = KNOWN_FEATURES
): T {
	if (!isRecord(content.catalogue) || !isRecord(content.rules)) return content;
	const catalogue = structuredClone(content.catalogue);
	const rules = structuredClone(content.rules);
	const hiddenIds = new Set<string>();
	const hiddenSwatches = new Set<string>();
	const hiddenIn = (entry: unknown) => isHidden(entry, appVersion, features);

	if (Array.isArray(catalogue.palettes)) {
		catalogue.palettes = catalogue.palettes.filter((palette) => {
			if (!hiddenIn(palette)) return true;
			swatchIdsOf(palette).forEach((id) => hiddenSwatches.add(id));
			if (isRecord(palette) && typeof palette.id === "string") hiddenIds.add(palette.id);
			return false;
		});
	}
	if (Array.isArray(catalogue.items)) {
		catalogue.items = catalogue.items.filter((item) => {
			if (!hiddenIn(item) && !pointsAtHiddenSwatch(item, hiddenSwatches)) return true;
			if (isRecord(item) && typeof item.id === "string") hiddenIds.add(item.id);
			return false;
		});
	}
	if (Array.isArray(rules.items)) {
		rules.items = rules.items.filter((rule) => {
			if (!hiddenIn(rule)) return true;
			if (isRecord(rule) && typeof rule.id === "string") hiddenIds.add(rule.id);
			return false;
		});
	}

	if (isRecord(catalogue.curation)) {
		const { curation } = catalogue;
		const visible = (id: unknown) => !hiddenIds.has(String(id));
		if (Array.isArray(curation.hero)) curation.hero = curation.hero.filter(visible);
		if (Array.isArray(curation.rows)) {
			for (const row of curation.rows) {
				if (isRecord(row) && Array.isArray(row.itemIds)) row.itemIds = row.itemIds.filter(visible);
			}
		}
	}
	return { ...content, catalogue, rules };
}
