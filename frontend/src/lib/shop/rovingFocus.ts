/**
 * @file rovingFocus.ts
 * @brief A roving tab stop for a list of shop cards: the arrow, Home and End
 * keys move focus between the cards, and the list reports which card now
 * holds the single tab stop.
 */

import type { Attachment } from "svelte/attachments";

export type RovingFocusOptions = {
	/** Matches the focusable card elements inside the list. */
	selector: string;
	/** Called with the index of the card that now holds the tab stop. */
	onactive: (index: number) => void;
	/** True when the cards wrap into rows, so Up and Down step a row. */
	grid?: boolean;
};

/** The cards that share the first card's top edge form one visual row. */
function columnCount(cards: HTMLElement[]): number {
	const firstTop = cards[0]?.offsetTop ?? 0;
	const nextRowStart = cards.findIndex((card) => card.offsetTop !== firstTop);
	return nextRowStart === -1 ? cards.length : nextRowStart;
}

function targetIndex(key: string, current: number, cards: HTMLElement[], grid: boolean) {
	const last = cards.length - 1;
	switch (key) {
		case "ArrowRight":
			return Math.min(current + 1, last);
		case "ArrowLeft":
			return Math.max(current - 1, 0);
		case "Home":
			return 0;
		case "End":
			return last;
		case "ArrowDown":
			return grid ? Math.min(current + columnCount(cards), last) : null;
		case "ArrowUp":
			return grid ? Math.max(current - columnCount(cards), 0) : null;
		default:
			return null;
	}
}

export function rovingFocus(options: RovingFocusOptions): Attachment<HTMLElement> {
	return (node) => {
		const cards = (): HTMLElement[] => [...node.querySelectorAll<HTMLElement>(options.selector)];

		function handleKeydown(event: KeyboardEvent): void {
			const list = cards();
			const current = list.indexOf(event.target as HTMLElement);
			if (current < 0) return;
			const next = targetIndex(event.key, current, list, options.grid === true);
			if (next === null) return;
			event.preventDefault();
			options.onactive(next);
			list[next]?.focus();
		}

		function handleFocusin(event: FocusEvent): void {
			const index = cards().indexOf(event.target as HTMLElement);
			if (index >= 0) options.onactive(index);
		}

		node.addEventListener("keydown", handleKeydown);
		node.addEventListener("focusin", handleFocusin);
		return () => {
			node.removeEventListener("keydown", handleKeydown);
			node.removeEventListener("focusin", handleFocusin);
		};
	};
}
