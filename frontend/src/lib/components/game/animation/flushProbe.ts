/**
 * @file flushProbe.ts
 * @brief Named work counters for the in-match flush, the draw stream and the
 * animation queue.
 *
 * The board must do no per-card work when a snapshot repeats itself, and only
 * the one card that moved when a single card moves. Counting those events
 * where they happen is the only way a test can see them; the counters stay
 * disabled in the shipped build, so the cost of an untouched board is one
 * boolean check per event.
 *
 * The draw counters hook the live renderer: `render` marks one frame, and
 * `renderBufferDirect` sees every draw in that frame's real order. Only draws
 * to the frame's own render target count, so the shadow and transmission
 * passes are excluded. No scene sort, traversal or z estimate is simulated.
 *
 * The queue half reports the backlog a slow turn builds: how many play
 * batches wait, how fast they arrive and drain, how long a beat runs, how
 * often the watchdog has to cut one short, and the turn and input state that
 * backlog is measured against.
 *
 * Both halves share one enable, one disable and one once-a-second line.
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

/** Everything the probe has recorded: the animation queue's live gauges, the
 *  last draw frame, and the per-event counters the batches and draws raise. */
export interface FlushProbeSnapshot {
	/** Waiting play batches right now. */
	depth: number;
	/** High-water mark of `depth` for the current turn (the turn effect resets
	 *  it, so a backlog can be attributed to the turn it built up under). */
	peakDepth: number;
	enqueued: number;
	completed: number;
	/** Beats played, and their duration, for a mean and a worst case. */
	beats: number;
	beatTotalMs: number;
	beatMaxMs: number;
	watchdogFires: number;
	queueDrops: number;
	wildZeroCreated: number;
	wildZeroDrops: number;
	turn: string | null;
	turnChanges: number;
	inputEnabled: boolean;
	speed: number;
	/** Milliseconds since the probe was enabled or reset, for per-second rates. */
	elapsedMs: number;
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

// The animation queue's live gauges. Plain numbers on purpose: they are read
// once per second and by tests, never per frame.
let depth = 0;
let peakDepth = 0;
let enqueued = 0;
let completed = 0;
let beats = 0;
let beatTotalMs = 0;
let beatMaxMs = 0;
let watchdogFires = 0;
let turnChanges = 0;
let turn: string | null = null;
let turnMarker: string | null = null;
let inputEnabled = false;
let speed = 1;
let startedAtMs = 0;

const REPORT_INTERVAL_MS = 1000;

function nowMs(): number {
	return typeof performance !== "undefined" ? performance.now() : Date.now();
}

function addCount(name: string, amount: number): void {
	if (amount === 0) return;
	counts.set(name, (counts.get(name) ?? 0) + amount);
}

function resetQueueGauges(): void {
	depth = 0;
	peakDepth = 0;
	enqueued = 0;
	completed = 0;
	beats = 0;
	beatTotalMs = 0;
	beatMaxMs = 0;
	watchdogFires = 0;
	turnChanges = 0;
	turn = null;
	turnMarker = null;
	inputEnabled = false;
	speed = 1;
	startedAtMs = nowMs();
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
	resetQueueGauges();
}

/** Whether this build may expose the probe. Profiling is a production build,
 *  so MODE must be allowed alongside DEV; `production` never is. */
export function probeBuildAllowed(dev: boolean, mode: string): boolean {
	return dev || mode === "profile";
}

/** The gate every probe site uses, so the shipped build stays clean. */
export function flushProbeBuildAllowed(): boolean {
	return probeBuildAllowed(import.meta.env.DEV, import.meta.env.MODE);
}

/** Gated entry: arms the probe and prints the one summary line per second. */
export function enableFlushProbeDev(): void {
	if (!flushProbeBuildAllowed() || reportTimer !== null) return;
	enabled = true;
	armed = true;
	resetQueueGauges();
	startFlushProbeReporter();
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

/** Starts the one once-a-second line for both halves. Idempotent. */
export function startFlushProbeReporter(): void {
	if (reportTimer !== null) return;
	reportTimer = setInterval(() => console.info(flushProbeLine()), REPORT_INTERVAL_MS);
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
	resetQueueGauges();
}

/** Clears the counts and starts counting. Tests call this once the board has
 *  mounted, so mount-time work is never counted. */
export function resetFlushProbe(): void {
	counts.clear();
	lastFrame = null;
	pendingDraws = [];
	resetQueueGauges();
	armed = true;
}

/** Counts one unit of `name` of flush work, optionally for one card id. */
export function bumpFlush(name: string, cardId?: string): void {
	if (!enabled || !armed) return;
	const key = cardId === undefined ? name : `${name}:${cardId}`;
	counts.set(key, (counts.get(key) ?? 0) + 1);
}

/** Publishes the number of waiting play batches, and the high-water mark. */
export function setQueueDepth(waiting: number): void {
	if (!enabled) return;
	depth = waiting;
	if (waiting > peakDepth) peakDepth = waiting;
}

export function setQueueEnqueued(): void {
	if (!enabled) return;
	enqueued += 1;
}

export function setQueueCompleted(): void {
	if (!enabled) return;
	completed += 1;
}

/** Records one finished beat's wall-clock duration. */
export function recordBeatDuration(ms: number): void {
	if (!enabled || !Number.isFinite(ms)) return;
	beats += 1;
	beatTotalMs += ms;
	if (ms > beatMaxMs) beatMaxMs = ms;
}

export function bumpWatchdogFire(): void {
	if (!enabled) return;
	watchdogFires += 1;
}

/** Publishes the client's current turn and a marker that changes on every turn
 *  OR move, and starts the per-turn depth peak over when the marker moves.
 *
 *  The marker, not the username, is what starts a new turn: a skip, a reverse
 *  or a two-player game gives the same player another turn without the name
 *  ever changing. */
export function setQueueTurn(next: string | null, marker?: string | number | null): void {
	if (!enabled) return;
	const nextMarker = marker === undefined ? null : String(marker);
	if (nextMarker !== null && nextMarker !== turnMarker) {
		turnChanges += 1;
		peakDepth = depth;
	}
	turnMarker = nextMarker;
	turn = next;
}

export function setQueueInput(next: boolean): void {
	if (!enabled) return;
	inputEnabled = next;
}

export function setQueueSpeed(next: number): void {
	if (!enabled) return;
	speed = next;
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

/** The one dev-only line: the last draw frame and the animation queue, both
 *  with the totals behind them. */
export function flushProbeLine(): string {
	const frame = lastFrame;
	const snapshot = flushProbeSnapshot();
	const seconds = Math.max(0.001, snapshot.elapsedMs / 1000);
	const meanMs = snapshot.beats === 0 ? 0 : snapshot.beatTotalMs / snapshot.beats;
	let switches = 0;
	for (const [key, value] of counts) {
		if (key.startsWith("cardMaterialSwitches:")) switches += value;
	}
	return (
		`[flush] draws=${frame?.draws ?? 0} transitions=${frame?.materialIdTransitions ?? 0} ` +
		`materials=${frame?.distinctMaterials ?? 0} maps=${frame?.distinctMaps ?? 0} ` +
		`otherDraws=${frame?.otherDraws ?? 0} totalTransitions=${counts.get("materialIdTransitions") ?? 0} ` +
		`totalCardSwitches=${switches} ` +
		`depth=${snapshot.depth} peak=${snapshot.peakDepth} ` +
		`enq/s=${(snapshot.enqueued / seconds).toFixed(1)} ` +
		`done/s=${(snapshot.completed / seconds).toFixed(1)} ` +
		`beat mean=${meanMs.toFixed(0)}ms max=${snapshot.beatMaxMs.toFixed(0)}ms ` +
		`drops=${snapshot.queueDrops} wild0=${snapshot.wildZeroCreated}/${snapshot.wildZeroDrops} ` +
		`wd=${snapshot.watchdogFires} speed=${snapshot.speed} ` +
		`turn=${snapshot.turn ?? "-"} changes=${snapshot.turnChanges} ` +
		`input=${snapshot.inputEnabled ? "on" : "off"}`
	);
}

export function flushProbeCounts(): Record<string, number> {
	return Object.fromEntries([...counts].sort((a, b) => b[1] - a[1]));
}

export function flushProbeSnapshot(): FlushProbeSnapshot {
	return {
		depth,
		peakDepth,
		enqueued,
		completed,
		beats,
		beatTotalMs,
		beatMaxMs,
		watchdogFires,
		queueDrops: counts.get("queueDrops") ?? 0,
		wildZeroCreated: counts.get("wildZeroCreated") ?? 0,
		wildZeroDrops: counts.get("wildZeroDrops") ?? 0,
		turn,
		turnChanges,
		inputEnabled,
		speed,
		elapsedMs: startedAtMs === 0 ? 0 : nowMs() - startedAtMs
	};
}
