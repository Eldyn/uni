/**
 * @file compositorDiagnostics.ts
 * @brief Surfaces mod face-composition problems once per kind and message.
 *
 * The compositor drops a contribution whose `when` fails to parse, check or
 * evaluate, whose property cannot resolve, or that ties its band with a sibling
 * and names no unique explicit winner. Dropping keeps the card renderable but
 * hides an authoring mistake, so each distinct `(kind, message)` warns once.
 * Keying on the problem rather than the composed cache key matters: the cache
 * key embeds the visible state, so one broken kind across many card states
 * would otherwise spend the whole budget on itself.
 *
 * Diagnostics carry `defs` text only — kind, slot, owner and expression
 * messages — never card state or player data.
 */

/** @brief Distinct problems that may warn before new ones stay unreported. */
export const MAX_REPORTED_DIAGNOSTICS = 64;

/** @brief The diagnostic fields the reporter reads; `defs` data only. */
export interface CompositorDiagnosticLike {
	message: string;
	phase?: string;
	slot?: string;
	owner?: string;
}

const reported = new Set<string>();
let suppressed = false;

/** @brief Forgets every reported problem; used by tests. */
export function clearCompositorDiagnostics(): void {
	reported.clear();
	suppressed = false;
}

function keyOf(kind: string, diagnostic: CompositorDiagnosticLike): string {
	return `${kind}\u0000${diagnostic.message}`;
}

function describe(kind: string, diagnostic: CompositorDiagnosticLike): string {
	const location = diagnostic.slot ? `${kind}/${diagnostic.slot}` : kind;
	const owner = diagnostic.owner ? ` (${diagnostic.owner})` : "";
	const phase = diagnostic.phase ? `${diagnostic.phase}: ` : "";
	return `${phase}${location}${owner}: ${diagnostic.message}`;
}

/**
 * @brief Warns about one composition's diagnostics, once per kind and message.
 *
 * The set is bounded so a badly authored mod cannot grow it without limit.
 * After the cap one final line says further diagnostics are suppressed; it is
 * logged once for the session.
 */
export function reportCompositorDiagnostics(
	kind: string,
	diagnostics: readonly CompositorDiagnosticLike[]
): void {
	if (diagnostics.length === 0) return;
	const lines: string[] = [];
	let hitCap = false;
	for (const diagnostic of diagnostics) {
		const key = keyOf(kind, diagnostic);
		if (reported.has(key)) continue;
		if (reported.size >= MAX_REPORTED_DIAGNOSTICS) {
			hitCap = true;
			continue;
		}
		reported.add(key);
		lines.push(describe(kind, diagnostic));
	}
	if (lines.length > 0) console.warn(`[faceCompositor] ${lines.join("; ")}`);
	if (hitCap && !suppressed) {
		suppressed = true;
		console.warn(
			`[faceCompositor] further compositor diagnostics suppressed after ${MAX_REPORTED_DIAGNOSTICS} distinct problems`
		);
	}
}
