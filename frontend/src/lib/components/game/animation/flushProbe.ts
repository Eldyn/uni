/**
 * @file flushProbe.ts
 * @brief Named work counters for the in-match flush.
 *
 * The board must do no per-card work when a snapshot repeats itself, and only
 * the one card that moved when a single card moves. Counting those events
 * where they happen is the only way a test can see them; the counters stay
 * disabled in production, so the cost of an untouched board is one boolean
 * check per event.
 *
 * The draw counters hook the live renderer: `render` marks one frame, and
 * `renderBufferDirect` sees every draw in that frame's real order. Only draws
 * to the frame's own render target count, so the shadow and transmission
 * passes are excluded. No scene sort, traversal or z estimate is simulated.
 */

export interface FlushDraw {
	cardId?: string;
	materialId: number;
	map?: object | null;
}

export interface FlushFrame {
	draws: number;
	materialIdTransitions: number;
	distinctMaterials: number;
	distinctMaps: number;
	otherDraws: number;
}

/** The renderer methods three calls once per frame and once per draw. */
export interface ProbeRenderer {
	render: (...args: unknown[]) => unknown;
	renderBufferDirect: (...args: unknown[]) => unknown;
	getRenderTarget: () => unknown;
}

interface DrawMaterialLike {
	id?: number;
	map?: object | null;
}

interface DrawObjectLike {
	userData?: { cardId?: unknown };
	parent?: DrawObjectLike | null;
}

const counts = new Map<string, number>();
let enabled = false;
let armed = false;
let reportTimer: ReturnType<typeof setInterval> | null = null;
let lastFrame: FlushFrame | null = null;
let pendingDraws: FlushDraw[] = [];
let wrappedRenderer: ProbeRenderer | null = null;
let originalDraw: ProbeRenderer["renderBufferDirect"] | null = null;
let originalRender: ProbeRenderer["render"] | null = null;
let ourDraw: ProbeRenderer["renderBufferDirect"] | null = null;
let ourRender: ProbeRenderer["render"] | null = null;
let mainTarget: unknown = null;
let insideRender = false;

function addCount(name: string, amount: number): void {
	if (amount === 0) return;
	counts.set(name, (counts.get(name) ?? 0) + amount);
}

/** The card id on the drawn object or its nearest ancestor that carries one. */
export function cardIdOf(object: DrawObjectLike | null | undefined): string | undefined {
	let current = object;
	while (current !== null && current !== undefined) {
		const id = current.userData?.cardId;
		if (typeof id === "string") return id;
		current = current.parent ?? null;
	}
	return undefined;
}

export function enableFlushProbe(): void {
	enabled = true;
}

/** Dev-only entry: arms the probe and prints one summary line per second. */
export function enableFlushProbeDev(): void {
	if (!import.meta.env.DEV || reportTimer !== null) return;
	enabled = true;
	armed = true;
	reportTimer = setInterval(() => console.info(flushProbeLine()), 1000);
}

/** Whether the probe counts. A reader gates its own subscriptions on this, so
 *  a production board is never woken by a counter it does not report. */
export function flushProbeEnabled(): boolean {
	return enabled;
}

/** Whether the dev reporter is running; the board wraps the renderer only then. */
export function flushProbeReporting(): boolean {
	return reportTimer !== null;
}

/**
 * Wraps `render` and `renderBufferDirect` on the renderer instance. three
 * invokes both as instance properties, so this sees the real frame and draw
 * order. Attaching a second renderer detaches the first; `restoreFlushProbeRenderer`
 * puts both methods back, but leaves the counters and reporter running.
 */
export function attachFlushProbeRenderer(renderer: ProbeRenderer): void {
	if (wrappedRenderer !== null) {
		console.warn("[flush] renderer re-attached; previous wrapper restored");
		restoreFlushProbeRenderer();
	}
	originalDraw = renderer.renderBufferDirect;
	originalRender = renderer.render;
	const drawOriginal = originalDraw;
	const renderOriginal = originalRender;
	ourDraw = (...args: unknown[]) => {
		if (enabled && armed && insideRender && renderer.getRenderTarget() === mainTarget) {
			const material = args[3] as DrawMaterialLike | undefined;
			pendingDraws.push({
				cardId: cardIdOf(args[4] as DrawObjectLike | undefined),
				materialId: material?.id ?? -1,
				map: material?.map ?? undefined
			});
		}
		return drawOriginal?.apply(renderer, args);
	};
	ourRender = (...args: unknown[]) => {
		pendingDraws = [];
		mainTarget = renderer.getRenderTarget();
		insideRender = true;
		try {
			return renderOriginal?.apply(renderer, args);
		} finally {
			insideRender = false;
			if (enabled && armed) {
				const draws = pendingDraws;
				pendingDraws = [];
				recordFlushDraws(draws);
			}
			mainTarget = null;
		}
	};
	renderer.renderBufferDirect = ourDraw;
	renderer.render = ourRender;
	wrappedRenderer = renderer;
}

/** Removes only the wrappers. Counters and the reporter survive a remount. */
export function restoreFlushProbeRenderer(): void {
	if (wrappedRenderer !== null) {
		if (
			ourDraw !== null &&
			originalDraw !== null &&
			wrappedRenderer.renderBufferDirect === ourDraw
		) {
			wrappedRenderer.renderBufferDirect = originalDraw;
		}
		if (ourRender !== null && originalRender !== null && wrappedRenderer.render === ourRender) {
			wrappedRenderer.render = originalRender;
		}
	}
	wrappedRenderer = null;
	originalDraw = null;
	originalRender = null;
	ourDraw = null;
	ourRender = null;
	insideRender = false;
	mainTarget = null;
	pendingDraws = [];
}

export function disableFlushProbe(): void {
	if (reportTimer !== null) {
		clearInterval(reportTimer);
		reportTimer = null;
	}
	restoreFlushProbeRenderer();
	enabled = false;
	armed = false;
	lastFrame = null;
	counts.clear();
}

/** Clears the counts and starts counting. Tests call this once the board has
 *  mounted, so mount-time work is never counted. */
export function resetFlushProbe(): void {
	counts.clear();
	lastFrame = null;
	pendingDraws = [];
	armed = true;
}

/** Counts one unit of `name` of flush work, optionally for one card id. */
export function bumpFlush(name: string, cardId?: string): void {
	if (!enabled || !armed) return;
	const key = cardId === undefined ? name : `${name}:${cardId}`;
	counts.set(key, (counts.get(key) ?? 0) + 1);
}

/**
 * Counts one frame's draws in the order the renderer recorded them. No sort,
 * z or group order is inferred, and no draw crosses a frame boundary here.
 */
export function recordFlushDraws(draws: readonly FlushDraw[]): FlushFrame | null {
	if (!enabled || !armed) return null;
	const materials = new Set<number>();
	const maps = new Set<object>();
	let transitions = 0;
	let otherDraws = 0;
	let previous: number | null = null;
	for (const draw of draws) {
		materials.add(draw.materialId);
		if (draw.map !== undefined && draw.map !== null) maps.add(draw.map);
		if (draw.cardId === undefined) otherDraws += 1;
		if (previous !== null && draw.materialId !== previous) {
			transitions += 1;
			addCount(`cardMaterialSwitches:${draw.cardId ?? "other"}`, 1);
		}
		previous = draw.materialId;
	}
	addCount("materialIdTransitions", transitions);
	addCount("distinctMaterials", materials.size);
	addCount("distinctMaps", maps.size);
	lastFrame = {
		draws: draws.length,
		materialIdTransitions: transitions,
		distinctMaterials: materials.size,
		distinctMaps: maps.size,
		otherDraws
	};
	return lastFrame;
}

/** The last completed frame's numbers, or null before any frame was recorded. */
export function flushProbeFrame(): FlushFrame | null {
	return lastFrame;
}

/** One dev-only summary line from the last completed frame and the totals. */
export function flushProbeLine(): string {
	const frame = lastFrame;
	if (frame === null) return "[flush] no frame recorded";
	let switches = 0;
	for (const [key, value] of counts) {
		if (key.startsWith("cardMaterialSwitches:")) switches += value;
	}
	return (
		`[flush] draws=${frame.draws} transitions=${frame.materialIdTransitions} ` +
		`materials=${frame.distinctMaterials} maps=${frame.distinctMaps} ` +
		`otherDraws=${frame.otherDraws} totalTransitions=${counts.get("materialIdTransitions") ?? 0} ` +
		`totalCardSwitches=${switches}`
	);
}

export function flushProbeCounts(): Record<string, number> {
	return Object.fromEntries([...counts].sort((a, b) => b[1] - a[1]));
}
