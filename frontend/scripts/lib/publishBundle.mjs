/**
 * @file publishBundle.mjs
 * @brief Builds the live-content bundle the server's publish route accepts.
 *
 * INFO: the C++ checker is `content::ValidateBundle`
 *       (src/content/content_validate.cpp). Change both together.
 */

import { createHash } from "node:crypto";
import { readFileSync, statSync } from "node:fs";
import { extname, join } from "node:path";
import { readMergedCatalogue, readRuleCatalogue } from "./avatarCatalogue.mjs";

export const CONTENT_ASSET_PREFIX = "content:";

/** Slots whose art lives under `<public>/avatar/`; the rest sit in `<public>/`. */
const AVATAR_ROOT_SLOTS = new Set([
	"shape",
	"eyes",
	"mouth",
	"head_top",
	"mask",
	"bodywear",
	"set",
	"motif"
]);

function sha256Of(bytes) {
	return createHash("sha256").update(bytes).digest("hex");
}

function statOrNull(path) {
	try {
		return statSync(path);
	} catch {
		return null;
	}
}

/**
 * Hash one asset reference. Folders and non-PNG files cannot go through the
 * content store, so they stay built-in paths. A `card_face` skin folder stays
 * built-in, but each PNG in its `asset.faces` map is hashed.
 * @returns {string} the path to put in the bundle.
 */
function contentReference(path, slot, context) {
	const root = AVATAR_ROOT_SLOTS.has(slot)
		? join(context.publicDirectory, "avatar")
		: context.publicDirectory;
	const file = join(root, path);
	const stats = statOrNull(file);
	if (!stats) throw new Error(`asset file missing for '${path}' (${file})`);
	if (stats.isDirectory() || extname(file) !== ".png") {
		context.builtIn.add(path);
		return path;
	}
	const sha256 = sha256Of(readFileSync(file));
	context.assets.set(sha256, file);
	return `${CONTENT_ASSET_PREFIX}${sha256}`;
}

/** A reference that is already `content:<sha256>` is kept as it is. */
function faceReference(path, slot, context) {
	if (path.startsWith(CONTENT_ASSET_PREFIX)) return path;
	return contentReference(path, slot, context);
}

function rewriteItemAsset(item, context) {
	const asset = { ...item.asset, path: contentReference(item.asset.path, item.slot, context) };
	if (item.asset.masks) {
		asset.masks = item.asset.masks.map((mask) => contentReference(mask, item.slot, context));
	}
	if (item.asset.faces) {
		asset.faces = Object.fromEntries(
			Object.entries(item.asset.faces).map(([face, path]) => [
				face,
				faceReference(path, item.slot, context)
			])
		);
	}
	return { ...item, asset };
}

/**
 * @param {object} options
 * @param {string} options.catalogueDirectory `avatar/catalogue`.
 * @param {string} options.publicDirectory `frontend/public/assets`.
 * @param {number} [options.contentVersion] omitted: the server assigns it.
 * @returns {{ bundle: object, assets: Map<string, string>, builtIn: string[] }}
 *   `assets` maps sha256 to the file to upload.
 */
export function buildBundle({ catalogueDirectory, publicDirectory, contentVersion }) {
	const context = { publicDirectory, assets: new Map(), builtIn: new Set() };
	const merged = readMergedCatalogue(catalogueDirectory);
	const catalogue = {
		...merged,
		items: merged.items.map((item) => rewriteItemAsset(item, context))
	};
	const rules = readRuleCatalogue(join(catalogueDirectory, "rules"));
	const bundle = { catalogue, rules };
	if (contentVersion !== undefined) bundle.content_version = contentVersion;
	return { bundle, assets: context.assets, builtIn: [...context.builtIn] };
}
