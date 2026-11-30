// The wizard's bundle preview and art hint checks: identity from mod.json,
// gallery order, PNG headers and the problems the author sees.

import { describe, expect, it } from "vitest";
import { IDENTITY_LIMITS, readBundlePreview } from "$lib/workshop/wizardBundle";
import {
	CAPSULE_RULE,
	GALLERY_RULE,
	MAX_ART_BYTES,
	inspectArt,
	inspectBundleArt,
	pngSize
} from "$lib/workshop/wizardArt";

function base64(text: string): string {
	const bytes = new TextEncoder().encode(text);
	let binary = "";
	for (const byte of bytes) binary += String.fromCharCode(byte);
	return btoa(binary);
}

function bundleFile(
	overrides: Record<string, unknown> = {},
	extraFiles: Record<string, string> = {}
): File {
	const manifest = {
		mod: {
			identifier: "cards",
			name: "Cards Deluxe",
			description: "Forty new cards.".repeat(20),
			author: "Eldyn"
		}
	};
	const body = {
		format_version: "1.0.0",
		mod_id: "eldyn:cards",
		version: "1.2.0",
		files: {
			"mod.json": base64(JSON.stringify(manifest)),
			...extraFiles
		},
		...overrides
	};
	return new File([JSON.stringify(body)], "pack.json", { type: "application/json" });
}

/** A PNG signature with the given IHDR size; enough for the header check. */
function pngHeader(width: number, height: number, length = 64): Uint8Array {
	const bytes = new Uint8Array(Math.max(24, length));
	bytes.set([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a], 0);
	const view = new DataView(bytes.buffer);
	view.setUint32(16, width);
	view.setUint32(20, height);
	return bytes;
}

describe("readBundlePreview", () => {
	it("reads the identity, the version and the size for the preview", async () => {
		const result = await readBundlePreview(bundleFile());

		expect(result.ok).toBe(true);
		if (!result.ok) return;
		expect(result.preview.modId).toBe("eldyn:cards");
		expect(result.preview.version).toBe("1.2.0");
		expect(result.preview.identity.name).toBe("Cards Deluxe");
		expect(result.preview.identity.credits).toBe("Eldyn");
		expect(Array.from(result.preview.identity.summary)).toHaveLength(IDENTITY_LIMITS.summary);
		expect(result.preview.identity.description.length).toBeLessThanOrEqual(
			IDENTITY_LIMITS.description
		);
		expect(result.preview.fileCount).toBe(1);
		expect(result.preview.needsIdentity).toBe(true);
	});

	it("keeps capsule and gallery art in path order", async () => {
		const files = {
			"workshop/gallery/02.png": base64("gallery-two"),
			"workshop/gallery/01.png": base64("gallery-one"),
			"workshop/capsule.png": base64("capsule")
		};
		const result = await readBundlePreview(bundleFile({}, files));

		expect(result.ok).toBe(true);
		if (!result.ok) return;
		expect(result.preview.capsule?.path).toBe("workshop/capsule.png");
		expect(result.preview.gallery.map((art) => art.path)).toEqual([
			"workshop/gallery/01.png",
			"workshop/gallery/02.png"
		]);
		expect(result.preview.needsIdentity).toBe(false);
	});

	it("rejects a file that is not JSON", async () => {
		const file = new File(["{not json"], "pack.json");
		await expect(readBundlePreview(file)).resolves.toEqual({ ok: false, code: "not_json" });
	});

	it("rejects JSON that is not a bundle", async () => {
		const file = new File([JSON.stringify({ hello: "world" })], "pack.json");
		await expect(readBundlePreview(file)).resolves.toEqual({ ok: false, code: "not_bundle" });
	});

	it("rejects a bundle without a readable mod.json", async () => {
		const result = await readBundlePreview(bundleFile({ files: {} }));
		expect(result).toEqual({ ok: false, code: "no_manifest" });
	});
});

describe("art checks", () => {
	it("reads a PNG header size and accepts the exact capsule size", () => {
		const bytes = pngHeader(CAPSULE_RULE.width, CAPSULE_RULE.height);
		expect(pngSize(bytes)).toEqual({ width: 160, height: 90 });
		const check = inspectArt({ path: CAPSULE_RULE.path, bytes });
		expect(check?.problems).toEqual([]);
		expect(check?.kind).toBe("capsule");
	});

	it("flags a wrong size, a non-PNG and an oversized file", () => {
		const wrong = inspectArt({
			path: GALLERY_RULE.path.replace("NN", "01"),
			bytes: pngHeader(10, 10)
		});
		expect(wrong?.problems).toEqual(["wrong_size"]);

		const notPng = inspectArt({ path: CAPSULE_RULE.path, bytes: new Uint8Array([1, 2, 3]) });
		expect(notPng?.problems).toEqual(["not_png"]);

		const tooLarge = inspectArt({
			path: CAPSULE_RULE.path,
			bytes: pngHeader(CAPSULE_RULE.width, CAPSULE_RULE.height, MAX_ART_BYTES + 1)
		});
		expect(tooLarge?.problems).toEqual(["too_large"]);
	});

	it("checks the capsule first, then the gallery", () => {
		const checks = inspectBundleArt({ path: CAPSULE_RULE.path, bytes: pngHeader(160, 90) }, [
			{ path: "workshop/gallery/01.png", bytes: pngHeader(320, 180) }
		]);
		expect(checks.map((check) => check.kind)).toEqual(["capsule", "gallery"]);
		expect(checks.every((check) => check.problems.length === 0)).toBe(true);
	});
});
