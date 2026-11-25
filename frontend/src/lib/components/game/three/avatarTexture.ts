/**
 * @file avatarTexture.ts
 * @brief Baked-avatar textures for the 3D seats. Each seat builds its own
 * CanvasTexture so its UV frame offset steps independently, while the pixels
 * come from the shared bake cache (one bake per loadout hash).
 */

import { CanvasTexture, NearestFilter, SRGBColorSpace } from "three";
import { getBakeCache } from "$lib/avatar/bakeCache";
import { decodePng, toCanvas } from "$lib/avatar/browser";
import { defaultLoadout } from "$lib/avatar/defaultLoadout";
import type { PixelImage } from "$lib/avatar/pixels";
import { FRAME_COUNT, type Loadout } from "$lib/avatar/types";

/** The gray robot strip; bots are never customised. */
export const BOT_STRIP_PATH = "/assets/bot_animated_strip.png";

/**
 * Wrap a baked strip in a pixelated CanvasTexture. INFO: `repeat.x` spans
 * FRAME_COUNT cells, so `offset.x = frame / FRAME_COUNT` shows one frame.
 */
export function createAvatarTexture(img: PixelImage): CanvasTexture {
	const texture = new CanvasTexture(toCanvas(img));
	texture.colorSpace = SRGBColorSpace;
	texture.magFilter = NearestFilter;
	texture.minFilter = NearestFilter;
	texture.repeat.set(1 / FRAME_COUNT, 1);
	texture.offset.x = 0;
	texture.needsUpdate = true;
	return texture;
}

/**
 * What a seat's strip depends on, as a string. INFO: every game snapshot hands
 * a seat a brand-new player object, so an effect that read `player.loadout`
 * re-ran each turn and reloaded the strip; a string key only changes when the
 * rendered look does.
 */
export function avatarTextureKey(loadout: Loadout | null | undefined, isBot: boolean): string {
	return isBot ? "bot" : JSON.stringify(loadout ?? null);
}

/** The decoded robot sheet is one static asset; fetch and read it back once. */
let botStrip: Promise<PixelImage> | null = null;

function loadBotStrip(): Promise<PixelImage> {
	botStrip ??= decodePng(BOT_STRIP_PATH).catch((error: unknown) => {
		// WARN: a failed fetch must not be cached, or every bot stays blank.
		botStrip = null;
		throw error;
	});
	return botStrip;
}

/** Most looks held at once; a table seats four, the rest is churn from edits. */
export const SHARED_STRIP_LIMIT = 16;

/**
 * One uploaded strip per look. INFO: a clone shares the `Source`, so the GPU
 * upload and the canvas are made once while each seat keeps its own offset.
 * Every clone holds a lease; an evicted strip is disposed once its last lease
 * is released, so a seat that still renders one keeps its pixels.
 */
interface SharedStrip {
	promise: Promise<CanvasTexture>;
	shared: CanvasTexture | null;
	leases: number;
	evicted: boolean;
	released: boolean;
}

const sharedStrips = new Map<string, SharedStrip>();

/** Drop every shared strip. Tests only. */
export function resetAvatarTextureCache(): void {
	for (const entry of sharedStrips.values()) {
		entry.evicted = true;
		releaseEvictedStrip(entry);
	}
	sharedStrips.clear();
}

function releaseEvictedStrip(entry: SharedStrip): void {
	if (entry.released || !entry.evicted || entry.leases > 0) return;
	entry.released = true;
	entry.shared?.dispose();
}

function seatTexture(entry: SharedStrip, shared: CanvasTexture): CanvasTexture {
	const texture = shared.clone();
	// INFO: the shared source is flagged for upload already; a bare clone
	// has version 0 and would never be drawn.
	texture.version = shared.version;
	let leased = true;
	texture.addEventListener("dispose", () => {
		if (!leased) return;
		leased = false;
		entry.leases -= 1;
		releaseEvictedStrip(entry);
	});
	return texture;
}

function acquireStrip(key: string, build: () => Promise<CanvasTexture>): SharedStrip {
	const cached = sharedStrips.get(key);
	if (cached) {
		cached.leases += 1;
		return cached;
	}
	const entry: SharedStrip = {
		promise: build(),
		shared: null,
		leases: 1,
		evicted: false,
		released: false
	};
	entry.promise.catch(() => {
		// WARN: a failed build must not be cached, or the look stays blank.
		if (sharedStrips.get(key) === entry) sharedStrips.delete(key);
	});
	sharedStrips.set(key, entry);
	if (sharedStrips.size > SHARED_STRIP_LIMIT) {
		const oldestKey = sharedStrips.keys().next().value;
		if (oldestKey !== undefined) {
			const oldest = sharedStrips.get(oldestKey);
			sharedStrips.delete(oldestKey);
			if (oldest) {
				oldest.evicted = true;
				releaseEvictedStrip(oldest);
			}
		}
	}
	return entry;
}

async function bakeStrip(loadout: Loadout | null | undefined): Promise<CanvasTexture> {
	const cache = getBakeCache();
	try {
		const strip = await cache.get(loadout ?? defaultLoadout());
		return createAvatarTexture(strip.image);
	} catch {
		// WARN: the bake failed; the default look is the always-present fallback.
		const fallback = await cache.get(defaultLoadout());
		return createAvatarTexture(fallback.image);
	}
}

/**
 * The strip texture for one seat. Bots load the shared robot sheet; every
 * other loadout is baked, and a failed bake falls back to the default look
 * so a seat never renders blank. Seats with the same look share one canvas
 * and one GPU upload; each gets its own texture so frames step apart. The
 * seat disposes that texture, which releases its lease on the shared strip.
 */
export async function loadAvatarTexture(
	loadout: Loadout | null | undefined,
	isBot: boolean
): Promise<CanvasTexture> {
	const key = avatarTextureKey(loadout, isBot);
	const entry = acquireStrip(key, async () =>
		isBot ? createAvatarTexture(await loadBotStrip()) : bakeStrip(loadout)
	);
	try {
		const shared = await entry.promise;
		entry.shared = shared;
		return seatTexture(entry, shared);
	} catch (error) {
		entry.leases -= 1;
		releaseEvictedStrip(entry);
		throw error;
	}
}
