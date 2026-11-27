/** The mutable, Svelte-$state pose object a mounted CardFlight3D reads every
 *  frame. GSAP writes directly onto these properties each tick — because
 *  it's a $state object, that write IS the reactivity, no polling loop
 *  needed on the render side. */
export interface FlightPose {
	x: number;
	y: number;
	z: number;
	spinDeg: number;
	/** Rotation about a horizontal (table-plane) axis, for the genuine
	 *  page-turn flip — see CardMesh3D.svelte's flipRad. Independent of
	 *  spinDeg (the in-plane, world-Y rotation) since Task B2's composition
	 *  order keeps the two axes from interfering. */
	flipDeg: number;
	/** Flip axis: "x" (vertical flip / end-over-end) or "y" (horizontal flip / page-turn). */
	flipAxis?: "x" | "y";
	scale: number;
	turned: boolean;
	opacity: number;
	/** Lift factor (0 = resting in hand/pile, 1 = fully lifted on hover). */
	liftT?: number;
	/** Lateral push displacement in world units for fan spacing / hover avoidance. */
	pushX?: number;
	/** Dynamic hover punch rotation angle in degrees. */
	hoverSpinDeg?: number;
	/** Drag factor (0 = resting/hover, 1 = fully lifted during DnD). */
	dragT?: number;
}

export function createDefaultFlightPose(overrides?: Partial<FlightPose>): FlightPose {
	return {
		x: 0,
		y: 0,
		z: 0,
		spinDeg: 0,
		flipDeg: 0,
		scale: 1,
		turned: false,
		opacity: 1,
		liftT: 0,
		pushX: 0,
		hoverSpinDeg: 0,
		dragT: 0,
		...overrides
	};
}

export interface RenderContext {
	/** Look up (or lazily create) the FlightPose for a card id, seeded at a
	 *  starting pose. Renderers call this once per step to get the object
	 *  GSAP will tween. */
	getPose(cardId: string, startPose: FlightPose): FlightPose;
	/** Resolve a named world-space anchor (a pile, a hand slot, a seat) to a
	 *  [x, y, z] world position. Populated per-beat by baseBeats.ts
	 *  from the existing pure layout functions — never a DOM measurement. */
	resolveAnchor(name: string): [number, number, number];
	/** Marks pose fields a renderer wrote straight onto the live pose object
	 *  (a GSAP tween, a timeline `set`) so the card counts as a run. */
	bumpPose?: (cardId: string) => void;
	/** True while the queue is skipping or flushing: screen-level extras
	 *  (hit-stop, camera punch) must not play at all. */
	fastForwarding?: boolean;
	/** Slows the current beat's timeline to `timeScale` for `durationMs` of
	 *  real time, restored when it elapses or the beat ends. */
	hitStop?(durationMs: number, timeScale: number): void;
	/** The cosmetic entity runtime the entity step renderers act on. Optional
	 *  so card-only renderers and unit tests that build a minimal context
	 *  (e.g. the reserved-stub tests) do not have to supply one; entity ops
	 *  degrade with a warning when it is absent. CardRegistry always wires the
	 *  real runtime. */
	entityRuntime?: import("$components/game/entity/entityRuntime.svelte").EntityRuntime;
	/** The registry ids of one seat's hand cards that have a live pose: real
	 *  ids for the POV hand, `ring:<user>:<i>` for an opponent. Empty when no
	 *  lister is wired or the seat is unknown. */
	handCardIds?(username: string): string[];
	/** Holds a card's pose against its owner's idle sync while a renderer
	 *  tweens it outside a beat reservation; releasing hands it back. */
	holdPose?(cardId: string, held: boolean): void;
}
