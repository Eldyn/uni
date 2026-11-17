/**
 * @file assetShaders.ts
 * @brief Trusted, content-hash-keyed cache for mod GLSL sources.
 *
 * A shader is fetched only from an allowed origin and only when a declared
 * hash (or the URL suffix) pins its bytes. The SHA-256 is checked before the
 * bytes are decoded, so an unverified source never reaches the GPU. The cache
 * keeps at most `storeFxBudget.maxShaders` sources and evicts the least
 * recently used. Eviction only drops the shared string: a mounted material
 * keeps its own copy, so a live card never breaks.
 */

import { contentHashFromUrl, isVerifiableHash } from "../assetHash";
import { storeFxBudget } from "$stores/fxBudget.svelte";
import { assetOrigin, isAllowedAssetUrl, normalizeHash, verifyAssetBytes } from "./assetTrust";

/** A held source plus the release hook, kept for API symmetry with models. */
export interface ShaderLease {
	source: string;
	release: () => void;
}

export interface ShaderCacheOptions {
	origin?: () => string;
	fetchBytes?: (url: string) => Promise<ArrayBuffer>;
	capacity?: number | (() => number);
}

const MIN_CAPACITY = 1;

async function fetchShaderBytes(url: string): Promise<ArrayBuffer> {
	const response = await fetch(url, { credentials: "omit" });
	if (!response.ok) throw new Error("asset fetch failed");
	return response.arrayBuffer();
}

export class TrustedShaderCache {
	#sources = new Map<string, string>();
	#pending = new Map<string, Promise<string | null>>();
	#origin: () => string;
	#fetchBytes: (url: string) => Promise<ArrayBuffer>;
	#capacity: () => number;

	constructor(options: ShaderCacheOptions = {}) {
		this.#origin = options.origin ?? assetOrigin;
		this.#fetchBytes = options.fetchBytes ?? fetchShaderBytes;
		const capacity = options.capacity ?? (() => storeFxBudget.maxShaders);
		this.#capacity = typeof capacity === "function" ? capacity : () => capacity;
	}

	async acquire(url: string, hash?: string): Promise<ShaderLease | null> {
		const key = this.#key(url, hash);
		if (key === null) return null;
		const source = await this.#source(url, key);
		if (source === null) return null;
		this.#evict();
		return { source, release: () => {} };
	}

	clear(): void {
		this.#sources.clear();
	}

	#key(url: string, hash?: string): string | null {
		const pin = hash !== undefined && isVerifiableHash(hash) ? hash : contentHashFromUrl(url);
		if (pin === null || !isAllowedAssetUrl(url, this.#origin())) return null;
		return normalizeHash(pin);
	}

	async #source(url: string, key: string): Promise<string | null> {
		const cached = this.#sources.get(key);
		if (cached !== undefined) {
			this.#sources.delete(key);
			this.#sources.set(key, cached);
			return cached;
		}
		const pending = this.#pending.get(key);
		if (pending !== undefined) return pending;
		const request = this.#load(url, key).finally(() => this.#pending.delete(key));
		this.#pending.set(key, request);
		return request;
	}

	async #load(url: string, key: string): Promise<string | null> {
		try {
			const bytes = await this.#fetchBytes(url);
			if (!(await verifyAssetBytes(bytes, key))) return null;
			const source = new TextDecoder("utf-8", { fatal: true }).decode(bytes);
			this.#sources.set(key, source);
			return source;
		} catch {
			return null;
		}
	}

	#evict(): void {
		const capacity = Math.max(MIN_CAPACITY, Math.floor(this.#capacity()));
		while (this.#sources.size > capacity) {
			const oldest = this.#sources.keys().next().value;
			if (oldest === undefined) return;
			this.#sources.delete(oldest);
		}
	}
}

export const assetShaders = new TrustedShaderCache();
