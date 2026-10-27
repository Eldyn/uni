/**
 * @file assetHash.ts
 * @brief Pure helpers for the content hashes and hash-suffixed URLs the asset
 *        trust pipeline verifies.
 *
 * Kept free of three.js and DOM imports so the entity layer can gate a sprite
 * on a verifiable hash without pulling in the renderer.
 */

const HEX_HASH_RE = /^[0-9a-f]+$/i;
// A 32-byte digest is 43 unpadded base64url chars; the verifier decodes to hex
// and compares exactly, so 44-char (33-byte) encodings can never match.
const B64URL_HASH_RE = /^[A-Za-z0-9_-]{43}$/;
const MIN_HEX_LENGTH = 16;
const MAX_HEX_LENGTH = 64;

/**
 * @brief True when `hash` has a shape `verifyAssetBytes` understands: an
 *        even-length hex prefix of 16-64 chars, or a base64url digest.
 */
export function isVerifiableHash(hash: string): boolean {
	const hexOk =
		HEX_HASH_RE.test(hash) &&
		hash.length >= MIN_HEX_LENGTH &&
		hash.length <= MAX_HEX_LENGTH &&
		hash.length % 2 === 0;
	return hexOk || B64URL_HASH_RE.test(hash);
}

/**
 * @brief The declared content-hash prefix at the end of a server asset URL.
 *
 * `AssetIndex::Url` ends in the 16-hex prefix of the file's SHA-256, which the
 * verifier accepts as a 64-bit pin. Returns null when the URL carries no such
 * segment (an older or hand-written URL), so the caller can key by URL instead.
 */
export function contentHashFromUrl(url: string): string | null {
	const segment = url.split(/[?#]/, 1)[0]?.split("/").pop() ?? "";
	return /^[0-9a-f]{16,64}$/i.test(segment) ? segment.toLowerCase() : null;
}
