<!-- A single card, lying flat on the playmat plane (normal facing world +Y),
     sampled from the card face texture atlas as a single mesh with front/back
     UV remapping via onBeforeCompile. Turned cards and 3D flips display the
     card back or front based on gl_FrontFacing. Highlight rim overlay mesh
     remains as a separate layer above the card. -->
<script module lang="ts">
	import type { WebGLProgramParametersWithUniforms } from "three";
	import cardMeshUniforms from "$lib/shaders/cardMesh/uniforms.frag.glsl?raw";
	import cardMeshMapFragment from "$lib/shaders/cardMesh/mapFragment.frag.glsl?raw";
	import cardMeshGlint from "$lib/shaders/cardMesh/glint.frag.glsl?raw";
	import { CARD_ART_PX } from "./cardFaceAtlas";
	import { CARD_HEIGHT, CARD_WIDTH } from "./units";

	export const CARD_SHADER_PROGRAM_KEY = "CardMesh3D_AtlasShader";
	export const CARD_ALPHA_TEST = 0.5;

	// The atlas rects and the glint sweep live in the geometry, so two cards of
	// one render state compile and bind one program instead of one each.
	const CARD_FACE_ATTRIBUTES = `
attribute vec4 aUvRectFront;
attribute vec4 aUvRectBack;
attribute vec2 aGlint;

varying vec4 vUvRectFront;
varying vec4 vUvRectBack;
varying vec2 vGlint;
`;

	const CARD_FACE_VARYING_FEED = `#include <uv_vertex>
	vUvRectFront = aUvRectFront;
	vUvRectBack = aUvRectBack;
	vGlint = aGlint;`;

	export function patchCardShader(shader: WebGLProgramParametersWithUniforms) {
		shader.uniforms.uGlintAspect = { value: CARD_WIDTH / CARD_HEIGHT };
		shader.uniforms.uGlintPixels = { value: [CARD_ART_PX.width, CARD_ART_PX.height] };

		shader.vertexShader = CARD_FACE_ATTRIBUTES + shader.vertexShader;
		shader.vertexShader = shader.vertexShader.replace(
			"#include <uv_vertex>",
			CARD_FACE_VARYING_FEED
		);

		shader.fragmentShader = cardMeshUniforms + shader.fragmentShader;

		shader.fragmentShader = shader.fragmentShader.replace(
			"#include <map_pars_fragment>",
			"#include <map_pars_fragment>\n" + cardMeshGlint
		);

		shader.fragmentShader = shader.fragmentShader.replace(
			"#include <map_fragment>",
			cardMeshMapFragment
		);
	}
</script>

<script lang="ts">
	import { T, useTask } from "@threlte/core";
	import { onDestroy, untrack } from "svelte";
	import {
		Color,
		Vector4,
		type BufferGeometry,
		type MeshBasicMaterial,
		type Object3D,
		type ShaderMaterial
	} from "three";
	import {
		ensureCardAttributes,
		writeFaceRects,
		writeGlint,
		writeVertexColor
	} from "./cardPlaneAttributes";
	import {
		CardMaterialHold,
		cardMaterialParts,
		fallbackCardMaterial
	} from "./cardMaterialStore.svelte";
	import { freezeMatrix } from "./staticMatrix";
	import type { Card, CardType } from "$stores/game.svelte";
	import { loadSilhouette } from "./textures";
	import { CARD_HOVER_LIFT, CARD_HOVER_SCALE, computeValueFlipRad } from "./units";
	import { storeAnimation } from "$stores/animation.svelte";
	import { storeCardDefs } from "$stores/cardDefs.svelte";
	import {
		getFaceTexture,
		getAtlasPage,
		getLayerTexture,
		ATLAS_PAGE_VERSION,
		cardFaceKeyFor,
		faceKeyForOverride,
		entryWithOverride
	} from "./cardFaceAtlas";
	import { resolveFace, type ResolvedFace } from "./faceResolution";
	import { composeCardFace, type CompositorLookups } from "./faceCompositor";
	import { reportCompositorDiagnostics } from "./compositorDiagnostics";
	import { renderedFaceFromComposed } from "./renderedFace";
	import { assetTextures, contentHashFromUrl } from "./assetTextures";
	import { contributionSpritePlanes } from "./contributionSprites";
	import {
		CARD_BG_Z,
		CARD_ART_Z,
		CARD_VALUE_Z,
		CARD_BORDER_Z,
		CARD_HIGHLIGHT_Z
	} from "./cardLayerDepth";
	import { assetOrigin, isAllowedAssetUrl } from "./assetTrust";
	import { assetShaders, type ShaderLease } from "./assetShaders";
	import { createCardShaderMaterial, updateCardShaderFrame } from "./cardShaderMaterial";
	import { shaderFailed } from "$components/game/fx/modShader";
	import { storeMaterialEffect } from "$stores/materialEffect.svelte";
	import AtlasLayerMesh from "./AtlasLayerMesh.svelte";
	import CardSpritePlane from "./CardSpritePlane.svelte";
	import { CARD_COLOR_MAP } from "$lib/palette";
	import { storePresentation } from "$stores/presentation.svelte";
	import { storeAffliction } from "$stores/affliction.svelte";
	import { useCosmeticView } from "$lib/cosmetics/cosmeticView.svelte";
	import { isDragged } from "./renderOrder";

	let {
		card,
		turned = false,
		position = [0, 0, 0],
		spinDeg = 0,
		flipDeg = 0,
		flipAxis = "x",
		scale = 1,
		onclick,
		onpointerdown,
		oncontextmenu,
		hovered = false,
		instant = false,
		hoverPush = [0, 0],
		liftT = 0,
		dragT = 0,
		pushX = 0,
		opacity = 1,
		dimmed = false,
		brightness = 1,
		renderOrder = 0,
		wildColor,
		hoverSpinDeg = 0,
		shadow,
		highlight,
		glint = false,
		holdLifted = false,
		layerDepthFactor = 1
	}: {
		card: Card;
		turned?: boolean;
		position?: [number, number, number];
		/** Draw order / renderOrder for Three.js depth sorting. Defaults to 0. */
		renderOrder?: number;
		/** The owner's parked held-draw card: lift it clear of the discard/draw
		 *  piles. Like a dragged card it joins the transparent pass with its
		 *  depth test off — it hovers at DRAW_HOVER_LIFT (0.5), below the discard
		 *  stack (up to ~0.75) and the draw-pile base (0.6), so a depth-tested
		 *  opaque card is simply hidden behind whichever pile is taller. */
		holdLifted?: boolean;
		/** Rotation around the vertical (world Y) axis, in degrees. */
		spinDeg?: number;
		/** Rotation about a horizontal or vertical axis — a genuine edge-on
		 *  flip, independent of spinDeg. */
		flipDeg?: number;
		/** Flip axis: "x" (vertical flip / end-over-end) or "y" (horizontal flip / page-turn). */
		flipAxis?: "x" | "y";
		scale?: number;
		/** Bubbles up from any of this card's meshes via @threlte/extras interactivity. */
		onclick?: (event: unknown) => void;
		onpointerdown?: (event: unknown) => void;
		/** Right-click (and touch long-press pointerdown, handled by the owner) —
		 *  opens the card detail popover. */
		oncontextmenu?: (event: unknown) => void;
		/** Lifts and nudges the card clear of its overlapping neighbors. Driven by
		 *  the owner (LocalHand3D picks the hovered card from its own tiled hit
		 *  zones) rather than by this card's own geometry, whose visible sliver is
		 *  far too thin to aim at once the row overlaps. */
		hovered?: boolean;
		/** Skips the lift/scale lerp and snaps straight to the hovered target pose.
		 *  A touch pick is a discrete decision, not a pointer resting over the
		 *  card — animating it left a window, while the lift ramped up from zero,
		 *  where an overlapping neighbor still won the depth test and briefly
		 *  covered the just-picked card. */
		instant?: boolean;
		/** [x, z] world-space push applied at full hover, on top of the vertical
		 *  lift (which alone already wins the depth test against overlapping
		 *  neighbors in this top-down ortho view). */
		hoverPush?: [number, number];
		/** Lift factor (0 = resting in hand/pile, 1 = fully lifted on hover),
		 *  driven externally by CardRegistry.tick(). */
		liftT?: number;
		/** Drag factor (0 = resting/hover, 1 = fully lifted during DnD). */
		dragT?: number;
		/** World-space X offset the neighbors of an active card ease toward to
		 *  make room for it (LocalHand3D's neighborPushEm) — driven externally
		 *  by CardRegistry.tick(). */
		pushX?: number;
		/** Fades the whole card out — the local hand ramps this down at the row's
		 *  ends so a scrollable hand dissolves at its edges instead of being cut
		 *  off mid-card. */
		opacity?: number;
		/** Darkens the card's own texture tint instead of fading it out — used
		 *  for opponents outside their turn, where the card must stay opaque
		 *  and readable, just dimmer, rather than turning see-through. */
		dimmed?: boolean;
		/** Ambient brightness multiplier (0 to 1). Defaults to 1. Used for inter-card ambient occlusion. */
		brightness?: number;
		/** The color a wild was turned into. A wild's own `type` is "white" —
		 *  the absence of a color — so without this it stays untinted, which is
		 *  correct for one sitting in a hand and wrong for one lying on the pile
		 *  under a color that has already been chosen for it. */
		wildColor?: CardType;
		/** Extra spin (degrees) ramped in on top of `spinDeg` as the card lifts,
		 *  same liftT tween as hoverPush — the local hand uses this to angle the
		 *  hovered/selected card a little toward the discard pile, like it's
		 *  already being aimed at where it's about to land. */
		hoverSpinDeg?: number;
		/** Drop shadow, nested inside this card's own group so it inherits the
		 *  same lift/push/spin/scale tween instead of tracking it from outside
		 *  (which only ever manages to copy the translation, not the rotation).
		 *  Offsets are in the group's local, pre-flatten space: `offsetX` shifts
		 *  along the card's own width axis, `dropZ` sinks it behind the card's
		 *  own layer stack. */
		shadow?: {
			texture: import("three").Texture;
			offsetX: number;
			dropZ: number;
			opacity: number;
			/** Uniform scale of the shadow silhouette relative to the card.
			 *  >1 peeks a thin rim past every edge (a contact shadow that grounds
			 *  the card); the default 1 relies on `offsetX` alone for a
			 *  directional drop shadow. */
			scale?: number;
		};
		/** Colored rim drawn just under the card, nested in this card's own group
		 *  so it inherits the exact same lift/push/spin/scale tween instead of a
		 *  sibling component computing its own approximate copy of that pose —
		 *  the same desync the shadow used to have before it moved in here. */
		highlight?: {
			color?: string;
			pulse?: boolean;
		};
		/** Sweeping shine marking a card the local player can play right now. */
		glint?: boolean;
		/** Scales the card's internal layer offsets. DiscardPile3D passes a factor
		 *  derived from the compressed pile step so this card's deepest layer
		 *  stays below the next card's base; every other owner leaves it at 1. */
		layerDepthFactor?: number;
	} = $props();

	// Texture tint for a card that is not its owner's turn. Kept deliberately
	// low so the difference between "your/their turn" and "waiting" reads at a
	// glance — hands (local row and opponent rings alike) all dim through here.
	const DIM_FACTOR = 0.3;
	// Dimming eases rather than snaps. A drawn card is seeded already dimmed
	// (the turn has usually advanced by the time the draw lands), and applying
	// that tint on the first frame made every draw appear dark for its whole
	// flight. It now leaves the (bright) draw pile bright and fades to its
	// dimmed state — the same fade covers a hand dimming as the turn moves on.
	const DIM_FADE_S = 0.22;
	let dimT = $state(0);
	useTask((delta) => {
		const target = dimmed ? 1 : 0;
		if (dimT === target) return;
		const step = delta / DIM_FADE_S;
		dimT = target > dimT ? Math.min(target, dimT + step) : Math.max(target, dimT - step);
	});

	// Highlight rim: how far it reaches past the card's own edge, and its
	// breathing opacity when marking the "tap here" confirm target.
	const HIGHLIGHT_RIM_GROWTH = 0.14;
	const HIGHLIGHT_BASE_OPACITY = 0.95;
	const HIGHLIGHT_PULSE_DEPTH = 0.35;
	const HIGHLIGHT_PULSE_SPEED = 3.4;

	// Resolve `kind -> face` through the defs table when the card was parsed
	// before the table arrived (defs can lag a reconnect snapshot). `digest` is
	// read so a late table populates the face reactively.
	let resolvedFace = $derived.by(() => {
		void storeCardDefs.digest;
		if (card.face) return card.face;
		return card.kind ? storeCardDefs.lookupByStringId(card.kind)?.face : undefined;
	});

	// Active `face.override` for this card, if a presentation installed one
	//. Reading through the store is reactive, so activating or
	// expiring the affliction re-resolves the face. UV/texture only — no
	// material params or shaders.
	let cardOverride = $derived(storeAffliction.override(String(card.id)));
	const cosmeticView = useCosmeticView();

	// The equipped cosmetics join the face key, so changing either skin allocates
	// fresh atlas slots (filled by Scene3D's re-preload).
	let faceSkinId = $derived(cosmeticView.look.card_face);
	let backSkinId = $derived(cosmeticView.look.card_back);
	// Compose this card's live state against the defs kind. `digest` and
	// `cacheGeneration` are dependencies: a late or replaced defs table must
	// recompose, and the compositor's own cache keys on the generation.
	const compositorLookups: CompositorLookups = {
		member: (memberId) => storeCardDefs.lookupMember(memberId),
		property: (propertyId) => storeCardDefs.lookupProperty(propertyId)
	};
	let composedFace = $derived.by(() => {
		const kindId = card.kind;
		if (!kindId) return undefined;
		const kindDef = storeCardDefs.lookupByStringId(kindId);
		if (!kindDef) return undefined;
		return composeCardFace({
			kind: kindId,
			kindDef,
			members: card.members,
			properties: card.properties,
			defsGeneration: storeCardDefs.digest ?? storeCardDefs.cacheGeneration,
			tier: storePresentation.tier,
			lookups: compositorLookups
		});
	});

	// The atlas bakes the base face only; composition tints the material and
	// draws its sprites as separate planes, so a member or property change must
	// not evict the slot. A face/art change already changes this key.
	let baseFrontKey = $derived(
		cardFaceKeyFor({ ...card, face: resolvedFace }, wildColor, false, faceSkinId, backSkinId)
	);

	let frontEntry = $derived(
		entryWithOverride(getFaceTexture(faceKeyForOverride(baseFrontKey, cardOverride)), cardOverride)
	);
	let backEntry = $derived(
		getFaceTexture(cardFaceKeyFor(card, wildColor, true, faceSkinId, backSkinId))
	);

	let activeFront = $derived(turned ? backEntry : frontEntry);
	let activeBack = $derived(turned ? frontEntry : backEntry);

	// A bad `when`, an unresolvable property or a same-band conflict drops a
	// contribution silently; report it once per composition in development.
	// The messages come from `defs`, never from card state.
	$effect(() => {
		if (!import.meta.env.DEV) return;
		const composed = composedFace;
		if (!composed) return;
		reportCompositorDiagnostics(composed.kind, composed.diagnostics);
	});

	// Mod face composition: resolve the defs face to a plan and, when
	// it carries art, stack the layer planes around the art instead of the
	// single baked composite. A composition with no winning contribution
	// keeps the existing resolution path byte-for-byte.
	// The plan is a pure function of the composed face and the resolved face, so
	// it is keyed on the `card` object and reused for every pose-only frame.
	let facePlan = $derived.by(() => {
		if (composedFace && composedFace.layers.length > 0) return composedFace.face;
		return resolveFace(resolvedFace as ResolvedFace | undefined, storePresentation.tier);
	});
	let artTexture = $derived.by(() => {
		const art = facePlan.art;
		if (!art) return null;
		return art.source === "asset"
			? assetTextures.getImage(art.hash, art.url)
			: assetTextures.getGlyph(art.glyph);
	});
	let layerKey = $derived(faceKeyForOverride(baseFrontKey, cardOverride));
	let valueLayerEntry = $derived.by(() => {
		void ATLAS_PAGE_VERSION.value;
		return getLayerTexture("value", layerKey);
	});
	let borderLayerEntry = $derived.by(() => {
		void ATLAS_PAGE_VERSION.value;
		return getLayerTexture("border", layerKey);
	});
	let backgroundLayerEntry = $derived.by(() => {
		void ATLAS_PAGE_VERSION.value;
		return getLayerTexture("background", layerKey);
	});
	// A winning contribution tint replaces the baked colour for the body and
	// value/border layers. With no tint this is exactly the old lookup.
	let renderedFace = $derived(renderedFaceFromComposed(composedFace, facePlan.color ?? card.type));

	// One mod shader per card: the topmost resolved contribution. The source is
	// fetched only from a trusted, hash-pinned URL; a stale or failed hash
	// leaves the atlas face in place.
	const shaderCardId = String(card.id);
	let shaderMaterial = $state<ShaderMaterial>();
	let shaderLease: ShaderLease | null = null;
	let mountedShaderIdentity = "";
	let shaderAge = 0;
	let shaderTime = 0;

	function releaseCardShader(): void {
		if (shaderMaterial !== undefined) {
			storeMaterialEffect.unregister(shaderCardId);
			shaderMaterial.dispose();
			shaderMaterial = undefined;
		}
		shaderLease?.release();
		shaderLease = null;
	}

	$effect(() => {
		const shader = renderedFace.shader;
		if (shader === undefined) {
			if (mountedShaderIdentity !== "") {
				mountedShaderIdentity = "";
				releaseCardShader();
			}
			return;
		}
		const identity = `${shader.url}#${shader.hash ?? ""}`;
		if (identity === mountedShaderIdentity && shaderMaterial !== undefined) return;
		const hash = shader.hash ?? shader.url;
		if (shaderFailed(hash)) {
			mountedShaderIdentity = identity;
			releaseCardShader();
			return;
		}
		const faceTexture = atlasTexture;
		if (!faceTexture) return;
		mountedShaderIdentity = identity;
		releaseCardShader();
		shaderAge = 0;
		const baseParams = shader.params;
		let cancelled = false;
		assetShaders.acquire(shader.url, shader.hash).then((lease) => {
			if (cancelled || lease === null) return;
			shaderLease = lease;
			shaderMaterial = createCardShaderMaterial({
				source: lease.source,
				hash,
				face: faceTexture,
				params: baseParams
			});
			storeMaterialEffect.register(shaderCardId, baseParams);
		});
		return () => {
			cancelled = true;
		};
	});

	onDestroy(releaseCardShader);

	let bgColor = $derived(renderedFace.color);
	// INFO: mirror `bakeSlot`'s tint rule — a wild lying under a chosen colour
	//       tints its value/border (background stays the card's own colour).
	//       `meshScale` is only the dim/brightness multiplier, so multiply it in.
	// The tints stay number triples rather than shared `Color` instances: a
	// derived object written in place would keep its identity, and the effects
	// that read it would never run again (the dim fade would freeze).
	const layerTintScratch = new Color();
	const backgroundTintScratch = new Color();
	let layerTint = $derived.by(() => {
		layerTintScratch.set(wildColor ? (CARD_COLOR_MAP[wildColor] ?? "#ffffff") : renderedFace.color);
		return [layerTintScratch.r, layerTintScratch.g, layerTintScratch.b] as [number, number, number];
	});
	let layerColor = $derived.by(() => {
		const [r, g, b] = layerTint;
		return [r * meshScale, g * meshScale, b * meshScale] as [number, number, number];
	});
	let backgroundLayerColor = $derived.by(() => {
		backgroundTintScratch.set(bgColor);
		return [
			backgroundTintScratch.r * meshScale,
			backgroundTintScratch.g * meshScale,
			backgroundTintScratch.b * meshScale
		] as [number, number, number];
	});

	const ART_INNER_MARGIN = 0.12;

	// Every layer rides on the card's own factor: a pile card compresses its
	// stack step below the fixed offsets, so all of them (sprites and the inset
	// and overlay planes included) must shrink together.
	let bgZ = $derived(CARD_BG_Z * layerDepthFactor);
	let artZ = $derived(CARD_ART_Z * layerDepthFactor);
	let valueZ = $derived(CARD_VALUE_Z * layerDepthFactor);
	let borderZ = $derived(CARD_BORDER_Z * layerDepthFactor);
	let highlightDropZ = $derived(CARD_HIGHLIGHT_Z * layerDepthFactor);

	// One plane per winning contribution sprite, stacked between the art and
	// the value layer. Until the sprite contract publishes URLs this is empty.
	let spritePlanes = $derived(contributionSpritePlanes(composedFace, artZ, valueZ));

	function spriteTexture(url: string) {
		if (!isAllowedAssetUrl(url, assetOrigin())) return null;
		const hash = contentHashFromUrl(url);
		try {
			return assetTextures.getImage(hash ?? url, url);
		} catch {
			return null;
		}
	}
	let artTarget = $derived.by(() =>
		facePlan.art_mode === "replace" || facePlan.art_mode === "overlay"
			? { w: CARD_WIDTH, h: CARD_HEIGHT }
			: {
					w: CARD_WIDTH * (1 - 2 * ART_INNER_MARGIN),
					h: CARD_HEIGHT * (1 - 2 * ART_INNER_MARGIN)
				}
	);
	let artScale = $state<[number, number]>([1, 1]);
	useTask(() => {
		const image = artTexture?.image as { width?: number; height?: number } | undefined;
		if (!image?.width || !image?.height) return;
		const aspect = image.width / image.height;
		const targetAspect = artTarget.w / artTarget.h;
		let sx = 1;
		let sy = 1;
		// INFO: `cover` is approximated as `contain` for  — a true cover
		//       crop needs a per-card UV transform to avoid overflowing the card.
		if (facePlan.art_fit === "contain" || facePlan.art_fit === "cover") {
			if (aspect > targetAspect) sy = targetAspect / aspect;
			else sx = aspect / targetAspect;
		}
		if (artScale[0] !== sx || artScale[1] !== sy) artScale = [sx, sy];
	});

	let atlasPageVersion = $derived(ATLAS_PAGE_VERSION.value);
	let atlasTexture = $derived.by(() => {
		void atlasPageVersion;
		return getAtlasPage(activeFront.page);
	});
	let meshScale = $derived((1 + (DIM_FACTOR - 1) * dimT) * brightness);
	const meshWhite = new Color();

	useTask((delta) => {
		const material = shaderMaterial;
		if (material === undefined) return;
		shaderTime += delta;
		shaderAge += delta;
		const faceTexture = atlasTexture;
		if (faceTexture) material.uniforms.uFace.value = faceTexture;
		const params = storeMaterialEffect.paramsFor(shaderCardId);
		updateCardShaderFrame(material, {
			uTime: shaderTime,
			uDelta: delta,
			uAge: shaderAge,
			uActiveColor: layerTint,
			...(params === undefined ? {} : { params }),
			tint: [meshScale, meshScale, meshScale],
			opacity,
			faceRect: {
				x: activeFront.u0,
				y: activeFront.v0,
				z: activeFront.u1 - activeFront.u0,
				w: activeFront.v1 - activeFront.v0
			},
			turned
		});
	});

	// Three.js draws opaque objects before transparent ones and only applies
	// renderOrder within a pass, so a dragged card must join the transparent
	// pass for its `dragged` tier to beat the transparent opponent-seat sprites.
	// Non-dragged cards stay opaque (unchanged pass, unchanged ordering).

	// Joining that pass is also why the dragged face turns its depth test OFF
	// (see the face material below): its DRAG_LIFT (0.5) sits below the discard
	// pile's own stack height (up to MAX_DISCARD_HEIGHT 0.6) and the draw pile's
	// base (0.6), so against the already-drawn opaque pile cards a depth-tested
	// dragged card is simply hidden behind any pile taller than its lift.
	// Skipping the test while dragging is what makes the `dragged` tier
	// actually mean "on top".
	let dragging = $derived(isDragged(dragT));
	// The held draw needs the same escape as a dragged card: skip the opaque
	// depth pass so it renders on top of both piles.
	let passesDepth = $derived(!dragging && !holdLifted);

	// A shader face replaces the atlas face, so it must follow the same pass,
	// depth and fade rules as that branch instead of always drawing transparent.
	$effect(() => {
		const material = shaderMaterial;
		if (material === undefined) return;
		material.transparent = dragging || holdLifted || opacity < 1;
		material.depthTest = passesDepth;
		material.depthWrite = true;
	});

	let totalSpinDeg = $derived(spinDeg + hoverSpinDeg);
	let spinRad = $derived((totalSpinDeg * Math.PI) / 180);
	let flipRad = $derived((flipDeg * Math.PI) / 180);

	// DnD card scale: scales up to 1.2x ONLY when dragged in DnD
	const DRAG_SCALE = 1.2;
	let animatedScale = $derived(
		scale * (1 + (CARD_HOVER_SCALE - 1) * liftT * (1 - dragT) + (DRAG_SCALE - 1) * dragT)
	);
	let cardDimension = $derived(Math.max(CARD_WIDTH, CARD_HEIGHT) / 2);
	let flipLift = $derived(Math.abs(Math.sin(flipRad)) * cardDimension * animatedScale);
	// Flips the card by 180° when rotation is upside down (|angle| > 90°),
	// keeping values like 6 vs 9 legible without breaking rectangular geometry.
	let valueFlipRad = $derived(
		computeValueFlipRad(totalSpinDeg, storeAnimation.alwaysUprightValues)
	);

	let animatedPosition = $derived<[number, number, number]>([
		position[0] + hoverPush[0] * liftT + pushX,
		position[1] + (hovered ? CARD_HOVER_LIFT * liftT : 0) + flipLift,
		position[2] + hoverPush[1] * liftT
	]);

	// Perspective projection (larger and more distant shadow) ONLY applies to DnD (dragT)
	let shadowExtraOffset = $derived(0.12 * dragT);
	let shadowScale = $derived((shadow?.scale ?? 1) * (1 + 0.15 * dragT));
	// `offsetX` is a local offset (a fraction of the card's own width), so it is
	// NOT divided by animatedScale: the group's scale turns it into a world
	// offset that grows/shrinks with the card. Dividing it out pins the shadow
	// to a fixed world distance instead, which on a small card — an opponent's
	// ring fan on portrait is only ~0.25x — leaves it hanging a third of a
	// card-width off its own edge. `dropZ` (clears the card's fixed layer
	// z-steps) and the drag extra (a deliberate world-space perspective
	// displacement) stay world-fixed and keep the division.
	let shadowPosition = $derived<[number, number, number]>(
		shadow
			? [
					-shadow.offsetX - shadowExtraOffset / animatedScale,
					0,
					(-shadow.dropZ - shadowExtraOffset - flipLift) / animatedScale
				]
			: [0, 0, 0]
	);

	let highlightElapsed = $state(0);
	useTask((delta) => {
		if (!highlight?.pulse) return;
		highlightElapsed += delta;
	});
	let highlightOpacity = $derived(
		highlight?.pulse
			? HIGHLIGHT_BASE_OPACITY -
					HIGHLIGHT_PULSE_DEPTH * (0.5 - Math.cos(highlightElapsed * HIGHLIGHT_PULSE_SPEED) / 2)
			: HIGHLIGHT_BASE_OPACITY
	);

	let highlightTexture = $state<import("three").Texture | null>(null);

	// INFO: every object of this card has `matrixAutoUpdate` off, so three skips
	//       the per-frame compose and world multiply for a card that is not
	//       moving. Each value that feeds a position, rotation or scale below —
	//       or adds or drops an object — must be read in this effect, else that
	//       object keeps a stale matrix.
	let cardRoot = $state<Object3D>();
	const cardUserData = $derived({ cardId: String(card.id) });
	let matricesStale = true;
	$effect(() => {
		void [
			cardRoot,
			animatedPosition,
			animatedScale,
			spinRad,
			flipRad,
			flipAxis,
			valueFlipRad,
			shadow,
			shadowPosition,
			shadowScale,
			highlight,
			highlightTexture,
			facePlan,
			artScale,
			turned,
			shaderMaterial,
			spritePlanes,
			layerDepthFactor
		];
		matricesStale = true;
	});
	useTask(() => {
		if (!matricesStale || !cardRoot) return;
		matricesStale = false;
		cardRoot.traverse(freezeMatrix);
	});

	$effect(() => {
		let cancelled = false;
		loadSilhouette("/assets/cards/background.png").then((t) => {
			if (!cancelled) highlightTexture = t;
		});
		return () => {
			cancelled = true;
		};
	});

	// The line crosses the card for the first 60% of the cycle, then rests off
	// the far corner. A small per-card phase offset keeps a row of playable
	// cards from sweeping in perfect lockstep. Both values ride in `aGlint`.
	const GLINT_SWEEP_SECONDS = 2.6;
	const GLINT_SEED_PHASE_STEP = 0.37;
	let glintStrength = $state(0);
	let glintPhase = $state(untrack(() => ((card.id * GLINT_SEED_PHASE_STEP) % 1) * 0.25));
	useTask((delta) => {
		const active = glint && storeAnimation.enabled && !dragging && !turned;
		glintStrength = active ? 1 : 0;
		if (!active) return;
		const cycle = glintPhase + delta / GLINT_SWEEP_SECONDS;
		glintPhase = cycle - Math.floor(cycle);
	});

	let faceGeometry = $state<BufferGeometry>();
	const frontRect = new Vector4();
	const backRect = new Vector4();

	function atlasRect(
		entry: { u0: number; v0: number; u1: number; v1: number },
		target: Vector4
	): Vector4 {
		return target.set(entry.u0, entry.v0, entry.u1 - entry.u0, entry.v1 - entry.v0);
	}

	// One face material per render state: the atlas page, the pass and the
	// depth test pick the variant, and this card's rects, tint and glint ride in
	// its own geometry. A mod shader draws the face instead, so the card holds
	// no face lease while one is mounted.
	const faceHold = new CardMaterialHold();
	let faceMaterial = $state.raw<MeshBasicMaterial>(fallbackCardMaterial);
	$effect(() => {
		if (shaderMaterial !== undefined) {
			faceHold.release();
			faceMaterial = fallbackCardMaterial;
			return;
		}
		const texture = atlasTexture;
		const transparent = dragging || holdLifted;
		const depthTest = passesDepth;
		faceMaterial = faceHold.acquire(
			"face",
			cardMaterialParts.face(texture, transparent, depthTest),
			{
				map: texture,
				alphaTest: CARD_ALPHA_TEST,
				transparent,
				depthTest,
				depthWrite: true,
				patch: patchCardShader,
				programKey: CARD_SHADER_PROGRAM_KEY
			}
		);
	});
	onDestroy(() => faceHold.release());

	// Two effects, because the two attribute groups change on different
	// schedules: a face rect moves only when the card's face does, while the
	// colour moves on every frame of a dim fade. One effect would rewrite both
	// rects for every colour step — three uploads where one will do.
	$effect(() => {
		const geometry = faceGeometry;
		const front = atlasRect(activeFront, frontRect);
		const back = atlasRect(activeBack, backRect);
		if (!geometry) return;
		ensureCardAttributes(geometry, { faceRect: true, glint: true });
		writeFaceRects(geometry, front, back);
	});

	$effect(() => {
		const geometry = faceGeometry;
		const scale = meshScale;
		if (!geometry) return;
		ensureCardAttributes(geometry, { faceRect: true, glint: true });
		meshWhite.setScalar(scale);
		writeVertexColor(geometry, meshWhite, 1);
	});

	$effect(() => {
		const geometry = faceGeometry;
		const strength = glintStrength;
		const phase = glintPhase;
		if (!geometry) return;
		ensureCardAttributes(geometry, { glint: true });
		writeGlint(geometry, phase, strength);
	});

	// Shadow and rim draw the same silhouette through the same flags for every
	// card, so each takes one shared variant and carries its own fade in `color`.
	const BLACK = new Color(0, 0, 0);
	const rimColor = new Color();
	const shadowHold = new CardMaterialHold();
	const rimHold = new CardMaterialHold();
	let shadowMaterial = $state.raw<MeshBasicMaterial>(fallbackCardMaterial);
	let rimMaterial = $state.raw<MeshBasicMaterial>(fallbackCardMaterial);
	let shadowGeometry = $state<BufferGeometry>();
	let rimGeometry = $state<BufferGeometry>();

	$effect(() => {
		const texture = shadow?.texture;
		const depthTest = passesDepth;
		if (!texture) {
			shadowHold.release();
			shadowMaterial = fallbackCardMaterial;
			return;
		}
		shadowMaterial = shadowHold.acquire("shadow", cardMaterialParts.shadow(depthTest, texture), {
			map: texture,
			transparent: true,
			depthTest,
			depthWrite: false
		});
	});

	$effect(() => {
		const geometry = shadowGeometry;
		const shadowSpec = shadow;
		const alpha = shadowSpec ? shadowSpec.opacity * (1 + 0.2 * dragT) * opacity : 1;
		if (!geometry || !shadowSpec) return;
		ensureCardAttributes(geometry);
		writeVertexColor(geometry, BLACK, alpha);
	});

	$effect(() => {
		const texture = highlightTexture;
		const highlightSpec = highlight;
		if (!texture || !highlightSpec) {
			rimHold.release();
			rimMaterial = fallbackCardMaterial;
			return;
		}
		rimMaterial = rimHold.acquire("rim", cardMaterialParts.rim(texture), {
			map: texture,
			transparent: true,
			depthTest: true,
			depthWrite: false
		});
	});

	$effect(() => {
		const geometry = rimGeometry;
		const highlightSpec = highlight;
		const alpha = highlightOpacity;
		if (!geometry || !highlightSpec) return;
		rimColor.set(highlightSpec.color ?? "#ffe27a");
		ensureCardAttributes(geometry);
		writeVertexColor(geometry, rimColor, alpha);
	});

	onDestroy(() => {
		shadowHold.release();
		rimHold.release();
	});

	// Both art planes draw the same texture through the same flags: one shared
	// variant each, with no per-card colour (art is drawn untinted).
	const overlayArtHold = new CardMaterialHold();
	const insetArtHold = new CardMaterialHold();
	let overlayArtMaterial = $state.raw<MeshBasicMaterial>(fallbackCardMaterial);
	let insetArtMaterial = $state.raw<MeshBasicMaterial>(fallbackCardMaterial);
	let overlayArtGeometry = $state<BufferGeometry>();
	let insetArtGeometry = $state<BufferGeometry>();

	function acquireArt(
		hold: CardMaterialHold,
		texture: import("three").Texture,
		transparent: boolean,
		depthTest: boolean
	): MeshBasicMaterial {
		return hold.acquire("art", cardMaterialParts.art(texture, transparent, depthTest), {
			map: texture,
			alphaTest: CARD_ALPHA_TEST,
			transparent,
			depthTest,
			depthWrite: true
		});
	}

	$effect(() => {
		const texture = artTexture;
		const transparent = dragging || holdLifted;
		const depthTest = passesDepth;
		if (!texture) {
			overlayArtHold.release();
			overlayArtMaterial = fallbackCardMaterial;
			return;
		}
		overlayArtMaterial = acquireArt(overlayArtHold, texture, transparent, depthTest);
	});

	$effect(() => {
		const texture = artTexture;
		const transparent = dragging || holdLifted;
		const depthTest = passesDepth;
		if (!texture) {
			insetArtHold.release();
			insetArtMaterial = fallbackCardMaterial;
			return;
		}
		insetArtMaterial = acquireArt(insetArtHold, texture, transparent, depthTest);
	});

	$effect(() => {
		const geometry = overlayArtGeometry;
		if (!geometry) return;
		ensureCardAttributes(geometry);
	});

	$effect(() => {
		const geometry = insetArtGeometry;
		if (!geometry) return;
		ensureCardAttributes(geometry);
	});

	onDestroy(() => {
		overlayArtHold.release();
		insetArtHold.release();
	});
</script>

<T.Group
	bind:ref={cardRoot}
	userData={cardUserData}
	position={animatedPosition}
	scale={animatedScale}
	{renderOrder}
	{onclick}
	{onpointerdown}
	{oncontextmenu}
>
	<T.Group rotation.x={-Math.PI / 2}>
		{#if shadow}
			<!-- The shadow's OFFSET is applied in this group's own (world-aligned)
			     space, while only the silhouette spins: the offset must stay put as
			     the card turns, since it comes from a fixed light direction. Nested
			     inside the spin group instead (as it used to be) the offset rotates
			     with the card, flipping a spun card's shadow to the opposite side. -->
			<T.Mesh
				position={shadowPosition}
				rotation.z={spinRad}
				scale={shadowScale}
				renderOrder={renderOrder - 1}
				material={shadowMaterial}
			>
				<T.PlaneGeometry args={[CARD_WIDTH, CARD_HEIGHT]} bind:ref={shadowGeometry} />
			</T.Mesh>
		{/if}
		<T.Group
			rotation.x={flipAxis === "x" ? flipRad : 0}
			rotation.y={flipAxis === "y" ? flipRad : 0}
			rotation.z={spinRad}
		>
			{#if highlight && highlightTexture}
				<T.Mesh
					position.z={highlightDropZ}
					scale={1 + HIGHLIGHT_RIM_GROWTH}
					renderOrder={renderOrder + 1}
					material={rimMaterial}
				>
					<T.PlaneGeometry args={[CARD_WIDTH, CARD_HEIGHT]} bind:ref={rimGeometry} />
				</T.Mesh>
			{/if}
			<T.Group rotation.z={valueFlipRad}>
				{#if facePlan.art && !turned}
					{#if facePlan.art_mode === "overlay"}
						<T.Mesh {renderOrder} material={faceMaterial}>
							<T.PlaneGeometry
								args={[CARD_WIDTH, CARD_HEIGHT]}
								bind:ref={faceGeometry}
								oncreate={(geometry) =>
									ensureCardAttributes(geometry, { faceRect: true, glint: true })}
							/>
						</T.Mesh>
						<T.Mesh
							position.z={artZ}
							scale={[artScale[0], artScale[1], 1]}
							{renderOrder}
							material={overlayArtMaterial}
						>
							<T.PlaneGeometry args={[artTarget.w, artTarget.h]} bind:ref={overlayArtGeometry} />
						</T.Mesh>
					{:else}
						<!-- Background comes from the atlas (rounded-corner alpha +
						     gradient), tinted to the card colour. A flat colour quad
						     would paint a solid rectangle over the neighbouring card. -->
						<AtlasLayerMesh
							slot="background"
							entry={backgroundLayerEntry}
							override={cardOverride}
							positionZ={bgZ}
							{renderOrder}
							color={backgroundLayerColor}
							{opacity}
							alphaTest={0.5}
							transparent={dragging || holdLifted}
							depthWrite
							depthTest={passesDepth}
						/>
						<T.Mesh
							position.z={artZ}
							scale={[artScale[0], artScale[1], 1]}
							{renderOrder}
							material={insetArtMaterial}
						>
							<T.PlaneGeometry args={[artTarget.w, artTarget.h]} bind:ref={insetArtGeometry} />
						</T.Mesh>
						{#if facePlan.keep.includes("value")}
							<AtlasLayerMesh
								slot="value"
								entry={valueLayerEntry}
								override={cardOverride}
								positionZ={valueZ}
								{renderOrder}
								color={layerColor}
								{opacity}
								alphaTest={0.5}
								transparent={dragging || holdLifted}
								depthTest={passesDepth}
							/>
						{/if}
						{#if facePlan.keep.includes("border")}
							<AtlasLayerMesh
								slot="border"
								entry={borderLayerEntry}
								override={cardOverride}
								positionZ={borderZ}
								{renderOrder}
								color={layerColor}
								{opacity}
								alphaTest={0.5}
								transparent={dragging || holdLifted}
								depthTest={passesDepth}
							/>
						{/if}
					{/if}
				{:else if shaderMaterial && !turned}
					<T.Mesh {renderOrder} material={shaderMaterial}>
						<T.PlaneGeometry args={[CARD_WIDTH, CARD_HEIGHT]} />
					</T.Mesh>
				{:else}
					<T.Mesh {renderOrder} material={faceMaterial}>
						<T.PlaneGeometry
							args={[CARD_WIDTH, CARD_HEIGHT]}
							bind:ref={faceGeometry}
							oncreate={(geometry) =>
								ensureCardAttributes(geometry, { faceRect: true, glint: true })}
						/>
					</T.Mesh>
				{/if}
				{#if !turned}
					{#each spritePlanes as plane (plane.slot)}
						{@const texture = spriteTexture(plane.sprite)}
						{#if texture}
							<CardSpritePlane
								{texture}
								tint={plane.tint ?? "#ffffff"}
								{opacity}
								positionZ={plane.z}
								{renderOrder}
								transparent={dragging || holdLifted}
								depthTest={passesDepth}
							/>
						{/if}
					{/each}
				{/if}
			</T.Group>
		</T.Group>
	</T.Group>
</T.Group>
