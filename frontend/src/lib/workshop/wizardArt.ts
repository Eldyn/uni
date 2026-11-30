/**
 * @file wizardArt.ts
 * @brief The client half of the upload wizard's art preview: the rules the
 * server enforces, and a cheap check of each picture's bytes and header.
 *
 * The check is a hint. The colours, the decode and the final verdict belong to
 * the server; the wizard shows the rules so the author knows them in advance.
 */

import type { WizardArtFile } from "$lib/workshop/wizardBundle";

/** One kind of bundle art and the exact size the server accepts. */
export interface ArtRule {
	path: string;
	width: number;
	height: number;
}

/** The capsule the browse card shows. */
export const CAPSULE_RULE: ArtRule = { path: "workshop/capsule.png", width: 160, height: 90 };

/** One gallery picture. */
export const GALLERY_RULE: ArtRule = { path: "workshop/gallery/NN.png", width: 320, height: 180 };

/** The per-file byte cap (`kMaxArtBytes`). */
export const MAX_ART_BYTES = 64 * 1024;

/** Why one picture fails the client's hint check. */
export type ArtProblem = "too_large" | "not_png" | "wrong_size";

/** The result of checking one picture's bytes and header. */
export interface ArtCheck {
	path: string;
	kind: "capsule" | "gallery";
	bytes: number;
	width: number | null;
	height: number | null;
	expectedWidth: number;
	expectedHeight: number;
	problems: ArtProblem[];
}

const PNG_SIGNATURE = [0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a];

/**
 * The width and height from a PNG's IHDR, or null when the bytes are not a
 * PNG with a readable header.
 */
export function pngSize(bytes: Uint8Array): { width: number; height: number } | null {
	if (bytes.length < 24) return null;
	for (let index = 0; index < PNG_SIGNATURE.length; index += 1) {
		if (bytes[index] !== PNG_SIGNATURE[index]) return null;
	}
	const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
	return { width: view.getUint32(16), height: view.getUint32(20) };
}

/** The rule a bundle path follows, or null for a path that is not art. */
export function ruleForPath(path: string): { kind: "capsule" | "gallery"; rule: ArtRule } | null {
	if (path === CAPSULE_RULE.path) return { kind: "capsule", rule: CAPSULE_RULE };
	if (/^workshop\/gallery\/\d{2}\.png$/.test(path)) return { kind: "gallery", rule: GALLERY_RULE };
	return null;
}

/** Checks one bundle picture against the size and header rules. */
export function inspectArt(art: WizardArtFile): ArtCheck | null {
	const match = ruleForPath(art.path);
	if (!match) return null;
	const size = pngSize(art.bytes);
	const problems: ArtProblem[] = [];
	if (art.bytes.byteLength > MAX_ART_BYTES) problems.push("too_large");
	if (!size) {
		problems.push("not_png");
	} else if (size.width !== match.rule.width || size.height !== match.rule.height) {
		problems.push("wrong_size");
	}
	return {
		path: art.path,
		kind: match.kind,
		bytes: art.bytes.byteLength,
		width: size?.width ?? null,
		height: size?.height ?? null,
		expectedWidth: match.rule.width,
		expectedHeight: match.rule.height,
		problems
	};
}

/** Checks every preview picture, capsule first and gallery in path order. */
export function inspectBundleArt(
	capsule: WizardArtFile | null,
	gallery: WizardArtFile[]
): ArtCheck[] {
	const checks: ArtCheck[] = [];
	const capsuleCheck = capsule ? inspectArt(capsule) : null;
	if (capsuleCheck) checks.push(capsuleCheck);
	for (const art of gallery) {
		const check = inspectArt(art);
		if (check) checks.push(check);
	}
	return checks;
}
