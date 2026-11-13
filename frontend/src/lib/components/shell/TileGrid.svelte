<script module lang="ts">
	export interface GridTile {
		id: string;
		label: string;
		icon: string;
		disabled?: boolean;
		active?: boolean;
	}
</script>

<script lang="ts">
	/**
	 * @file TileGrid.svelte
	 * @brief Keyboard-navigable 3-column grid of square tiles with a single tab
	 * stop. Positioning is left to the host.
	 */
	import { onMount } from "svelte";
	import type { Attachment } from "svelte/attachments";
	import { fitMenuLabel, menuLabelFontSizePx } from "./menuLabelSize";

	interface Props {
		tiles: GridTile[];
		ariaLabel: string;
		onSelect: (id: string) => void;
	}

	let { tiles, ariaLabel, onSelect }: Props = $props();

	/** Index of the last tile that took focus. */
	let focused = $state(0);
	let tileEls: HTMLButtonElement[] = $state([]);

	function enabledIndexes(): number[] {
		return tiles.reduce<number[]>((acc, tile, index) => {
			if (!tile.disabled) acc.push(index);
			return acc;
		}, []);
	}

	/** Holder of the grid's single tab stop; falls back when `tiles` changes under `focused`. */
	const tabStop = $derived(
		tiles[focused] && !tiles[focused].disabled ? focused : (enabledIndexes()[0] ?? -1)
	);

	function focusTile(index: number | undefined): void {
		if (index === undefined || index < 0) return;
		focused = index;
		tileEls[index]?.focus();
	}

	function moveHorizontal(step: number): void {
		const enabled = enabledIndexes();
		if (enabled.length === 0) return;
		const position = enabled.indexOf(tabStop);
		const next = (position + step + enabled.length) % enabled.length;
		focusTile(enabled[next]);
	}

	/** One row is 3 columns; stay put when the target slot is empty. */
	function moveVertical(offset: number): void {
		const target = tabStop + offset;
		if (target < 0 || target >= tiles.length || tiles[target].disabled) return;
		focusTile(target);
	}

	function activate(index: number): void {
		const tile = tiles[index];
		if (!tile || tile.disabled) return;
		tileEls[index]?.click();
	}

	function handleKeydown(event: KeyboardEvent): void {
		switch (event.key) {
			case "ArrowRight":
				event.preventDefault();
				moveHorizontal(1);
				break;
			case "ArrowLeft":
				event.preventDefault();
				moveHorizontal(-1);
				break;
			case "ArrowDown":
				event.preventDefault();
				moveVertical(3);
				break;
			case "ArrowUp":
				event.preventDefault();
				moveVertical(-3);
				break;
			case "Home":
				event.preventDefault();
				focusTile(enabledIndexes()[0]);
				break;
			case "End": {
				event.preventDefault();
				const enabled = enabledIndexes();
				focusTile(enabled[enabled.length - 1]);
				break;
			}
			case "Enter":
			case " ": {
				const trigger = (event.target as HTMLElement | null)?.closest<HTMLButtonElement>(
					'[role="menuitem"]'
				);
				if (!trigger) break;
				event.preventDefault();
				activate(tileEls.indexOf(trigger));
				break;
			}
		}
	}

	function select(tile: GridTile): void {
		if (tile.disabled) return;
		onSelect(tile.id);
	}

	/**
	 * Fits a label to its tile once it is laid out, again when the pixel fonts
	 * have loaded, and again when the tile size follows the root font size.
	 */
	function fitToTile(label: string): Attachment<HTMLElement> {
		return (node) => {
			void label;
			const tile = node.parentElement;
			if (!tile) return;
			const refit = () => fitMenuLabel(node, tile);
			refit();
			let attached = true;
			document.fonts?.ready.then(() => {
				if (attached) refit();
			});
			const observer = typeof ResizeObserver === "undefined" ? null : new ResizeObserver(refit);
			observer?.observe(tile);
			return () => {
				attached = false;
				observer?.disconnect();
			};
		};
	}

	onMount(() => {
		focusTile(enabledIndexes()[0]);
	});
</script>

<div class="menu-grid" role="menu" aria-label={ariaLabel} tabindex="-1" onkeydown={handleKeydown}>
	{#each tiles as tile, index (tile.id)}
		<button
			type="button"
			role="menuitem"
			class="menu-tile font-tiny"
			aria-disabled={tile.disabled ? "true" : undefined}
			aria-current={tile.active ? "true" : undefined}
			tabindex={index === tabStop ? 0 : -1}
			bind:this={tileEls[index]}
			onfocus={() => (focused = index)}
			onclick={() => select(tile)}
		>
			<i class="pia {tile.icon} text-xl leading-none" aria-hidden="true"></i>
			<span
				class="menu-tile-label"
				style="font-size: {menuLabelFontSizePx(tile.label)}px"
				{@attach fitToTile(tile.label)}>{tile.label}</span
			>
		</button>
	{/each}
</div>

<style>
	/* INFO: each tile is about one nav-bar button: a small filled square. */
	.menu-grid {
		display: grid;
		grid-template-columns: repeat(3, var(--menu-tile-size));
		gap: 0;
		--menu-tile-size: 5rem;
	}

	.menu-tile {
		display: flex;
		flex-direction: column;
		align-items: center;
		justify-content: center;
		gap: var(--space-1);
		width: var(--menu-tile-size);
		aspect-ratio: 1;
		min-width: 0;
		padding: var(--space-1);
		background: var(--surface-deep);
		border: 0;
		border-radius: 0;
		/* INFO: the global button rule notches every corner; tiles are square. */
		clip-path: none;
		outline: none;
		color: var(--text);
		cursor: pointer;
		transition: color 0.12s ease;
	}
	.menu-tile:hover,
	.menu-tile:focus-visible,
	.menu-tile[aria-current="true"] {
		outline: none;
		box-shadow: inset 0 0 0 2px var(--accent);
		color: var(--text-h);
	}
	.menu-tile[aria-disabled="true"] {
		opacity: 0.5;
		cursor: not-allowed;
	}

	.menu-tile-label {
		min-width: 0;
		text-align: center;
		overflow-wrap: break-word;
		line-height: 1.1;
	}
</style>
