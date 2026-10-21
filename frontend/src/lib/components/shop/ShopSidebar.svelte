<!-- The marketplace's secondary sidebar: a vertical icon rail matching the main
     navigation. Each section is an icon button with a tooltip and an accessible
     name; the active section takes the accent colour and a left marker. -->
<script module lang="ts">
	export type ShopSection =
		"featured" | "popular" | "new" | "wishlist" | "character" | "table" | "collections" | "rules";

	export interface ShopNavLink {
		id: ShopSection;
		label: string;
	}

	/** The rail's icon per section, from the pixelart icons font. */
	export const SECTION_ICONS: Record<ShopSection, string> = {
		featured: "pixelart-icons-font-home",
		popular: "pixelart-icons-font-star",
		new: "pixelart-icons-font-sparkles",
		wishlist: "pixelart-icons-font-heart",
		character: "pixelart-icons-font-user",
		table: "pixelart-icons-font-card",
		collections: "pixelart-icons-font-library",
		rules: "pixelart-icons-font-script"
	};
</script>

<script lang="ts">
	let {
		active,
		onselect,
		label,
		links
	}: {
		active: ShopSection;
		onselect: (section: ShopSection) => void;
		label: string;
		links: readonly ShopNavLink[];
	} = $props();
</script>

<nav class="shop-sidebar" aria-label={label}>
	{#each links as link (link.id)}
		<button
			type="button"
			class="shop-rail-button"
			data-section={link.id}
			data-active={active === link.id ? "true" : "false"}
			aria-current={active === link.id ? "page" : undefined}
			aria-label={link.label}
			title={link.label}
			onclick={() => onselect(link.id)}
		>
			<i class="pia {SECTION_ICONS[link.id]} text-xl leading-none" aria-hidden="true"></i>
			{#if active === link.id}
				<span class="shop-rail-marker" aria-hidden="true"></span>
			{/if}
		</button>
	{/each}
</nav>

<style>
	.shop-sidebar {
		position: sticky;
		top: 0;
		display: flex;
		flex-direction: column;
		gap: 0.35rem;
		padding: 0.5rem 0.35rem;
		border: 2px solid var(--border);
		/* The secondary sidebar reads one step darker than the main nav rail. */
		background: var(--surface-deep);
	}

	.shop-rail-button {
		position: relative;
		display: grid;
		place-items: center;
		width: 100%;
		height: 2.6rem;
		padding: 0;
		border: none;
		background: none;
		color: var(--text);
		cursor: pointer;
		clip-path: none;
		transition: color 0.12s ease;
	}

	.shop-rail-button:hover,
	.shop-rail-button:focus-visible {
		color: var(--text-h);
	}

	.shop-rail-button[aria-current="page"] {
		color: var(--accent);
	}

	.shop-rail-marker {
		position: absolute;
		top: 0.35rem;
		bottom: 0.35rem;
		left: 0;
		width: 3px;
		background: var(--accent);
	}
</style>
