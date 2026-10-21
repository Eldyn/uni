/**
 * @file compositorDiagnostics.ts
 * @brief Surfaces mod face-composition problems once per composed face.
 *
 * The compositor drops a contribution whose `when` fails to parse, check or
 * evaluate, whose property cannot resolve, or that ties its band with a sibling
 * and names no unique explicit winner. Dropping keeps the card renderable but
 * hides an authoring mistake, so each distinct composition warns once. The
 * cache key pins a warning to the defs generation and the visible state, so a
 * recomposition of the same face does not repeat it.
 *
 * Diagnostics carry `defs` text only — slot names, owner ids and expression
 * messages — never card state or player data.
 */

/** @brief Composed faces that may warn before new keys stay unreported. */
export const MAX_REPORTED_COMPOSITIONS = 64;

const reported = new Set<string>();

/** @brief Forgets every reported composition; used by tests. */
export function clearCompositorDiagnostics(): void {
	reported.clear();
}

/**
 * @brief Warns about one composition's diagnostics, once per cache key.
 *
 * The set is bounded so a match full of distinct broken cards cannot grow it
 * without limit: after the cap, later compositions stay silent.
 */
export function reportCompositorDiagnostics(
	cacheKey: string,
	diagnostics: readonly { message: string }[]
): void {
	if (diagnostics.length === 0) return;
	if (reported.has(cacheKey)) return;
	if (reported.size >= MAX_REPORTED_COMPOSITIONS) return;
	reported.add(cacheKey);
	const messages = diagnostics.map((diagnostic) => diagnostic.message);
	console.warn(`[faceCompositor] ${messages.join("; ")}`);
}
