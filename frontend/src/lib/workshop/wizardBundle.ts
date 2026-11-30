/**
 * @file wizardBundle.ts
 * @brief Reads a chosen Workshop bundle for the upload wizard's preview.
 *
 * The preview is a hint for the author. It never decides whether the server
 * accepts the bundle: the same bytes go to the server untouched, and the
 * server's answer is final.
 */

/** Why the wizard could not read a bundle for its preview. */
export type WizardBundleErrorCode = "not_json" | "not_bundle" | "no_manifest" | "too_large";

/** The manifest limits the server applies to identity text. */
export const IDENTITY_LIMITS = {
	name: 48,
	summary: 140,
	description: 8000,
	credits: 80
} as const;

/** The bundle body cap the server enforces (`kMaxBundleBodyBytes`). */
export const MAX_BUNDLE_BYTES = 12 * 1024 * 1024;

/** At most this many gallery pictures reach a preview. */
export const MAX_GALLERY_PICTURES = 6;

/** The display fields the wizard previews and lets the author edit locally. */
export interface WizardIdentity {
	name: string;
	summary: string;
	description: string;
	credits: string;
}

/** One bundle file the wizard can preview as art. */
export interface WizardArtFile {
	path: string;
	bytes: Uint8Array;
}

/** Everything the wizard shows about a bundle before it is sent. */
export interface WizardBundlePreview {
	modId: string;
	version: string;
	localId: string;
	fileCount: number;
	bytes: number;
	identity: WizardIdentity;
	/** True when the manifest has no usable name or the bundle has no capsule. */
	needsIdentity: boolean;
	capsule: WizardArtFile | null;
	gallery: WizardArtFile[];
}

/** The outcome of reading one chosen file. */
export type WizardBundleResult =
	{ ok: true; preview: WizardBundlePreview } | { ok: false; code: WizardBundleErrorCode };

const CAPSULE_PATH = "workshop/capsule.png";
const GALLERY_PATH = /^workshop\/gallery\/\d{2}\.png$/;

function decodeBase64(text: string): Uint8Array | null {
	try {
		const binary = atob(text);
		const bytes = new Uint8Array(binary.length);
		for (let index = 0; index < binary.length; index += 1) {
			bytes[index] = binary.charCodeAt(index);
		}
		return bytes;
	} catch {
		return null;
	}
}

function decodeText(bytes: Uint8Array): string {
	if (typeof TextDecoder === "undefined") {
		let text = "";
		for (const byte of bytes) text += String.fromCharCode(byte);
		return text;
	}
	return new TextDecoder().decode(bytes);
}

function textOf(source: Record<string, unknown>, key: string): string {
	const value = source[key];
	return typeof value === "string" ? value.trim() : "";
}

function firstChars(text: string, max: number): string {
	return Array.from(text).slice(0, max).join("");
}

/**
 * @brief Reads `file` for the preview only.
 *
 * A failure names the reason in terms the wizard can translate. The wizard
 * blocks its next step on a failure; the file itself is kept, so a retry does
 * not ask the author to pick it again.
 */
export async function readBundlePreview(file: File): Promise<WizardBundleResult> {
	if (file.size > MAX_BUNDLE_BYTES) return { ok: false, code: "too_large" };

	let text: string;
	try {
		text = await file.text();
	} catch {
		return { ok: false, code: "not_json" };
	}

	let document: unknown;
	try {
		document = JSON.parse(text);
	} catch {
		return { ok: false, code: "not_json" };
	}
	if (typeof document !== "object" || document === null || Array.isArray(document)) {
		return { ok: false, code: "not_json" };
	}

	const bundle = document as Record<string, unknown>;
	const modId = textOf(bundle, "mod_id");
	const version = textOf(bundle, "version");
	const files = bundle.files;
	if (modId === "" || version === "" || !isPlainObject(files)) {
		return { ok: false, code: "not_bundle" };
	}

	const encoded = files["mod.json"];
	if (typeof encoded !== "string") return { ok: false, code: "no_manifest" };
	const manifestBytes = decodeBase64(encoded);
	if (!manifestBytes) return { ok: false, code: "no_manifest" };

	let manifest: unknown;
	try {
		manifest = JSON.parse(decodeText(manifestBytes));
	} catch {
		return { ok: false, code: "no_manifest" };
	}
	if (!isPlainObject(manifest) || !isPlainObject(manifest.mod)) {
		return { ok: false, code: "no_manifest" };
	}

	const mod = manifest.mod as Record<string, unknown>;
	const description = firstChars(textOf(mod, "description"), IDENTITY_LIMITS.description);
	const bundleName = firstChars(textOf(mod, "name"), IDENTITY_LIMITS.name);
	const identity: WizardIdentity = {
		name: bundleName,
		summary: firstChars(description, IDENTITY_LIMITS.summary),
		description,
		credits: firstChars(textOf(mod, "author"), IDENTITY_LIMITS.credits)
	};

	const paths = Object.keys(files);
	const capsulePath = paths.includes(CAPSULE_PATH) ? CAPSULE_PATH : null;
	const galleryPaths = paths
		.filter((path) => GALLERY_PATH.test(path))
		.sort()
		.slice(0, MAX_GALLERY_PICTURES);

	return {
		ok: true,
		preview: {
			modId,
			version,
			localId: textOf(mod, "identifier"),
			fileCount: paths.length,
			bytes: file.size,
			identity,
			needsIdentity: bundleName === "" || capsulePath === null,
			capsule: readArtFile(files, capsulePath),
			gallery: galleryPaths
				.map((path) => readArtFile(files, path))
				.filter((art): art is WizardArtFile => art !== null)
		}
	};
}

function isPlainObject(value: unknown): value is Record<string, unknown> {
	return typeof value === "object" && value !== null && !Array.isArray(value);
}

function readArtFile(files: Record<string, unknown>, path: string | null): WizardArtFile | null {
	if (path === null) return null;
	const encoded = files[path];
	if (typeof encoded !== "string") return null;
	const bytes = decodeBase64(encoded);
	return bytes === null ? null : { path, bytes };
}
