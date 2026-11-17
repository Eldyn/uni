/**
 * @file assetModels.ts
 * @brief Trusted, content-hash-keyed cache for mod glTF models.
 *
 * A model is fetched only from an allowed origin and only when a declared
 * hash (or the URL suffix) pins its bytes. The SHA-256 is checked before the
 * bytes reach the parser, and a parsed model is shared by every live entity
 * that uses the same content. Failures render nothing and are not cached.
 *
 * Callers hold a lease for as long as a clone is alive. The cache keeps at
 * most `storeFxBudget.maxModels` idle models, evicting the least recently
 * used; a leased model is never evicted because its clone still shares the
 * geometry and materials. Eviction disposes the GPU resources.
 */

import { GLTFLoader } from "three/examples/jsm/loaders/GLTFLoader.js";
import type { AnimationClip, Material, Mesh, Object3D, SkinnedMesh, Texture } from "three";
import { contentHashFromUrl, isVerifiableHash } from "../assetHash";
import { storeFxBudget } from "$stores/fxBudget.svelte";
import { assetOrigin, isAllowedAssetUrl, normalizeHash, verifyAssetBytes } from "./assetTrust";

export interface LoadedModel {
	scene: Object3D;
	animations: AnimationClip[];
}

/** A held model plus the release hook that lets the cache evict it. */
export interface ModelLease {
	model: LoadedModel;
	release: () => void;
}

export interface ModelCacheOptions {
	origin?: () => string;
	fetchBytes?: (url: string) => Promise<ArrayBuffer>;
	parse?: (bytes: ArrayBuffer) => Promise<LoadedModel>;
	/** Live capacity; a getter reads the reactive budget on every eviction. */
	capacity?: number | (() => number);
}

interface CacheEntry {
	model: LoadedModel;
	leases: number;
}

const MIN_CAPACITY = 1;

async function fetchModelBytes(url: string): Promise<ArrayBuffer> {
	const response = await fetch(url, { credentials: "omit" });
	if (!response.ok) throw new Error("asset fetch failed");
	return response.arrayBuffer();
}

async function parseModelBytes(bytes: ArrayBuffer): Promise<LoadedModel> {
	const gltf = await new GLTFLoader().parseAsync(bytes, "");
	return { scene: gltf.scene, animations: gltf.animations };
}

function disposeMaterial(material: Material): void {
	for (const value of Object.values(material as unknown as Record<string, unknown>)) {
		const texture = value as Texture;
		if (texture !== null && typeof texture === "object" && texture.isTexture) {
			texture.dispose();
		}
	}
	material.dispose();
}

/** Frees GPU resources owned by one parsed model. Only safe with no clones
 *  alive: a clone shares the geometry, materials and textures. */
export function disposeModel(model: LoadedModel): void {
	model.scene.traverse((object) => {
		const mesh = object as Mesh;
		mesh.geometry?.dispose();
		if ((object as SkinnedMesh).isSkinnedMesh) {
			(object as SkinnedMesh).skeleton?.dispose();
		}
		if (mesh.material === undefined) return;
		const materials = Array.isArray(mesh.material) ? mesh.material : [mesh.material];
		for (const material of materials) disposeMaterial(material);
	});
}

export class TrustedModelCache {
	#models = new Map<string, CacheEntry>();
	#pending = new Map<string, Promise<CacheEntry | null>>();
	#origin: () => string;
	#fetchBytes: (url: string) => Promise<ArrayBuffer>;
	#parse: (bytes: ArrayBuffer) => Promise<LoadedModel>;
	#capacity: () => number;

	constructor(options: ModelCacheOptions = {}) {
		this.#origin = options.origin ?? assetOrigin;
		this.#fetchBytes = options.fetchBytes ?? fetchModelBytes;
		this.#parse = options.parse ?? parseModelBytes;
		const capacity = options.capacity ?? (() => storeFxBudget.maxModels);
		this.#capacity = typeof capacity === "function" ? capacity : () => capacity;
	}

	async acquire(url: string, hash?: string): Promise<ModelLease | null> {
		const key = this.#key(url, hash);
		if (key === null) return null;
		const entry = await this.#entry(url, key);
		if (entry === null) return null;
		entry.leases += 1;
		this.#evict();
		let released = false;
		return {
			model: entry.model,
			release: () => {
				if (released) return;
				released = true;
				this.#release(key, entry);
			}
		};
	}

	clear(): void {
		const entries = [...this.#models.values()];
		this.#models.clear();
		for (const entry of entries) {
			if (entry.leases === 0) disposeModel(entry.model);
		}
	}

	#key(url: string, hash?: string): string | null {
		const pin = hash !== undefined && isVerifiableHash(hash) ? hash : contentHashFromUrl(url);
		if (pin === null || !isAllowedAssetUrl(url, this.#origin())) return null;
		return normalizeHash(pin);
	}

	async #entry(url: string, key: string): Promise<CacheEntry | null> {
		const cached = this.#models.get(key);
		if (cached !== undefined) {
			this.#models.delete(key);
			this.#models.set(key, cached);
			return cached;
		}
		const pending = this.#pending.get(key);
		if (pending !== undefined) return pending;
		const request = this.#load(url, key).finally(() => this.#pending.delete(key));
		this.#pending.set(key, request);
		return request;
	}

	async #load(url: string, key: string): Promise<CacheEntry | null> {
		try {
			const bytes = await this.#fetchBytes(url);
			if (!(await verifyAssetBytes(bytes, key))) return null;
			const model = await this.#parse(bytes);
			if (model.scene === undefined || model.scene === null) return null;
			const entry: CacheEntry = { model, leases: 0 };
			this.#models.set(key, entry);
			return entry;
		} catch {
			return null;
		}
	}

	#release(key: string, entry: CacheEntry): void {
		entry.leases = Math.max(0, entry.leases - 1);
		if (this.#models.get(key) !== entry) {
			if (entry.leases === 0) disposeModel(entry.model);
			return;
		}
		this.#evict();
	}

	#evict(): void {
		let excess = this.#models.size - Math.max(MIN_CAPACITY, Math.floor(this.#capacity()));
		if (excess <= 0) return;
		for (const [key, entry] of this.#models) {
			if (excess <= 0) break;
			if (entry.leases > 0) continue;
			this.#models.delete(key);
			disposeModel(entry.model);
			excess -= 1;
		}
	}
}

export const assetModels = new TrustedModelCache();
