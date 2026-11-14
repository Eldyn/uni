/**
 * @file assetModels.ts
 * @brief Trusted, content-hash-keyed cache for mod glTF models.
 *
 * A model is fetched only from an allowed origin and only when a declared
 * hash (or the URL suffix) pins its bytes. The SHA-256 is checked before the
 * bytes reach the parser, and a parsed model is shared by every live entity
 * that uses the same content. Failures render nothing and are not cached.
 */

import { GLTFLoader } from "three/examples/jsm/loaders/GLTFLoader.js";
import type { AnimationClip, Object3D } from "three";
import { contentHashFromUrl, isVerifiableHash } from "../assetHash";
import { assetOrigin, isAllowedAssetUrl, normalizeHash, verifyAssetBytes } from "./assetTrust";

export interface LoadedModel {
	scene: Object3D;
	animations: AnimationClip[];
}

export interface ModelCacheOptions {
	origin?: () => string;
	fetchBytes?: (url: string) => Promise<ArrayBuffer>;
	parse?: (bytes: ArrayBuffer) => Promise<LoadedModel>;
}

async function fetchModelBytes(url: string): Promise<ArrayBuffer> {
	const response = await fetch(url, { credentials: "omit" });
	if (!response.ok) throw new Error("asset fetch failed");
	return response.arrayBuffer();
}

async function parseModelBytes(bytes: ArrayBuffer): Promise<LoadedModel> {
	const gltf = await new GLTFLoader().parseAsync(bytes, "");
	return { scene: gltf.scene, animations: gltf.animations };
}

export class TrustedModelCache {
	#models = new Map<string, LoadedModel>();
	#pending = new Map<string, Promise<LoadedModel | null>>();
	#origin: () => string;
	#fetchBytes: (url: string) => Promise<ArrayBuffer>;
	#parse: (bytes: ArrayBuffer) => Promise<LoadedModel>;

	constructor(options: ModelCacheOptions = {}) {
		this.#origin = options.origin ?? assetOrigin;
		this.#fetchBytes = options.fetchBytes ?? fetchModelBytes;
		this.#parse = options.parse ?? parseModelBytes;
	}

	get(url: string, hash?: string): Promise<LoadedModel | null> {
		const pin = hash !== undefined && isVerifiableHash(hash) ? hash : contentHashFromUrl(url);
		if (pin === null || !isAllowedAssetUrl(url, this.#origin())) {
			return Promise.resolve(null);
		}
		const key = normalizeHash(pin);
		const cached = this.#models.get(key);
		if (cached !== undefined) return Promise.resolve(cached);
		const pending = this.#pending.get(key);
		if (pending !== undefined) return pending;
		const request = this.#load(url, key).finally(() => this.#pending.delete(key));
		this.#pending.set(key, request);
		return request;
	}

	clear(): void {
		this.#models.clear();
	}

	async #load(url: string, key: string): Promise<LoadedModel | null> {
		try {
			const bytes = await this.#fetchBytes(url);
			if (!(await verifyAssetBytes(bytes, key))) return null;
			const model = await this.#parse(bytes);
			if (model.scene === undefined || model.scene === null) return null;
			this.#models.set(key, model);
			return model;
		} catch {
			return null;
		}
	}
}

export const assetModels = new TrustedModelCache();
