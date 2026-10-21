// INFO: RFC 6901 pointers and diagnostics, a port of
// `src/match/expr/diagnostic.cpp`.

export const ROOT_POINTER = "/";

export interface Diagnostic {
	file: string;
	pointer: string;
	message: string;
	suggestion: string;
}

// INFO: RFC 6901: `~` escapes to `~0` and `/` escapes to `~1`.
function escapePointerToken(token: string): string {
	let escaped = "";
	for (const character of token) {
		if (character === "~") escaped += "~0";
		else if (character === "/") escaped += "~1";
		else escaped += character;
	}
	return escaped;
}

// INFO: the optimal string alignment distance is the Levenshtein distance with
// one extra rule: a pair of adjacent, swapped characters is a single edit.
function optimalStringAlignmentDistance(left: string, right: string): number {
	if (left === right) return 0;
	const leftLength = left.length;
	const rightLength = right.length;
	if (leftLength === 0) return rightLength;
	if (rightLength === 0) return leftLength;

	let twoRowsBack = new Array<number>(rightLength + 1);
	let previous = new Array<number>(rightLength + 1);
	let current = new Array<number>(rightLength + 1);
	for (let rightIndex = 0; rightIndex <= rightLength; rightIndex += 1) {
		previous[rightIndex] = rightIndex;
	}
	for (let leftIndex = 1; leftIndex <= leftLength; leftIndex += 1) {
		current[0] = leftIndex;
		for (let rightIndex = 1; rightIndex <= rightLength; rightIndex += 1) {
			const cost = left[leftIndex - 1] === right[rightIndex - 1] ? 0 : 1;
			let distance = Math.min(
				previous[rightIndex] + 1,
				current[rightIndex - 1] + 1,
				previous[rightIndex - 1] + cost
			);
			if (
				leftIndex > 1 &&
				rightIndex > 1 &&
				left[leftIndex - 1] === right[rightIndex - 2] &&
				left[leftIndex - 2] === right[rightIndex - 1]
			) {
				distance = Math.min(distance, twoRowsBack[rightIndex - 2] + 1);
			}
			current[rightIndex] = distance;
		}
		[twoRowsBack, previous, current] = [previous, current, twoRowsBack];
	}
	return previous[rightLength];
}

// INFO: appends one JSON pointer token: the first token starts the pointer at
// "/" and later ones are separated by "/". The token is escaped for RFC 6901.
export function appendPointerTokenTo(pointer: string, token: string): string {
	let result = pointer;
	if (result === "" || result === ROOT_POINTER) {
		result = ROOT_POINTER;
		if (token === "") {
			return result + "/";
		}
	} else if (!result.endsWith("/")) {
		result += "/";
	}
	return result + escapePointerToken(token);
}

export function appendPointerToken(pointer: string, token: string): string {
	return appendPointerTokenTo(pointer, token);
}

export function formatDiagnostic(diagnostic: Diagnostic): string {
	let result = `${diagnostic.file}#${diagnostic.pointer}: ${diagnostic.message}`;
	if (diagnostic.suggestion !== "") {
		result += ` (did you mean "${diagnostic.suggestion}")`;
	}
	return result;
}

export function suggestClosest(word: string, candidates: readonly string[]): string {
	if (candidates.length === 0) return "";
	// INFO: a word past the cap cannot be a plausible typo of a short name, and
	// a full distance against it would dominate the search.
	const maximumSuggestedWordLength = 256;
	if (word.length > maximumSuggestedWordLength) return "";
	const threshold = Math.max(1, Math.trunc(word.length / 3));
	const wordLength = word.length;

	let best = "";
	let bestDistance = 0;
	let haveBest = false;
	for (const candidate of candidates) {
		// INFO: a distance is at least the difference of the two lengths, so a
		// candidate outside the threshold can never win and needs no distance.
		const lengthDifference = Math.abs(wordLength - candidate.length);
		if (lengthDifference > threshold) continue;
		const distance = optimalStringAlignmentDistance(word, candidate);
		if (!haveBest || distance < bestDistance) {
			best = candidate;
			bestDistance = distance;
			haveBest = true;
		}
	}
	return bestDistance <= threshold ? best : "";
}
