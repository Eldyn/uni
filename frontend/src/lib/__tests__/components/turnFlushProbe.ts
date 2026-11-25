// Counts what a snapshot makes the 3D board redo: every `T.*` prop effect
// that re-runs stands for one three.js property write in the real renderer.
const counts = new Map<string, number>();
let mounting = "T";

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
}

export function totalCount(prefix = ""): number {
	let total = 0;
	for (const [label, value] of counts) if (label.startsWith(prefix)) total += value;
	return total;
}

export function snapshotCounts(): Record<string, number> {
	return Object.fromEntries([...counts].sort((a, b) => b[1] - a[1]));
}
