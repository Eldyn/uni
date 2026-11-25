// Counts what a snapshot makes the 3D board redo: every `T.*` prop effect
// that re-runs stands for one three.js property write in the real renderer,
// and the flush probe counts the per-card work that leaves no trace in three.
import {
	enableFlushProbe,
	resetFlushProbe,
	flushProbeCounts
} from "$components/game/animation/flushProbe";

const counts = new Map<string, number>();
let mounting = "T";

enableFlushProbe();

export function setMountingName(name: string): void {
	mounting = name;
}

export function mountingName(): string {
	return mounting;
}

export function bump(label: string): void {
	counts.set(label, (counts.get(label) ?? 0) + 1);
}

export function resetCounts(): void {
	counts.clear();
	resetFlushProbe();
}

export function totalCount(prefix = ""): number {
	let total = 0;
	for (const [label, value] of counts) if (label.startsWith(prefix)) total += value;
	return total;
}

/** How many card-mesh props were written: every `CardMesh3D.<prop>` bump that
 *  is not a mount or a destroy. */
export function propWrites(): number {
	let total = 0;
	for (const [label, value] of counts) {
		if (!label.startsWith("CardMesh3D.")) continue;
		if (label === "CardMesh3D.mount" || label === "CardMesh3D.destroy") continue;
		total += value;
	}
	return total;
}

/** Every counted write plus the flush probe's per-card work counters. */
export function snapshotCounts(): Record<string, number> {
	const merged = new Map([...counts, ...Object.entries(flushProbeCounts())]);
	return Object.fromEntries([...merged].sort((a, b) => b[1] - a[1]));
}

/** The total of one probe counter across every card it was counted for. */
export function flushTotal(name: string): number {
	let total = 0;
	for (const [key, value] of Object.entries(flushProbeCounts())) {
		if (key === name || key.startsWith(`${name}:`)) total += value;
	}
	return total;
}
