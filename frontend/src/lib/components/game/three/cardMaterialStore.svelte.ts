// One refcounted material variant per render state. Cards draw the same
// texture through the same flags, so a card takes a variant instead of its own
// material; three then keeps one program and one uniform set per variant
// instead of rebuilding a program per card. Threlte never owns these objects,
// so every site leases a variant and releases it on key change and teardown.
import { Color, DoubleSide, MeshBasicMaterial, type Texture } from "three";
import type { WebGLProgramParametersWithUniforms } from "three";

export type CardMaterialSite = "shadow" | "rim" | "face" | "art" | "layer" | "sprite";

export interface CardMaterialSpec {
	map?: Texture | null;
	alphaTest?: number;
	transparent?: boolean;
	depthTest?: boolean;
	depthWrite?: boolean;
	/** The face site's shader patch. Shared by every card, so it may not close
	 *  over per-card state. */
	patch?: (shader: WebGLProgramParametersWithUniforms) => void;
	programKey?: string;
}

/** The key tuple of each site, in the order the store serialises it. `page` and
 *  `texture` are object identity: two cards share a variant only when they draw
 *  the same texture object. */
export const cardMaterialParts = {
	shadow: (passesDepth: boolean, silhouette: object) => [passesDepth, silhouette] as const,
	rim: (silhouette: object) => [silhouette] as const,
	face: (page: object, transparent: boolean, depthTest: boolean, palette = "dark") =>
		[page, transparent, depthTest, palette] as const,
	art: (texture: object, transparent: boolean, depthTest: boolean) =>
		[texture, transparent, depthTest] as const,
	layer: (
		slot: string,
		page: object,
		transparent: boolean,
		alphaTest: number,
		depthWrite: boolean,
		depthTest: boolean
	) => [slot, page, transparent, alphaTest, depthWrite, depthTest] as const,
	sprite: (texture: object, transparent: boolean, depthTest: boolean) =>
		[texture, transparent, depthTest] as const
};

type KeyParts = readonly unknown[];

/** The fields a variant's material is built from, normalised. A cache hit must
 *  match them, or two cards would share a material built for another state. */
interface MaterialState {
	map: Texture | null;
	alphaTest: number;
	transparent: boolean;
	depthTest: boolean;
	depthWrite: boolean;
}

interface Variant {
	material: MeshBasicMaterial;
	refs: number;
	state: MaterialState;
}

function materialState(spec: CardMaterialSpec): MaterialState {
	return {
		map: spec.map ?? null,
		alphaTest: spec.alphaTest ?? 0,
		transparent: spec.transparent === true,
		depthTest: spec.depthTest !== false,
		depthWrite: spec.depthWrite ?? true
	};
}

function sameMaterialState(a: MaterialState, b: MaterialState): boolean {
	return (
		a.map === b.map &&
		a.alphaTest === b.alphaTest &&
		a.transparent === b.transparent &&
		a.depthTest === b.depthTest &&
		a.depthWrite === b.depthWrite
	);
}

const variants = new Map<string, Variant>();
const identityIds = new WeakMap<object, number>();
let nextIdentityId = 1;

/** Every mesh holds this until its acquire effect leases a variant, and again
 *  when the site releases its lease. Three reads `material.visible` in the
 *  warm-up render that precedes Svelte's effect flush, so a mesh must never
 *  hold `undefined`. One shared object, never disposed, no map to leak. */
export const fallbackCardMaterial = new MeshBasicMaterial({ visible: false });

function serialisePart(part: unknown): string {
	if (part === null || part === undefined) return "-";
	if (typeof part === "object" || typeof part === "function") {
		const object = part as object;
		let id = identityIds.get(object);
		if (id === undefined) {
			id = nextIdentityId;
			nextIdentityId += 1;
			identityIds.set(object, id);
		}
		return `#${id}`;
	}
	return String(part);
}

/** The store's map key for a site and its tuple. Identity survives a re-mount:
 *  the same texture object keeps its id for the life of the page. */
export function cardMaterialKey(site: CardMaterialSite, parts: KeyParts): string {
	return `${site}:${parts.map(serialisePart).join("|")}`;
}

function createMaterial(
	site: CardMaterialSite,
	spec: CardMaterialSpec,
	key: string
): MeshBasicMaterial {
	const state = materialState(spec);
	const material = new MeshBasicMaterial({
		color: new Color(1, 1, 1),
		opacity: 1,
		toneMapped: false,
		side: DoubleSide,
		vertexColors: true
	});
	// A debug label only: the draw probe's transition histogram reads it, and
	// three never puts a material name in a program key.
	material.name = key;
	material.map = state.map;
	material.alphaTest = state.alphaTest;
	material.transparent = state.transparent;
	material.depthTest = state.depthTest;
	material.depthWrite = state.depthWrite;
	if (site === "face" && spec.patch === undefined) {
		throw new Error("the face variant needs a shader patch");
	}
	if (spec.patch !== undefined) {
		material.onBeforeCompile = spec.patch;
		material.customProgramCacheKey = () => spec.programKey ?? "";
		material.needsUpdate = true;
	}
	return material;
}

/** Acquires the variant for `site` and `parts`, creating it on first use. */
export function getCardMaterial(
	site: CardMaterialSite,
	parts: KeyParts,
	spec: CardMaterialSpec
): MeshBasicMaterial {
	const key = cardMaterialKey(site, parts);
	const state = materialState(spec);
	const existing = variants.get(key);
	if (existing !== undefined) {
		if (import.meta.env.DEV && !sameMaterialState(existing.state, state)) {
			throw new Error(
				`card material ${key} was requested with a different spec than the one it was built from`
			);
		}
		existing.refs += 1;
		return existing.material;
	}
	const material = createMaterial(site, spec, key);
	variants.set(key, { material, refs: 1, state });
	return material;
}

/** Releases a lease. A zero count keeps the variant warm: the next card of the
 *  same state takes it back without a new program. */
export function releaseCardMaterial(site: CardMaterialSite, parts: KeyParts): void {
	const key = cardMaterialKey(site, parts);
	const variant = variants.get(key);
	if (variant === undefined) return;
	if (variant.refs === 0) {
		if (import.meta.env.DEV) throw new Error(`card material ${key} was released twice`);
		return;
	}
	variant.refs -= 1;
}

/** Live leases on a variant, for tests and diagnostics. */
export function cardMaterialRefCount(site: CardMaterialSite, parts: KeyParts): number {
	return variants.get(cardMaterialKey(site, parts))?.refs ?? 0;
}

/** Total live leases across the store, for tests and diagnostics. */
export function cardMaterialLeaseCount(): number {
	let total = 0;
	for (const variant of variants.values()) total += variant.refs;
	return total;
}

/** Disposes every variant and empties the store. A canvas unmount calls this
 *  before it drops its WebGL context. The store is global, so another canvas
 *  may still draw through a live lease: keep every variant warm until the last
 *  lease is gone, then let that canvas's reset free it. */
export function resetCardMaterialStore(): void {
	if (cardMaterialLeaseCount() > 0) return;
	for (const variant of variants.values()) variant.material.dispose();
	variants.clear();
}

/** Holds one site's lease for a component: an `acquire` with an unchanged key
 *  returns the same material, and any other key releases the previous one. */
export class CardMaterialHold {
	private site: CardMaterialSite | null = null;
	private key: string | null = null;
	private parts: KeyParts = [];

	acquire(site: CardMaterialSite, parts: KeyParts, spec: CardMaterialSpec): MeshBasicMaterial {
		const key = cardMaterialKey(site, parts);
		if (this.key === key) {
			const warm = variants.get(key);
			if (warm !== undefined) return warm.material;
		}
		this.release();
		this.site = site;
		this.key = key;
		this.parts = parts;
		return getCardMaterial(site, parts, spec);
	}

	release(): void {
		if (this.site === null) return;
		releaseCardMaterial(this.site, this.parts);
		this.site = null;
		this.key = null;
		this.parts = [];
	}
}
