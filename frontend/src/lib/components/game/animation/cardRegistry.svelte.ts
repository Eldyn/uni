import { getContext, setContext, untrack } from "svelte";
import { SvelteSet } from "svelte/reactivity";
import { gsap } from "gsap";
import type { AnimationBeat, AnimationStep } from "./types";
import { createDefaultFlightPose, type FlightPose, type RenderContext } from "./renderContext";
import { normalizeStepResult, type EffectHandle, type StepResult } from "./effectHandle";
import { EntityRuntime } from "$components/game/entity/entityRuntime.svelte";
import { storeAnimation } from "$stores/animation.svelte";
import { storeFxBudget } from "$stores/fxBudget.svelte";
import { createCardActions, type CardActions } from "./cardActions";
import {
	bumpFlush,
	bumpWatchdogFire,
	flushProbeEnabled,
	recordBeatDuration,
	setQueueCompleted,
	setQueueDepth,
	setQueueEnqueued,
	setQueueSpeed
} from "./flushProbe";
import { moveRenderer } from "./stepRenderers/move";
import { moveEntityRenderer } from "./stepRenderers/moveEntity";
import { flipRenderer } from "./stepRenderers/flip";
import { shakeRenderer } from "./stepRenderers/shake";
import { screenEffectRenderer } from "./stepRenderers/screenEffect";
import { materialEffectRenderer } from "./stepRenderers/materialEffect";
import { impactRenderer } from "./stepRenderers/impact";
import { spawnEntityRenderer } from "./stepRenderers/spawnEntity";
import { despawnEntityRenderer } from "./stepRenderers/despawnEntity";
import { setEntityStateRenderer } from "./stepRenderers/setEntityState";
import { animateRenderer } from "./stepRenderers/animate";
import { attachToRenderer } from "./stepRenderers/attachTo";
import { emitParticlesRenderer } from "./stepRenderers/emitParticles";
import { emitSoundRenderer } from "./stepRenderers/emitSound";
import { handJoltRenderer } from "./stepRenderers/handJolt";
import { screenFlashRenderer } from "./stepRenderers/screenFlash";

export type StepRenderer = (step: AnimationStep, ctx: RenderContext) => StepResult;

/** The shared position of each groupId in a beat: the group's first `atS` (in
 *  array order, default 0). Steps sharing a groupId are all added at this
 *  position so a composite effect's sub-steps start together. */
export function groupStarts(beat: AnimationBeat): Map<string, number> {
	const starts = new Map<string, number>();
	for (const step of beat) {
		if (step.groupId !== undefined && !starts.has(step.groupId)) {
			starts.set(step.groupId, step.atS ?? 0);
		}
	}
	return starts;
}

/** A step's position within its beat: the group's shared start when it has a
 *  groupId, otherwise its own `atS`. */
export function stepPosition(step: AnimationStep, starts: Map<string, number>): number {
	if (step.groupId !== undefined) return starts.get(step.groupId) ?? 0;
	return step.atS ?? 0;
}

export interface CardDecoration {
	hovered?: boolean;
	instant?: boolean;
	hoverPush?: [number, number];
	pushX?: number;
	hoverSpinDeg?: number;
	opacity?: number;
	dimmed?: boolean;
	/** Ambient brightness multiplier (0-1) — inter-card ambient occlusion, e.g.
	 *  darker cards deeper in a stack. Defaults to 1 when unset. */
	brightness?: number;
	shadow?: {
		texture: import("three").Texture;
		offsetX: number;
		dropZ: number;
		opacity: number;
		/** Uniform scale of the silhouette relative to the card. */
		scale?: number;
	};
	highlight?: { color?: string; pulse?: boolean };
	/** Sweeping shine on a hand card the local player can play right now. */
	glint?: boolean;
	/** Scales a pile card's internal layer offsets so its deepest layer stays
	 *  below the next card's base. Absent outside the pile, where offsets are 1. */
	layerDepthFactor?: number;
	/** Click on a ring card picks its seat (a prompt target or a spectator POV). */
	onSelect?: (event: unknown) => void;
}

/**
 * @brief Structural equality for the plain data a flight handle carries.
 * Class instances (textures, functions) compare by identity; a key holding
 * undefined equals a missing key.
 */
function sameValue(a: unknown, b: unknown): boolean {
	if (a === b) return true;
	if (typeof a !== "object" || typeof b !== "object" || a === null || b === null) return false;
	if (Array.isArray(a) || Array.isArray(b)) {
		if (!Array.isArray(a) || !Array.isArray(b) || a.length !== b.length) return false;
		return a.every((item, index) => sameValue(item, b[index]));
	}
	const prototype = Object.getPrototypeOf(a);
	if (prototype !== Object.prototype && prototype !== null) return false;
	if (Object.getPrototypeOf(b) !== prototype) return false;
	const left = a as Record<string, unknown>;
	const right = b as Record<string, unknown>;
	const keys = new Set([...Object.keys(left), ...Object.keys(right)]);
	for (const key of keys) if (!sameValue(left[key], right[key])) return false;
	return true;
}

export interface CardMeta {
	type: string;
	value: string;
	/** Current member overrides by slot, copied from the store card. */
	members?: Record<string, string>;
	/** Current property values by key, copied from the store card. */
	properties?: Record<string, unknown>;
	wildColor?: import("$stores/game.svelte").CardType;
	/** Frozen kind id (snapshot), for the defs-table face lookup. */
	kind?: string;
	/** Declarative face resolved from the defs kind table. */
	face?: import("$stores/cardDefs.svelte").KindFace;
}

/**
 * @brief Narrows a card-shaped object to the fields a flight handle needs,
 * omitting resolved face fields that are absent so a plain default card's
 * metadata stays byte-identical to its pre-defs form.
 */
export function cardMetaFrom(card: {
	type: string;
	value: string;
	members?: Record<string, string>;
	properties?: Record<string, unknown>;
	kind?: string;
	face?: import("$stores/cardDefs.svelte").KindFace;
}): CardMeta {
	bumpFlush("metaBuilds");
	const meta: CardMeta = { type: card.type, value: card.value };
	if (card.members !== undefined && Object.keys(card.members).length > 0) {
		meta.members = { ...card.members };
	}
	if (card.properties !== undefined && Object.keys(card.properties).length > 0) {
		meta.properties = { ...card.properties };
	}
	if (card.kind !== undefined) meta.kind = card.kind;
	if (card.face !== undefined) meta.face = card.face;
	return meta;
}

/** True when a cached meta already carries everything `cardMetaFrom` would copy
 *  from `card`, compared without building the copy (see cardMetaFor). */
function matchesCardMeta(
	meta: CardMeta,
	card: {
		type: string;
		value: string;
		members?: Record<string, string>;
		properties?: Record<string, unknown>;
		kind?: string;
		face?: import("$stores/cardDefs.svelte").KindFace;
	}
): boolean {
	const members = card.members !== undefined && Object.keys(card.members).length > 0;
	if (!sameValue(meta.members, members ? card.members : undefined)) return false;
	const properties = card.properties !== undefined && Object.keys(card.properties).length > 0;
	if (!sameValue(meta.properties, properties ? card.properties : undefined)) return false;
	return (
		meta.type === card.type &&
		meta.value === card.value &&
		meta.kind === card.kind &&
		meta.face === card.face
	);
}

/** Per-card change counters. A writer bumps only the category it changed, so a
 *  render handle recomputes only the snapshot whose input moved. */
export interface CardRevisions {
	/** Position, orientation and size. */
	pose: number;
	/** Card identity and the face inputs. */
	card: number;
	/** Hover, shadow, highlight and the other visual extras. */
	decoration: number;
	/** Lift, push, drag and hover-spin values driven per frame. */
	interaction: number;
}

export type CardRevisionCategory = keyof CardRevisions;

export interface FlightHandle {
	id: string;
	pose: FlightPose;
	card: CardMeta;
	decoration?: CardDecoration;
	revisions: CardRevisions;
	actions: CardActions;
}

interface PendingBatch {
	beats: AnimationBeat[];
	resolveAnchor: (name: string) => [number, number, number];
	beforePlay?: () => void;
	resolve: () => void;
}

export class CardRegistry {
	#registry: Record<string, StepRenderer> = {
		move: moveRenderer,
		moveEntity: moveEntityRenderer,
		flip: flipRenderer,
		shake: shakeRenderer,
		screenEffect: screenEffectRenderer,
		materialEffect: materialEffectRenderer,
		impact: impactRenderer,
		spawnEntity: spawnEntityRenderer,
		despawnEntity: despawnEntityRenderer,
		setEntityState: setEntityStateRenderer,
		animate: animateRenderer,
		attachTo: attachToRenderer,
		emitParticles: emitParticlesRenderer,
		emitSound: emitSoundRenderer,
		handJolt: handJoltRenderer,
		screenFlash: screenFlashRenderer
	};

	#entityRuntime: EntityRuntime;
	#handCardLister: ((username: string) => string[]) | null = null;

	constructor(entityRuntime: EntityRuntime = new EntityRuntime()) {
		this.#entityRuntime = entityRuntime;
	}

	/** Wires the source of a seat's hand card ids for `handJolt`; the match
	 *  controller owns the game state, so it supplies the list. */
	setHandCardLister(lister: ((username: string) => string[]) | null): void {
		this.#handCardLister = lister;
	}

	/** A seat's hand card ids that already have a pose and no running
	 *  animation, so a jolt never mounts a card or fights another tween. */
	handCardIds(username: string): string[] {
		const listed = this.#handCardLister?.(username) ?? [];
		return listed.filter((id) => this.#poses.has(id) && !this.#inTransitIds.has(id));
	}

	/** Reserves a card a renderer tweens outside its beat targets; releasing
	 *  hands the card back to its owner's idle pose. Counted, so two effects
	 *  cannot release each other's hold. */
	holdPose(cardId: string, held: boolean): void {
		if (held) {
			this.#holdCounts.set(cardId, (this.#holdCounts.get(cardId) ?? 0) + 1);
			this.#heldIds.add(cardId);
			this.markInTransit(cardId, true);
			return;
		}
		const count = (this.#holdCounts.get(cardId) ?? 0) - 1;
		if (count > 0) {
			this.#holdCounts.set(cardId, count);
			return;
		}
		this.#holdCounts.delete(cardId);
		this.#heldIds.delete(cardId);
		this.markInTransit(cardId, false);
		this.applyIdlePoseIfNotInTransit(cardId);
	}

	/** The cosmetic entity runtime the entity step renderers act on. Exposed
	 *  (read-only) so a future entity renderer (`<Entities3D>`) can
	 *  observe and tick the exact instance the `spawnEntity` op spawns into;
	 *  injectable via `createCardRegistry(runtime)` so one instance is shared. */
	get entityRuntime(): EntityRuntime {
		return this.#entityRuntime;
	}

	/** Registers (or replaces) a renderer for an op. Unknown ops stay a
	 *  tolerated no-op in #playBatch — see register's callers (entity ops,
	 *  future mod ops). */
	register(op: string, renderer: StepRenderer): void {
		this.#registry[op] = renderer;
	}

	#cardMeta = new Map<string, CardMeta>();
	#cardMetaCache = new Map<string, CardMeta>();
	#actions = new Map<string, CardActions>();
	#poses = new Map<string, FlightPose>();
	#revisions = new Map<string, CardRevisions>();
	#poseProviders = new Map<string, () => [number, number, number]>();
	#inTransitIds = new SvelteSet<string>();
	/** Ids a renderer holds outside a beat reservation, and their hold count. */
	#heldIds = new Set<string>();
	#holdCounts = new Map<string, number>();

	/** Drops every count on one held card and hands it back to its owner. */
	#releaseHold(cardId: string): void {
		this.#holdCounts.delete(cardId);
		this.#heldIds.delete(cardId);
		this.#inTransitIds.delete(cardId);
		this.applyIdlePoseIfNotInTransit(cardId);
	}
	#flightHandles = new Map<string, FlightHandle>();
	#decorations = new Map<string, CardDecoration | undefined>();
	#prevHoveredMap = new Map<string, boolean>();
	#liftTweens = new Map<string, gsap.core.Tween>();
	#punchTimelines = new Map<string, gsap.core.Timeline>();
	#pending: PendingBatch[] = [];
	#currentTimeline: gsap.core.Timeline | null = null;
	#finishCurrentBeat: (() => void) | null = null;
	/** The normalized handles for the beat currently playing, so skipCurrent
	 *  can call each step's skip() before advancing. */
	#currentStepHandles: EffectHandle[] = [];
	/** Every target the playing beat writes, so a fast-forward can bump each
	 *  one: GSAP's suppressEvents drops every onUpdate the tweens carry. */
	#currentStepTargets: string[] = [];
	/** The per-beat watchdog timer for the currently-playing blocking beat, or
	 *  null when nothing is armed. Cleared in finishBeat and on a setup throw. */
	#watchdogTimer: ReturnType<typeof setTimeout> | null = null;
	#playing = false;
	// Targets handed back to their owner before their beat ended — see
	// releaseLanded. finishBeat leaves these alone.
	#releasedEarly = new Set<string>();
	// Nesting depth of skipCurrent/flushImmediately: beats built while this is
	// non-zero are being fast-forwarded and skip their screen-level extras.
	#fastForwardDepth = 0;
	#hitStop: {
		timeline: gsap.core.Timeline;
		restoreTimeScale: number;
		release: gsap.core.Tween;
	} | null = null;

	activeFlights = $state<FlightHandle[]>([]);

	/** Test/observability hook: called with the 0-based index of each beat
	 *  within its enqueue() batch as it completes (naturally or via skip). */
	onBeatComplete: ((index: number) => void) | null = null;

	/** The live handle for a card id, for an owner or a test that needs its
	 *  revision counters and cached decoration. */
	handleFor(cardId: string): FlightHandle | undefined {
		return this.#flightHandles.get(cardId);
	}

	/**
	 * @brief Narrows a store card to flight metadata, reusing the object this
	 * registry already holds for that id while the values are unchanged.
	 *
	 * Owners rebuild their metadata from a fresh snapshot on every layout run;
	 * handing back the same object keeps the card's render handle — and the
	 * face inputs downstream of it — from seeing a change that is not one.
	 */
	cardMetaFor(
		cardId: string,
		card: {
			type: string;
			value: string;
			members?: Record<string, string>;
			properties?: Record<string, unknown>;
			kind?: string;
			face?: import("$stores/cardDefs.svelte").KindFace;
		}
	): CardMeta {
		const previous = this.#cardMetaCache.get(cardId);
		if (previous !== undefined && matchesCardMeta(previous, card)) return previous;
		const next = cardMetaFrom(card);
		this.#cardMetaCache.set(cardId, next);
		return next;
	}

	/** The one gesture bundle for a card id. Built on first use, so the card
	 *  mesh receives the same function identities for as long as it exists. */
	#actionsFor(cardId: string): CardActions {
		let actions = this.#actions.get(cardId);
		if (!actions) {
			actions = createCardActions(this, cardId);
			this.#actions.set(cardId, actions);
		}
		return actions;
	}

	/** Creates the per-card revision record on first use. Reactive, so a render
	 *  handle can key its snapshots on it. */
	#revisionsFor(cardId: string): CardRevisions {
		let revisions = this.#revisions.get(cardId);
		if (!revisions) {
			const created = $state<CardRevisions>({ pose: 0, card: 0, decoration: 0, interaction: 0 });
			revisions = created;
			this.#revisions.set(cardId, created);
		}
		return revisions;
	}

	/** Counts one change in `category` for `cardId`. A render handle keys its
	 *  snapshot for that category on the counter. */
	#bump(cardId: string, category: CardRevisionCategory): void {
		// INFO: `card` has a production reader (a card's identity derive); the
		//       other three exist only for the flush probe, so they are not
		//       written while it is off.
		if (category !== "card" && !flushProbeEnabled()) return;
		// INFO: the increment reads and writes $state; called from a tracked
		//       effect it would subscribe that effect to its own counter.
		untrack(() => {
			const revisions = this.#revisions.get(cardId);
			if (revisions) revisions[category] += 1;
		});
	}

	/** Builds the one render handle for a card id and appends it to the draw
	 *  order. Callers hold #poses and #cardMeta already. */
	#createHandle(cardId: string, pose: FlightPose): FlightHandle {
		let meta = this.#cardMeta.get(cardId);
		if (!meta) {
			// INFO: turned card backs still need a handle, but their dummy face
			//       must never be mistaken for a real wild card.
			bumpFlush("wildZeroCreated");
			meta = { type: "wild", value: "0", members: {}, properties: {} };
		}
		const handle: FlightHandle = $state({
			id: cardId,
			pose,
			card: meta,
			decoration: this.#decorations.get(cardId),
			revisions: this.#revisionsFor(cardId),
			actions: this.#actionsFor(cardId)
		});
		this.#flightHandles.set(cardId, handle);
		this.activeFlights.push(handle);
		return handle;
	}

	/**
	 * @brief Writes the card metadata only when it really changed.
	 *
	 * `ensureEntry` runs on every owner layout, and the meta is rebuilt from a
	 * fresh snapshot each time; an unconditional write replaced the handle's
	 * card object and made every card on the board re-render.
	 */
	#setCardMeta(cardId: string, card: CardMeta): void {
		if (sameValue(this.#cardMeta.get(cardId), card)) return;
		this.#cardMeta.set(cardId, card);
		const handle = this.#flightHandles.get(cardId);
		if (handle) handle.card = card;
		this.#bump(cardId, "card");
	}

	registerCardMeta(cardId: string, card: CardMeta): void {
		this.#setCardMeta(cardId, card);
	}

	/**
	 * @brief Merge live card state into an existing handle.
	 *
	 * Display-only meta such as `wildColor` stays as it is; a wholesale
	 * `registerCardMeta` would drop it when a card sits on the discard pile.
	 */
	updateCardState(
		cardId: string,
		members: Record<string, string>,
		properties: Record<string, unknown>
	): void {
		const existing = this.#cardMeta.get(cardId);
		if (existing === undefined) return;
		const updated: CardMeta = {
			...existing,
			members: { ...members },
			properties: { ...properties }
		};
		this.#setCardMeta(cardId, updated);
	}

	/** Pre-seeds a card's flight pose before it is first requested via
	 *  getPose, so a beat's move step starts from its real current position
	 *  (e.g. its hand slot) instead of getPose's own startPose fallback,
	 *  which only applies the first time a card id is ever seen.
	 *
	 *  Mutates an existing pose object in place rather than replacing it —
	 *  an owner's registration effect (LocalHand3D/DiscardPile3D's
	 *  ensureEntry, Tasks A10/A11) can race this call and create the pose
	 *  entry first; if seedPose swapped in a brand-new object here, any
	 *  activeFlights entry already pointing at the old one would go stale
	 *  and never reflect the seeded — or subsequently GSAP-tweened — pose,
	 *  regardless of which effect happened to run first. */
	seedPose(
		cardId: string,
		pose: Partial<FlightPose> & { x: number; y: number; z: number }
	): FlightPose;
	seedPose(cardId: string, pose: FlightPose): void;
	seedPose(cardId: string, pose: any): any {
		return untrack(() => {
			const existing = this.#poses.get(cardId);
			if (existing) {
				this.setPose(cardId, pose as Partial<FlightPose>);
				return existing;
			}
			const fullPose = createDefaultFlightPose(pose);
			const reactivePose = $state(fullPose);
			this.#poses.set(cardId, reactivePose);
			this.#revisionsFor(cardId);
			return reactivePose;
		});
	}

	/**
	 * @brief Writes pose fields that really changed, then bumps the revision of
	 * the category they belong to.
	 *
	 * Owners and their tweens publish through here so an unchanged layout
	 * leaves every revision alone. Lift, push, drag and hover-spin are
	 * interaction values rather than position: a hover must not re-solve a
	 * card's pose.
	 */
	setPose(cardId: string, patch: Partial<FlightPose>): void {
		const pose = this.#poses.get(cardId);
		if (!pose) return;
		let poseChanged = false;
		let interactionChanged = false;
		untrack(() => {
			for (const [key, value] of Object.entries(patch) as [
				keyof FlightPose,
				FlightPose[keyof FlightPose]
			][]) {
				if ((pose as unknown as Record<string, unknown>)[key] === value) continue;
				(pose as unknown as Record<string, unknown>)[key] = value;
				if (key === "liftT" || key === "pushX" || key === "dragT" || key === "hoverSpinDeg") {
					interactionChanged = true;
				} else {
					poseChanged = true;
				}
			}
		});
		if (poseChanged) this.#bump(cardId, "pose");
		if (interactionChanged) this.#bump(cardId, "interaction");
	}

	/** Marks a value the caller wrote straight onto the live pose object (a
	 *  GSAP tween, a renderer's `set`) so the card counts as a run. Position
	 *  and orientation default to `pose`; the interaction values (lift, push,
	 *  drag, hover spin) name their own category. */
	bumpPose(cardId: string, category: CardRevisionCategory = "pose"): void {
		this.#bump(cardId, category);
	}

	/** Registers (or clears, passing null) the pure function an owner
	 *  (LocalHand3D, DiscardPile3D) uses to compute this card's CURRENT idle
	 *  pose. Called by the owner every time its own layout recomputes — see
	 *  applyIdlePoseIfNotInTransit. Retiring a transition for this card id
	 *  reads this provider (if any) instead of deleting the pose outright,
	 *  which is what makes a flight-to-idle handoff a no-op rather than a
	 *  1-frame pop. */
	setPoseProvider(cardId: string, provider: (() => [number, number, number]) | null): void {
		if (provider) this.#poseProviders.set(cardId, provider);
		else this.#poseProviders.delete(cardId);
	}

	/** True while a GSAP timeline is actively tweening this card's pose — an
	 *  owner's own idle-pose sync (applyIdlePoseIfNotInTransit) must never
	 *  stomp a pose GSAP currently owns. */
	isInTransit(cardId: string): boolean {
		return this.#inTransitIds.has(cardId);
	}

	/** Explicitly mark a card as in-transit or idle (e.g. during hand drag/displacement tweens). */
	markInTransit(cardId: string, inTransit: boolean): void {
		if (inTransit) {
			this.#inTransitIds.add(cardId);
		} else {
			this.#inTransitIds.delete(cardId);
		}
	}

	/** True while a queued or playing beat still owns this card — its
	 *  in-transit flag is that beat's reservation, not an owner's own tween. */
	isBeatTarget(cardId: string): boolean {
		if (this.#releasedEarly.has(cardId)) return false;
		return this.#pending.some((batch) =>
			batch.beats.some((beat) => beat.some((step) => step.target === cardId))
		);
	}

	/** Hands a card that has finished its last step back to its owner while
	 *  the rest of its beat keeps playing. A deal or multi-card draw is ONE
	 *  beat, so without this every landed card stayed frozen at its landing
	 *  slot until the final card arrived, while the row grew around it — the
	 *  landed cards piled up at half spacing, offset to one side. */
	releaseLanded(cardId: string): void {
		this.#inTransitIds.delete(cardId);
		this.#releasedEarly.add(cardId);
		this.applyIdlePoseIfNotInTransit(cardId);
	}

	/** Returns the live FlightPose for a card id if registered. */
	getPose(cardId: string): FlightPose | undefined {
		return this.#poses.get(cardId);
	}

	/** Applies this card's registered pose-provider's result directly (no
	 *  tween) — called by an owner's own reactive layout effect for every card
	 *  it owns, every time that layout recomputes, but only takes effect while
	 *  the card is idle; a GSAP-owned in-transit pose is left alone. */
	applyIdlePoseIfNotInTransit(cardId: string): void {
		untrack(() => {
			if (this.#inTransitIds.has(cardId) || this.#heldIds.has(cardId)) return;
			const provider = this.#poseProviders.get(cardId);
			const pose = this.#poses.get(cardId);
			if (!provider || !pose) return;
			const [x, y, z] = provider();
			this.setPose(cardId, { x, y, z, dragT: 0 });
		});
	}

	/** A real card's entry never disappears once created — its identity/meta
	 *  survives forever unless the card genuinely leaves the game (removeEntry).
	 *  Idempotent: seeds a pose only if one doesn't already exist. */
	ensureEntry(cardId: string, initialPose: FlightPose, card: CardMeta | null): FlightPose {
		return untrack(() => {
			let pose = this.#poses.get(cardId);
			if (!pose) {
				const reactivePose = $state({ ...initialPose });
				pose = reactivePose;
				this.#poses.set(cardId, pose);
				this.#revisionsFor(cardId);
			}
			if (card) this.#setCardMeta(cardId, card);
			// INFO: a face-up card with no meta has no face to mount; only a
			//       turned card back may use the dummy meta in #createHandle.
			if (!this.#flightHandles.get(cardId) && (card !== null || pose.turned)) {
				this.#createHandle(cardId, pose);
			}
			return pose;
		});
	}

	/** LocalHand3D-owned visual extras (hover/drag/shadow/highlight) for a card
	 *  currently in its hand — read by AllCards3D's single render site. The
	 *  shared render site owns mounting CardMesh3D; owners only ever compute
	 *  layout + these decorations, never mount it themselves. */
	setDecoration(cardId: string, decoration: CardDecoration | undefined): void {
		untrack(() => {
			const previous = this.#decorations.get(cardId);
			const merged = decoration ? { ...previous, ...decoration } : undefined;
			if (sameValue(previous, merged)) return;
			bumpFlush("decorationWrites");
			this.#decorations.set(cardId, merged);
			const handle = this.#flightHandles.get(cardId);
			if (handle) {
				handle.decoration = merged;
			}
			this.#bump(cardId, "decoration");
		});
	}

	/** Outright deletes decoration for a card, preventing stale hover/drag
	 *  decorations from merging into flights. */
	clearDecoration(cardId: string): void {
		untrack(() => {
			if (this.#decorations.get(cardId) === undefined) return;
			this.#decorations.delete(cardId);
			const handle = this.#flightHandles.get(cardId);
			if (handle) {
				handle.decoration = undefined;
			}
			this.#bump(cardId, "decoration");
		});
	}

	/** A card genuinely leaving the game for good (never happens for Uno's own
	 *  cards mid-match, but kept for symmetry/cleanup, e.g. on disconnect). */
	removeEntry(cardId: string): void {
		this.#inTransitIds.delete(cardId);
		this.#releasedEarly.delete(cardId);
		this.#poseProviders.delete(cardId);
		this.#decorations.delete(cardId);
		this.#retireFlight(cardId);
	}

	/** Drives per-frame pose composition (hover lift, pushX lerp, rotation punch)
	 *  for all active entries in the registry. */
	tick(deltaS: number): void {
		untrack(() => {
			for (const [cardId, pose] of this.#poses) {
				const decoration = this.#decorations.get(cardId);
				const isHovered = Boolean(decoration?.hovered);
				const wasHovered = Boolean(this.#prevHoveredMap.get(cardId));

				// INFO: compared inline, not through setPose — this runs for every
				//       card every frame and a patch object per card per frame is
				//       the cost the flush is trying to remove. Only the one-time
				//       default write is reported, because it changes a value.
				if (
					pose.liftT === undefined ||
					pose.pushX === undefined ||
					pose.hoverSpinDeg === undefined
				) {
					this.setPose(cardId, {
						liftT: pose.liftT ?? 0,
						pushX: pose.pushX ?? 0,
						hoverSpinDeg: pose.hoverSpinDeg ?? 0
					});
				}

				if (isHovered !== wasHovered) {
					this.#prevHoveredMap.set(cardId, isHovered);
					if (isHovered) {
						if (decoration?.instant) {
							this.#liftTweens.get(cardId)?.kill();
							this.#liftTweens.delete(cardId);
							this.setPose(cardId, { liftT: 1 });
						} else {
							this.#liftTweens.get(cardId)?.kill();
							const tween = gsap.to(pose, {
								liftT: 1,
								duration: 0.15,
								ease: "back.out",
								onUpdate: () => this.#bump(cardId, "interaction"),
								onComplete: () => {
									if (this.#liftTweens.get(cardId) === tween) {
										this.#liftTweens.delete(cardId);
									}
								}
							});
							this.#liftTweens.set(cardId, tween);
							this.triggerPunch(cardId, 5);
						}
					} else {
						if (decoration?.instant) {
							this.#liftTweens.get(cardId)?.kill();
							this.#liftTweens.delete(cardId);
							this.setPose(cardId, { liftT: 0, hoverSpinDeg: 0 });
							this.#punchTimelines.get(cardId)?.kill();
							this.#punchTimelines.delete(cardId);
						} else {
							this.#liftTweens.get(cardId)?.kill();
							const tween = gsap.to(pose, {
								liftT: 0,
								duration: 0.15,
								ease: "power2.out",
								onUpdate: () => this.#bump(cardId, "interaction"),
								onComplete: () => {
									if (this.#liftTweens.get(cardId) === tween) {
										this.#liftTweens.delete(cardId);
									}
								}
							});
							this.#liftTweens.set(cardId, tween);
						}
					}
				} else if (decoration?.instant) {
					this.#liftTweens.get(cardId)?.kill();
					this.#liftTweens.delete(cardId);
					this.setPose(cardId, { liftT: isHovered ? 1 : 0 });
				}

				const targetPushX = decoration?.pushX ?? 0;
				const currentPushX = pose.pushX ?? 0;
				if (decoration?.instant) {
					this.setPose(cardId, { pushX: targetPushX });
				} else if (currentPushX !== targetPushX) {
					const t = Math.min(1, deltaS <= 0 ? 0 : deltaS / 0.1);
					const nextPushX = currentPushX + (targetPushX - currentPushX) * t;
					this.setPose(cardId, {
						pushX: Math.abs(targetPushX - nextPushX) < 1e-4 ? targetPushX : nextPushX
					});
				}
			}
		});
	}

	/** Triggers a two-leg overshoot and settle rotation punch on pose.hoverSpinDeg. */
	triggerPunch(cardId: string, angleDeg: number = 5): void {
		untrack(() => {
			const pose = this.#poses.get(cardId);
			if (!pose) return;
			this.setPose(cardId, { hoverSpinDeg: pose.hoverSpinDeg ?? 0 });
			this.#punchTimelines.get(cardId)?.kill();
			const tl = gsap.timeline();
			tl.to(pose, {
				hoverSpinDeg: angleDeg,
				duration: 0.075,
				ease: "power2.out",
				onUpdate: () => this.#bump(cardId, "interaction")
			});
			tl.to(pose, {
				hoverSpinDeg: 0,
				duration: 0.075,
				ease: "elastic.out",
				onUpdate: () => this.#bump(cardId, "interaction")
			});
			tl.eventCallback("onComplete", () => {
				if (this.#punchTimelines.get(cardId) === tl) {
					this.#punchTimelines.delete(cardId);
				}
			});
			this.#punchTimelines.set(cardId, tl);
		});
	}

	/** Queues a batch of beats. `resolveAnchor` resolves every named world
	 *  position this batch's steps may reference. Returns a promise resolving
	 *  once every beat in the batch has completed (or been skipped) —
	 *  callers that need "wait for this to finish" (e.g. a reshuffle before
	 *  the next turn) await it directly. `beforePlay` runs when the batch
	 *  reaches the front of the queue, for work that must not show earlier
	 *  (seeding start poses behind a batch that is still flying). */
	enqueue(
		beats: AnimationBeat[],
		resolveAnchor: (name: string) => [number, number, number],
		beforePlay?: () => void
	): Promise<void> {
		return new Promise((resolve) => {
			// Reserve every target up front, not just when its beat starts
			// playing in #playBatch. A beat queued behind a currently-playing
			// one can wait many frames, and during that window an owner's
			// cleanup effect (LocalHand3D/DiscardPile3D seeing the card leave
			// its row, not yet "in transit", not yet in the discard) would
			// INFO: without this a beat can lose its pose AND meta; a face-up
			//       card then drops its visual, while a turned one mounts with
			//       the dummy {wild,"0"} face. The old white zero came from a
			//       face-up card taking that dummy. Marking targets here keeps
			//       owners from clearing them before the beat runs.
			for (const beat of beats) {
				for (const step of beat) this.#inTransitIds.add(step.target);
			}
			this.#pending.push({ beats, resolveAnchor, beforePlay, resolve });
			setQueueEnqueued();
			this.#pump();
			// INFO: published after the pump, which may have taken the head; a
			//       batch that is playing is not waiting.
			setQueueDepth(this.#pending.length - (this.#playing ? 1 : 0));

			// Queue cap: a runaway effect chain must not grow the
			// backlog without bound. Drop the oldest *waiting* batch — never the
			// one currently playing (#pending[0]) — resolve it so its caller
			// doesn't hang, and release the reservations it held.
			const queueMax = storeFxBudget.queueMax;
			if (this.#pending.length > queueMax) {
				const dropIndex = this.#playing ? 1 : 0;
				if (dropIndex < this.#pending.length) {
					const [dropped] = this.#pending.splice(dropIndex, 1);
					bumpFlush("queueDrops");
					console.warn(
						`CardRegistry: pending queue is at its ${queueMax}-batch cap — dropping the oldest queued batch.`
					);
					this.#releaseBatchTargets(dropped.beats);
					try {
						dropped.resolve();
					} catch (err) {
						console.error("CardRegistry: a dropped batch's resolve threw — continuing.", err);
					}
					setQueueDepth(this.#pending.length - (this.#playing ? 1 : 0));
					this.#notifyQueueAbandoned();
				}
			}
		});
	}

	/** Releases the in-transit reservations a dropped batch held, unless another
	 *  still-queued batch also needs the target. Without this a dropped batch
	 *  leaves its cards permanently in-transit and their owners can never
	 *  re-sync them. */
	#releaseBatchTargets(beats: AnimationBeat[]): void {
		for (const beat of beats) {
			for (const step of beat) {
				const referenced = this.#pending.some((batch) =>
					batch.beats.some((laterBeat) =>
						laterBeat.some((laterStep) => laterStep.target === step.target)
					)
				);
				if (!referenced) this.#inTransitIds.delete(step.target);
			}
		}
	}

	#abandonedListeners = new Set<() => void>();

	/** Registers a listener for the moments when the queue abandons waiting
	 *  work: a flush, a dispose, and a cap drop. The play log listens, so a
	 *  line never waits for a landing that will not come. A single skip is not
	 *  an abandonment: its landing resolves. Returns the unsubscribe function. */
	onQueueAbandoned(listener: () => void): () => void {
		this.#abandonedListeners.add(listener);
		return () => {
			this.#abandonedListeners.delete(listener);
		};
	}

	#notifyQueueAbandoned(): void {
		for (const listener of this.#abandonedListeners) {
			try {
				listener();
			} catch (err) {
				console.error("CardRegistry: a queue-abandoned listener threw — continuing.", err);
			}
		}
	}

	skipCurrent(): void {
		this.#fastForwardDepth++;
		try {
			for (const handle of this.#currentStepHandles) {
				try {
					handle.skip();
				} catch (err) {
					console.error("CardRegistry: a step handle threw during skip — continuing.", err);
				}
			}
			const finish = this.#finishCurrentBeat;
			try {
				this.#currentTimeline?.progress(1, true);
			} catch (err) {
				// A frozen (timeScale(0)/NaN) or corrupt timeline must never wedge the
				// queue: the watchdog calls skipCurrent precisely to clear that wedge,
				// so a throw here still has to reach finish() below.
				console.error(
					"CardRegistry: failed to fast-forward the current timeline — advancing anyway.",
					err
				);
			}
			// INFO: the fast-forward applied every write above with callbacks
			//       suppressed, so the beat's targets are reported here instead.
			for (const target of this.#currentStepTargets) this.bumpPose(target);
			finish?.();
		} finally {
			this.#fastForwardDepth--;
		}
	}

	/** True while beats are being fast-forwarded (a skip or a backgrounded-tab
	 *  flush). Their completion callbacks fire in a burst, so sounds derived
	 *  from them must stay silent. */
	get isFastForwarding(): boolean {
		return this.#fastForwardDepth > 0;
	}

	/** Kills every GSAP timeline this registry owns on board teardown: the
	 *  playing beat, the hit-stop hold and per-card lift/punch tweens. Without
	 *  it a teardown mid-impact leaves timelines ticking against reactive poses
	 *  the dropped registry no longer renders. */
	dispose(): void {
		this.#fastForwardDepth++;
		try {
			this.#clearWatchdog();
			this.#endHitStop();
			this.#currentTimeline?.kill();
			this.#currentTimeline = null;
			this.#finishCurrentBeat = null;
			for (const batch of this.#pending) batch.resolve();
			this.#pending = [];
			this.#playing = false;
			setQueueDepth(0);
			for (const tween of this.#liftTweens.values()) tween.kill();
			this.#liftTweens.clear();
			for (const timeline of this.#punchTimelines.values()) timeline.kill();
			this.#punchTimelines.clear();
		} finally {
			this.#fastForwardDepth--;
		}
		this.#notifyQueueAbandoned();
	}

	/** Fast-forwards every beat currently playing AND every batch still
	 *  waiting, without animating any of it, then drains the queue completely.
	 *  For when the tab goes into the background: nothing is being watched, so
	 *  there's no frame worth animating, and letting a whole backlog build up
	 *  silently just to replay it all at once the moment the tab comes back is
	 *  worse than snapping straight to the final state now. */
	flushImmediately(): void {
		this.#fastForwardDepth++;
		try {
			let guard = 0;
			while ((this.#currentTimeline || this.#pending.length > 0) && guard++ < 10_000) {
				if (this.#currentTimeline) this.skipCurrent();
				else this.#pump();
			}
		} finally {
			this.#fastForwardDepth--;
		}
		this.#notifyQueueAbandoned();
	}

	/** Slows `timeline` for a real-time hold. GSAP callbacks have no
	 *  `finally`, so #endHitStop runs both from the delayed release and from
	 *  the beat's own finish (natural or skipped). */
	#beginHitStop(timeline: gsap.core.Timeline, durationMs: number, timeScale: number): void {
		if (this.#fastForwardDepth > 0 || !storeAnimation.enabled) return;
		this.#endHitStop();
		const restoreTimeScale = timeline.timeScale();
		timeline.timeScale(timeScale);
		const release = gsap.delayedCall(durationMs / 1000, () => this.#endHitStop());
		this.#hitStop = { timeline, restoreTimeScale, release };
	}

	#endHitStop(): void {
		const hitStop = this.#hitStop;
		if (!hitStop) return;
		this.#hitStop = null;
		hitStop.release.kill();
		hitStop.timeline.timeScale(hitStop.restoreTimeScale);
	}

	#pump(): void {
		if (this.#playing) return;
		const batch = this.#pending[0];
		if (!batch) return;
		this.#playing = true;
		batch.beforePlay?.();
		this.#playBatch(batch, 0);
	}

	/** Arms the per-beat watchdog. A `setTimeout` runs
	 *  independently of GSAP's ticker, so it fires even when the composite
	 *  timeline is frozen by `timeScale(0)`/NaN — the documented permanent
	 *  wedge. On fire every step is skipped, which advances the queue instead of
	 *  hanging forever.
	 *
	 *  Deliberately does NOT session-disable an op: a composite beat commonly
	 *  mixes a healthy op with a custom one, and a single timeout cannot tell
	 *  which is at fault — disabling every op in the beat would silently kill
	 *  card flights for the rest of the session. Warning + skip is the safe
	 *  response. */
	#armWatchdog(beatIndex: number): void {
		this.#clearWatchdog();
		const timeoutMs = storeFxBudget.stepTimeoutMs;
		this.#watchdogTimer = setTimeout(() => {
			this.#watchdogTimer = null;
			bumpWatchdogFire();
			console.warn(
				`CardRegistry: beat ${beatIndex} exceeded the ${timeoutMs}ms watchdog — forcing it to completion.`
			);
			this.skipCurrent();
		}, timeoutMs);
	}

	#clearWatchdog(): void {
		if (this.#watchdogTimer !== null) {
			clearTimeout(this.#watchdogTimer);
			this.#watchdogTimer = null;
		}
	}

	#playBatch(batch: PendingBatch, beatIndex: number): void {
		if (beatIndex >= batch.beats.length) {
			this.#pending.shift();
			this.#playing = false;
			setQueueCompleted();
			batch.resolve();
			this.#pump();
			setQueueDepth(this.#pending.length - (this.#playing ? 1 : 0));
			return;
		}

		const beat = batch.beats[beatIndex];
		// INFO: the probe's beat clock only runs while it counts.
		const probeOn = flushProbeEnabled();
		const beatStartedAt = probeOn ? performance.now() : 0;
		if (probeOn) setQueueSpeed(storeAnimation.speedMultiplier);
		for (const step of beat) this.#inTransitIds.add(step.target);
		try {
			const timeline = gsap.timeline();
			// INFO: one detached pose per unresolved target keeps the beat's
			//       steps on the same object and the drop count per beat.
			const droppedPoses = new Map<string, FlightPose>();
			const ctx: RenderContext = {
				getPose: (cardId, startPose) => {
					let pose = this.#poses.get(cardId);
					const metaKnown = this.#cardMeta.has(cardId);
					if (!metaKnown && !startPose.turned && (!pose || !pose.turned)) {
						// INFO: no face is available for a face-up card. Tween a
						//       detached copy so the timeline still resolves and
						//       its landing callback still fires, but mount no
						//       handle and draw no wild/0 stand-in.
						let detached = droppedPoses.get(cardId);
						if (!detached) {
							bumpFlush("wildZeroDrops");
							detached = { ...startPose };
							droppedPoses.set(cardId, detached);
						}
						return detached;
					}
					if (!pose) {
						const reactivePose = $state({ ...startPose });
						pose = reactivePose;
						this.#poses.set(cardId, pose);
						this.#revisionsFor(cardId);
					}
					if (!this.#flightHandles.get(cardId)) this.#createHandle(cardId, pose);
					return pose;
				},
				resolveAnchor: batch.resolveAnchor,
				bumpPose: (cardId) => this.bumpPose(cardId),
				fastForwarding: this.#fastForwardDepth > 0,
				hitStop: (durationMs, timeScale) => this.#beginHitStop(timeline, durationMs, timeScale),
				entityRuntime: this.#entityRuntime,
				handCardIds: (username) => this.handCardIds(username),
				holdPose: (cardId, held) => this.holdPose(cardId, held)
			};

			const stepHandles: EffectHandle[] = [];
			const starts = groupStarts(beat);
			for (const step of beat) {
				const renderer = this.#registry[step.op];
				if (!renderer) {
					console.warn(
						`CardRegistry: unknown op "${step.op}" for target "${step.target}" — skipping.`
					);
					continue;
				}
				const heldBefore = new Set(this.#heldIds);
				try {
					const handle = normalizeStepResult(renderer(step, ctx));
					stepHandles.push(handle);
					// Persistent handles (blocking === null) never enter the
					// composite timeline; they are not awaited. Grouped steps
					// share their group's first atS.
					if (handle.blocking) timeline.add(handle.blocking, stepPosition(step, starts));
				} catch (err) {
					console.error(
						`CardRegistry: renderer for op "${step.op}" target "${step.target}" threw — skipping step.`,
						err
					);
					// INFO: a renderer that held cards before throwing must not
					//       leave them frozen.
					for (const id of [...this.#heldIds]) {
						if (!heldBefore.has(id)) this.#releaseHold(id);
					}
				}
			}
			// Read once per beat, not per tick — changing speed mid-flight only
			// takes effect starting the next beat. Acceptable: beats are short
			// (sub-second), so this isn't a real "changed nothing" bug.
			timeline.timeScale(storeAnimation.speedMultiplier);
			const hasBlocking = stepHandles.some((handle) => handle.blocking !== null);
			if (hasBlocking) {
				this.#currentTimeline = timeline;
				this.#currentStepHandles = stepHandles;
				this.#currentStepTargets = beat.map((step) => step.target);
			}

			// GSAP's suppressEvents (passed by skipCurrent's progress(1, true)) suppresses
			// ALL callbacks, including onComplete — confirmed by direct experiment in an
			// earlier run. finishBeat must therefore be reachable from BOTH
			// a natural onComplete firing AND an explicit call from skipCurrent, guarded
			// so it only ever runs once per beat.
			let settled = false;
			const finishBeat = () => {
				if (settled) return;
				settled = true;
				if (beatStartedAt !== 0 && this.#fastForwardDepth === 0) {
					recordBeatDuration(performance.now() - beatStartedAt);
				}
				this.#clearWatchdog();
				this.#endHitStop();
				// The owner already took these back and may be tweening them
				// into a new slot; re-idling them here would snap that tween.
				const releasedTargets = new Set(
					beat.map((step) => step.target).filter((target) => this.#releasedEarly.has(target))
				);
				// A later beat in this SAME batch (e.g. the landing shake queued
				// right after a play's move+flip beat) can target the very same
				// card id. Retiring unconditionally here deletes both its pose AND
				// its meta the instant this beat ends — the next beat's getPose
				// then drops the visual, or mounts a turned back with the dummy
				// {wild,"0"} face. Only retire targets no later beat still needs.
				for (const step of beat) {
					if (typeof step.payload?._onCompleteSafe === "function") {
						try {
							step.payload._onCompleteSafe();
						} catch (e) {
							console.error(e);
						}
					}
					if (releasedTargets.has(step.target)) continue;
					const usedLater = batch.beats
						.slice(beatIndex + 1)
						.some((laterBeat) => laterBeat.some((laterStep) => laterStep.target === step.target));
					// A card can also be needed by a batch enqueued separately (e.g.
					// checkLocalKeptDrawn's move-to-hand batch queued right after a
					// flip batch for the same drawn card) — that batch sits in
					// #pending behind this one, not inside `batch.beats`. Missing
					// this let finishBeat retire the pose/meta the queued batch was
					// about to animate, producing a pop/teleport when it finally ran.
					const usedInLaterPending = this.#pending
						.slice(1)
						.some((pendingBatch) =>
							pendingBatch.beats.some((laterBeat) =>
								laterBeat.some((laterStep) => laterStep.target === step.target)
							)
						);
					if (usedLater || usedInLaterPending) continue;
					this.#inTransitIds.delete(step.target);
					const provider = this.#poseProviders.get(step.target);
					if (provider) {
						// Idle-at-current-owner's-layout, not deleted: this is what
						// makes the flight-to-idle handoff a no-op instead of the
						// 1-frame pop the old hide/show + delete model produced.
						this.applyIdlePoseIfNotInTransit(step.target);
					} else {
						this.#retireFlight(step.target);
					}
				}
				// Every target, not just releasedTargets: a skipped beat fires its
				// completion callbacks inside the loop above, releasing late.
				for (const step of beat) this.#releasedEarly.delete(step.target);
				this.onBeatComplete?.(beatIndex);
				this.#currentTimeline = null;
				this.#finishCurrentBeat = null;
				this.#currentStepHandles = [];
				this.#currentStepTargets = [];
				this.#playBatch(batch, beatIndex + 1);
			};

			timeline.eventCallback("onComplete", finishBeat);
			if (hasBlocking) this.#finishCurrentBeat = finishBeat;

			if (!storeAnimation.enabled) {
				// The animation toggle is off: no frame is worth animating, so
				// skip every step (which despawns transient spawned entities and
				// snaps blocking timelines) and advance immediately.
				for (const handle of stepHandles) {
					try {
						handle.skip();
					} catch (err) {
						console.error("CardRegistry: a step handle threw during disabled-skip.", err);
					}
				}
				if (hasBlocking) timeline.progress(1, true);
				finishBeat();
			} else if (!hasBlocking) {
				// Nothing to wait on (all persistent / immediate) — advance now;
				// an empty composite timeline would otherwise never fire onComplete.
				finishBeat();
			} else {
				this.#armWatchdog(beatIndex);
			}
		} catch (err) {
			this.#clearWatchdog();
			console.error(
				`CardRegistry: beat ${beatIndex} failed unexpectedly — advancing past it.`,
				err
			);
			// INFO: a renderer that held cards before throwing must not leave
			//       them frozen; only the playing beat can hold a pose here.
			for (const id of [...this.#heldIds]) this.#releaseHold(id);
			// Release the reservation enqueue() made for this beat's targets, or
			// a card whose renderer threw stays permanently in-transit and its
			// owner can never re-sync it. Targets a later beat still needs stay
			// reserved.
			const failedBeat = batch.beats[beatIndex];
			for (const step of failedBeat) {
				const usedLater = batch.beats
					.slice(beatIndex + 1)
					.some((laterBeat) => laterBeat.some((laterStep) => laterStep.target === step.target));
				if (!usedLater) this.#inTransitIds.delete(step.target);
			}
			this.#endHitStop();
			this.#currentTimeline = null;
			this.#finishCurrentBeat = null;
			this.#currentStepHandles = [];
			this.#currentStepTargets = [];
			this.#playBatch(batch, beatIndex + 1);
		}
	}

	#retireFlight(cardId: string): void {
		this.#poses.delete(cardId);
		this.#cardMeta.delete(cardId);
		this.#cardMetaCache.delete(cardId);
		this.#actions.get(cardId)?.dispose();
		this.#actions.delete(cardId);
		this.#revisions.delete(cardId);
		this.#flightHandles.delete(cardId);
		this.#prevHoveredMap.delete(cardId);
		this.#liftTweens.get(cardId)?.kill();
		this.#liftTweens.delete(cardId);
		this.#punchTimelines.get(cardId)?.kill();
		this.#punchTimelines.delete(cardId);
		const idx = this.activeFlights.findIndex((f) => f.id === cardId);
		if (idx !== -1) {
			this.activeFlights.splice(idx, 1);
		}
	}
}

export const CARD_REGISTRY_KEY = Symbol("card-registry");

export function createCardRegistry(entityRuntime?: EntityRuntime): CardRegistry {
	const queue = new CardRegistry(entityRuntime);
	try {
		// setContext requires component initialisation; unit tests exercise the
		// queue directly (via the returned instance) without mounting a
		// component, so registering the context is best-effort here.
		setContext(CARD_REGISTRY_KEY, queue);
	} catch (err) {
		// Svelte 5's setContext throws when called outside component initialization.
		// The error message is a URL pointing to the lifecycle_outside_component
		// documentation. Only swallow that specific error; rethrow anything else.
		if (!(err instanceof Error) || !err.message.includes("lifecycle_outside_component")) {
			throw err;
		}
		// Not inside component initialisation — fine for callers that only use
		// the returned instance rather than useCardRegistry().
	}
	return queue;
}

export function useCardRegistry(): CardRegistry {
	return getContext<CardRegistry>(CARD_REGISTRY_KEY);
}
