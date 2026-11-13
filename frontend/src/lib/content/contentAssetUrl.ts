/**
 * @file contentAssetUrl.ts
 * @brief Resolves a live-content asset reference to the URL that serves it.
 */

/** A live-content asset: `content:` plus the SHA-256 of the PNG. */
const CONTENT_ASSET_PATH = /^content:([0-9a-f]{64})$/;

/** The content API URL of a `content:<sha256>` path, or null for any other path. */
export function contentAssetUrl(path: string): string | null {
	const contentHash = CONTENT_ASSET_PATH.exec(path)?.[1];
	return contentHash ? `/content/a/${contentHash}.png` : null;
}
