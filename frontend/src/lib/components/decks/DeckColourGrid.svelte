<!-- The deck's card counts, drawn with the real card faces. Two views: one
     row per face with an "N per colour" count, and the granular list grouped
     by colour with one count per card. Hovering a card lifts it the way a
     hand card lifts in the match and counts its copies up at 12 fps. -->
<script lang="ts">
	import { onDestroy } from "svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import CardSkinFace from "$components/shop/CardSkinFace.svelte";
	import { CARD_HOVER_SCALE } from "$components/game/three/units";
	import {
		faceRows,
		groupKindsByColour,
		rowCount,
		setRowCount,
		type DeckCardKind,
		type DeckColourGroup,
		type DeckFaceRow
	} from "$lib/decks/deckColours";
	import type { GalleryColour } from "$lib/shop/skinGallery";

	let {
		kinds,
		cards,
		disabled = false,
		onchange
	}: {
		/** Every kind id the base deck lists. */
		kinds: string[];
		/** The current counts, keyed by kind id. */
		cards: Record<string, number>;
		disabled?: boolean;
		/** Receives the whole next counts map. */
		onchange: (next: Record<string, number>) => void;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const rows = $derived(faceRows(kinds));
	const groups = $derived(groupKindsByColour(kinds));

	type CountView = "per_colour" | "by_colour";
	let chosenView = $state<CountView | null>(null);
	const view = $derived<CountView>(chosenView ?? (rows.length > 0 ? "per_colour" : "by_colour"));

	/** Frames per second of the hover count, the pixel-art animation rate. */
	const COUNT_FPS = 12;
	const COUNT_FRAME_MS = 1000 / COUNT_FPS;

	let hovered = $state<string | null>(null);
	let shownCount = $state(0);
	let countTimer: ReturnType<typeof setInterval> | null = null;
	/** Bumps on every step so the count badge replays its pop. */
	let bump = $state<Record<string, number>>({});

	function reducedMotion(): boolean {
		return (
			typeof window !== "undefined" &&
			typeof window.matchMedia === "function" &&
			window.matchMedia("(prefers-reduced-motion: reduce)").matches
		);
	}

	function stopCount(): void {
		if (countTimer !== null) clearInterval(countTimer);
		countTimer = null;
	}

	function startHover(id: string, target: number): void {
		stopCount();
		hovered = id;
		if (reducedMotion() || target <= 0) {
			shownCount = target;
			return;
		}
		shownCount = 0;
		const perFrame = Math.max(1, Math.ceil(target / COUNT_FPS));
		countTimer = setInterval(() => {
			shownCount = Math.min(target, shownCount + perFrame);
			if (shownCount >= target) stopCount();
		}, COUNT_FRAME_MS);
	}

	function endHover(id: string): void {
		if (hovered !== id) return;
		stopCount();
		hovered = null;
	}

	onDestroy(stopCount);

	function shown(id: string, count: number): number {
		return hovered === id ? shownCount : count;
	}

	function markBump(id: string): void {
		bump = { ...bump, [id]: (bump[id] ?? 0) + 1 };
		if (hovered === id) stopCount();
	}

	function rowId(row: DeckFaceRow): string {
		return `face:${row.face}`;
	}

	function stepRow(row: DeckFaceRow, delta: number): void {
		const current = rowCount(row, cards);
		const start = current ?? Math.max(...row.kinds.map((card) => cards[card.kind] ?? 0));
		onchange(setRowCount(row, cards, start + delta));
		markBump(rowId(row));
		const next = rowCount(row, setRowCount(row, cards, start + delta)) ?? 0;
		if (hovered === rowId(row)) shownCount = next;
	}

	function setRow(row: DeckFaceRow, raw: string): void {
		const parsed = Number.parseInt(raw, 10);
		onchange(setRowCount(row, cards, Number.isFinite(parsed) ? parsed : 0));
	}

	function stepCard(kind: string, delta: number): void {
		const next = Math.max(0, (cards[kind] ?? 0) + delta);
		onchange({ ...cards, [kind]: next });
		markBump(kind);
		if (hovered === kind) shownCount = next;
	}

	function setCard(kind: string, raw: string): void {
		const parsed = Number.parseInt(raw, 10);
		onchange({ ...cards, [kind]: Number.isFinite(parsed) && parsed > 0 ? parsed : 0 });
	}

	function faceColour(card: DeckCardKind): GalleryColour {
		return card.colour ?? "white";
	}

	function faceLabel(row: DeckFaceRow): string {
		if (row.face === "skip") return m.decks_editor_face_skip({}, { locale });
		if (row.face === "reverse") return m.decks_editor_face_reverse({}, { locale });
		if (row.face === "+2") return m.decks_editor_face_draw_two({}, { locale });
		if (row.face === "jolly") return m.decks_editor_face_wild({}, { locale });
		if (row.face === "jolly_draw4") return m.decks_editor_face_wild_draw_four({}, { locale });
		return row.face;
	}

	function groupLabel(group: DeckColourGroup): string {
		switch (group) {
			case "red":
				return m.decks_editor_group_red({}, { locale });
			case "yellow":
				return m.decks_editor_group_yellow({}, { locale });
			case "green":
				return m.decks_editor_group_green({}, { locale });
			case "blue":
				return m.decks_editor_group_blue({}, { locale });
			case "wild":
				return m.decks_editor_group_wild({}, { locale });
			default:
				return m.decks_editor_group_other({}, { locale });
		}
	}

	function groupTotal(list: DeckCardKind[]): number {
		return list.reduce((sum, card) => sum + (cards[card.kind] ?? 0), 0);
	}
</script>

<div class="deck-colour-grid" style="--hover-scale: {CARD_HOVER_SCALE}">
	<div
		class="deck-view-switch"
		role="radiogroup"
		aria-label={m.decks_editor_view_label({}, { locale })}
	>
		<button
			type="button"
			role="radio"
			class="deck-view-option font-tiny"
			aria-checked={view === "per_colour"}
			disabled={rows.length === 0}
			onclick={() => (chosenView = "per_colour")}
		>
			{m.decks_editor_view_per_colour({}, { locale })}
		</button>
		<button
			type="button"
			role="radio"
			class="deck-view-option font-tiny"
			aria-checked={view === "by_colour"}
			onclick={() => (chosenView = "by_colour")}
		>
			{m.decks_editor_view_by_colour({}, { locale })}
		</button>
	</div>

	{#if view === "per_colour"}
		<ul class="deck-face-rows">
			{#each rows as row (row.face)}
				{@const count = rowCount(row, cards)}
				{@const id = rowId(row)}
				{@const label = faceLabel(row)}
				<li class="deck-face-row" data-face={row.face}>
					<div
						class="deck-card-hover deck-face-fan"
						class:deck-card-lifted={hovered === id}
						role="presentation"
						onpointerenter={() => startHover(id, count ?? 0)}
						onpointerleave={() => endHover(id)}
					>
						{#each row.kinds as card, index (card.kind)}
							<span class="deck-fan-card" style="--fan-index: {index}">
								<CardSkinFace asset={null} face={row.face} colour={faceColour(card)} scale={1} />
							</span>
						{/each}
						{#key bump[id] ?? 0}
							<span class="deck-count-badge font-tiny" data-testid="deck-count-badge">
								×{count === null ? "?" : shown(id, count)}
							</span>
						{/key}
					</div>
					<div class="deck-face-meta">
						<span class="deck-face-label font-tiny">{label}</span>
						<span class="deck-face-note font-tiny">
							{#if count === null}
								{m.decks_editor_row_mixed({}, { locale })}
							{:else if row.wild}
								{m.decks_editor_row_total({ count }, { locale })}
							{:else}
								{m.decks_editor_row_per_colour({ count }, { locale })}
							{/if}
						</span>
					</div>
					<div class="deck-stepper">
						<button
							type="button"
							class="deck-step"
							disabled={disabled || count === 0}
							aria-label={m.decks_editor_row_fewer({ face: label }, { locale })}
							onclick={() => stepRow(row, -1)}>−</button
						>
						<input
							class="deck-control deck-card-input font-tiny"
							type="number"
							min="0"
							step="1"
							value={count ?? ""}
							{disabled}
							aria-label={m.decks_editor_row_count({ face: label }, { locale })}
							oninput={(event) => setRow(row, event.currentTarget.value)}
						/>
						<button
							type="button"
							class="deck-step"
							{disabled}
							aria-label={m.decks_editor_row_more({ face: label }, { locale })}
							onclick={() => stepRow(row, 1)}>+</button
						>
					</div>
				</li>
			{/each}
		</ul>
	{:else}
		<div class="deck-colour-groups">
			{#each groups as entry (entry.group)}
				<section class="deck-colour-group" data-group={entry.group}>
					<h4 class="deck-colour-heading font-tiny">
						<span class="deck-colour-chip" aria-hidden="true"></span>
						{groupLabel(entry.group)}
						<span class="deck-colour-total">
							{m.decks_editor_group_total({ count: groupTotal(entry.cards) }, { locale })}
						</span>
					</h4>
					<ul class="deck-card-tiles">
						{#each entry.cards as card (card.kind)}
							{@const count = cards[card.kind] ?? 0}
							<li class="deck-card-tile">
								<div
									class="deck-card-hover"
									class:deck-card-lifted={hovered === card.kind}
									role="presentation"
									onpointerenter={() => startHover(card.kind, count)}
									onpointerleave={() => endHover(card.kind)}
								>
									{#if card.face !== null}
										<CardSkinFace
											asset={null}
											face={card.face}
											colour={faceColour(card)}
											scale={1}
										/>
									{:else}
										<span class="deck-card-blank font-tiny">{card.kind}</span>
									{/if}
									{#key bump[card.kind] ?? 0}
										<span class="deck-count-badge font-tiny">×{shown(card.kind, count)}</span>
									{/key}
								</div>
								<span class="deck-card-kind font-tiny">{card.kind}</span>
								<div class="deck-stepper">
									<button
										type="button"
										class="deck-step"
										disabled={count <= 0 || disabled}
										aria-label={m.decks_editor_card_fewer({ kind: card.kind }, { locale })}
										onclick={() => stepCard(card.kind, -1)}>−</button
									>
									<input
										class="deck-control deck-card-input font-tiny"
										type="number"
										min="0"
										step="1"
										value={count}
										{disabled}
										aria-label={m.decks_editor_card_count({ kind: card.kind }, { locale })}
										oninput={(event) => setCard(card.kind, event.currentTarget.value)}
									/>
									<button
										type="button"
										class="deck-step"
										{disabled}
										aria-label={m.decks_editor_card_more({ kind: card.kind }, { locale })}
										onclick={() => stepCard(card.kind, 1)}>+</button
									>
								</div>
								<span class="deck-card-group-bar" aria-hidden="true"></span>
							</li>
						{/each}
					</ul>
				</section>
			{/each}
		</div>
	{/if}
</div>

<style>
	.deck-colour-grid {
		display: flex;
		flex-direction: column;
		gap: var(--space-3, 12px);
	}

	.deck-view-switch {
		display: inline-flex;
		gap: var(--space-1, 4px);
		align-self: flex-start;
	}

	.deck-view-option {
		padding: var(--space-1, 4px) var(--space-3, 12px);
		color: var(--text);
		background: var(--surface-deep);
		border: none;
		cursor: pointer;
		clip-path: var(--notch-clip);
	}

	.deck-view-option[aria-checked="true"] {
		color: var(--text-h);
		background: var(--surface-violet);
	}

	.deck-view-option:disabled {
		opacity: 0.5;
		cursor: default;
	}

	.deck-face-rows,
	.deck-card-tiles {
		list-style: none;
		margin: 0;
		padding: 0;
	}

	.deck-face-rows {
		display: grid;
		grid-template-columns: repeat(auto-fill, minmax(240px, 1fr));
		gap: var(--space-2, 8px);
	}

	.deck-face-row {
		display: grid;
		grid-template-columns: auto 1fr auto;
		align-items: center;
		gap: var(--space-3, 12px);
		padding: var(--space-2, 8px);
		background: var(--surface-deep);
		clip-path: var(--notch-clip);
	}

	.deck-face-meta {
		display: flex;
		flex-direction: column;
		gap: var(--space-1, 4px);
		min-width: 0;
	}

	.deck-face-label {
		color: var(--text-h);
	}

	.deck-face-note {
		color: var(--text);
	}

	/* INFO: the lift mirrors the hand hover: back.out in, power2.out back,
	   0.15 s each way, scale CARD_HOVER_SCALE (cardRegistry, three/units). */
	.deck-card-hover {
		position: relative;
		display: inline-flex;
		transition: transform 150ms cubic-bezier(0.33, 1, 0.68, 1);
		transform-origin: 50% 100%;
	}

	.deck-card-lifted {
		z-index: 1;
		transform: translateY(-6px) scale(var(--hover-scale));
		transition: transform 150ms cubic-bezier(0.34, 1.56, 0.64, 1);
	}

	.deck-face-fan {
		width: calc(43px + 3 * 10px);
		height: 60px;
	}

	.deck-fan-card {
		position: absolute;
		top: 0;
		left: calc(var(--fan-index) * 10px);
		filter: drop-shadow(1px 1px 0 var(--pixel-shadow));
		transition: left 150ms var(--ease-step, steps(4, jump-end));
	}

	.deck-card-lifted .deck-fan-card {
		left: calc(var(--fan-index) * 14px);
	}

	.deck-count-badge {
		position: absolute;
		right: -6px;
		bottom: -6px;
		padding: 0 var(--space-1, 4px);
		color: var(--bg);
		background: var(--gold);
		box-shadow: 1px 1px 0 var(--pixel-shadow);
		animation: deck-count-pop 250ms steps(3, jump-end);
	}

	@keyframes deck-count-pop {
		0% {
			transform: scale(1.6);
		}
		100% {
			transform: scale(1);
		}
	}

	.deck-colour-groups {
		display: flex;
		flex-direction: column;
		gap: var(--space-3, 12px);
	}

	.deck-colour-group[data-group="red"] {
		--group-colour: var(--redCard);
	}
	.deck-colour-group[data-group="yellow"] {
		--group-colour: var(--yellowCard);
	}
	.deck-colour-group[data-group="green"] {
		--group-colour: var(--greenCard);
	}
	.deck-colour-group[data-group="blue"] {
		--group-colour: var(--blueCard);
	}
	.deck-colour-group[data-group="wild"] {
		--group-colour: var(--accent);
	}
	.deck-colour-group[data-group="other"] {
		--group-colour: var(--text);
	}

	.deck-colour-heading {
		display: flex;
		align-items: center;
		gap: var(--space-2, 8px);
		margin: 0 0 var(--space-2, 8px);
		color: var(--text-h);
	}

	.deck-colour-chip {
		width: 8px;
		height: 8px;
		background: var(--group-colour);
	}

	.deck-colour-total {
		margin-left: auto;
		color: var(--text);
	}

	.deck-card-tiles {
		display: grid;
		grid-template-columns: repeat(auto-fill, minmax(112px, 1fr));
		gap: var(--space-2, 8px);
	}

	.deck-card-tile {
		position: relative;
		display: flex;
		flex-direction: column;
		align-items: center;
		gap: var(--space-1, 4px);
		padding: var(--space-2, 8px);
		background: var(--surface-deep);
		clip-path: var(--notch-clip);
	}

	/* INFO: inset to the notch's bottom ledge so the colour bar is not cut by
	   the corner clip the way a border-bottom on the tile was. */
	.deck-card-group-bar {
		position: absolute;
		bottom: 0;
		left: 4px;
		right: 4px;
		height: 2px;
		background: var(--group-colour);
	}

	.deck-card-blank {
		display: flex;
		align-items: center;
		justify-content: center;
		width: 43px;
		height: 60px;
		overflow: hidden;
		color: var(--text);
		background: var(--surface-2);
		word-break: break-all;
		font-size: 8px;
	}

	.deck-card-kind {
		max-width: 100%;
		overflow: hidden;
		color: var(--text);
		text-overflow: ellipsis;
		white-space: nowrap;
	}

	.deck-stepper {
		display: flex;
		align-items: center;
		gap: var(--space-1, 4px);
	}

	.deck-step {
		width: 44px;
		height: 44px;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.1rem;
		color: var(--text-h);
		background: var(--surface);
		border: 1px solid var(--border);
		cursor: pointer;
	}

	.deck-step:disabled {
		opacity: 0.5;
		cursor: not-allowed;
	}

	.deck-control {
		min-width: 0;
		min-height: 44px;
		padding: 0.35rem 0.45rem;
		border: 1px solid var(--surface);
		border-radius: 0;
		background: var(--surface);
		color: var(--text-h);
	}

	.deck-card-input {
		width: 3.5rem;
		text-align: center;
	}

	@media (prefers-reduced-motion: reduce) {
		.deck-card-hover,
		.deck-card-lifted,
		.deck-fan-card {
			transition: none;
		}
		.deck-card-lifted {
			transform: none;
		}
		.deck-count-badge {
			animation: none;
		}
	}
</style>
