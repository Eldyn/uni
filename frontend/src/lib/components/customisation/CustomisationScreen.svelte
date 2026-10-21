<!-- The customisation hub: the Bedrock-style shelf. The left panel holds the
     "For you" suggestion row and the category list; the right panel holds the
     live avatar preview, the selected category's content and its description.
     Category contents are placeholder rows here; the item tiles land later. -->
<script lang="ts">
	import { onMount } from "svelte";
	import AvatarStage from "$components/shop/AvatarStage.svelte";
	import ShopBackdrop from "$components/shop/ShopBackdrop.svelte";
	import { HOME_BACKGROUND_HINT_CSS } from "$lib/shaders/homePalette";
	import { defaultLoadout } from "$lib/avatar/defaultLoadout";
	import { storeAvatar } from "$stores/avatar.svelte";
	import { storeAuth } from "$stores/auth.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import * as messages from "$lib/paraglide/messages.js";

	type CategoryId =
		| "bases"
		| "hairs"
		| "eyes"
		| "mouths"
		| "facial_hair"
		| "bodywear"
		| "motifs"
		| "sets"
		| "table"
		| "rules";

	interface CategoryDef {
		id: CategoryId;
		key: string;
		fallback: string;
	}

	/** The avatar categories, in shelf order. */
	const AVATAR_CATEGORIES: CategoryDef[] = [
		{ id: "bases", key: "customisation_cat_bases", fallback: "Bases" },
		{ id: "hairs", key: "customisation_cat_hairs", fallback: "Hairs" },
		{ id: "eyes", key: "customisation_cat_eyes", fallback: "Eyes" },
		{ id: "mouths", key: "customisation_cat_mouths", fallback: "Mouths" },
		{ id: "facial_hair", key: "customisation_cat_facial_hair", fallback: "Facial hair" },
		{ id: "bodywear", key: "customisation_cat_bodywear", fallback: "Bodywear" },
		{ id: "motifs", key: "customisation_cat_motifs", fallback: "Motifs" },
		{ id: "sets", key: "customisation_cat_sets", fallback: "Sets" }
	];

	/** The table sub-categories, shown inside the Table category's content. */
	const TABLE_CATEGORIES: CategoryDef[] = [
		{ id: "table", key: "customisation_table_card_face", fallback: "Card face" },
		{ id: "table", key: "customisation_table_card_back", fallback: "Card back" },
		{ id: "table", key: "customisation_table_playmat", fallback: "Playmat" }
	];

	const TABLE_CATEGORY: CategoryDef = {
		id: "table",
		key: "customisation_cat_table",
		fallback: "Table"
	};

	const RULES_CATEGORY: CategoryDef = {
		id: "rules",
		key: "customisation_cat_rules",
		fallback: "Rules"
	};

	/** Resolve a customisation message key, falling back to its English default. */
	function customisationText(key: string, fallback: string, locale: string): string {
		const translate = (messages as Record<string, unknown>)[key];
		if (typeof translate !== "function") return fallback;
		const value = (translate as (inputs: object, options: { locale: string }) => unknown)(
			{},
			{ locale }
		);
		return typeof value === "string" && value.length > 0 ? value : fallback;
	}

	const locale = $derived(storeI18n.locale);

	function label(def: CategoryDef): string {
		return customisationText(def.key, def.fallback, locale);
	}

	const CATEGORIES = $derived([...AVATAR_CATEGORIES, TABLE_CATEGORY, RULES_CATEGORY]);
	const tableCategories = $derived(
		TABLE_CATEGORIES.map((def) => ({ id: def.key, label: label(def) }))
	);

	let activeCategory = $state<CategoryId>("bases");

	const activeLabel = $derived(
		label(CATEGORIES.find((category) => category.id === activeCategory) ?? CATEGORIES[0])
	);

	const forYouLabel = $derived(customisationText("customisation_for_you", "For you", locale));
	const categoriesLabel = $derived(
		customisationText("customisation_categories", "Customisation categories", locale)
	);
	const previewLabel = $derived(customisationText("customisation_preview", "Preview", locale));
	const descriptionLabel = $derived(
		customisationText("customisation_description", "Description", locale)
	);
	const descriptionEmpty = $derived(
		customisationText(
			"customisation_description_empty",
			"Choose a category to see its items.",
			locale
		)
	);
	const placeholderLabel = $derived(
		customisationText("customisation_placeholder", "Items coming soon.", locale)
	);

	const previewLoadout = $derived(storeAvatar.loadout ?? defaultLoadout());

	function selectCategory(id: CategoryId): void {
		activeCategory = id;
	}

	onMount(() => {
		// INFO: the App hydrates the loadout after the session check; this covers
		// a cold deep link on the hub before that effect has run.
		if (storeAuth.isLoggedIn && storeAvatar.loadout === null && storeAvatar.status === "idle") {
			void storeAvatar.fetchMine();
		}
	});
</script>

{#snippet placeholderRow(name: string)}
	<div class="customisation-placeholder-row" data-placeholder={name} aria-hidden="true">
		{#each Array.from({ length: 6 }) as _, index (index)}
			<span class="customisation-placeholder-tile"></span>
		{/each}
	</div>
{/snippet}

<div class="customisation-screen" style:background-color={HOME_BACKGROUND_HINT_CSS}>
	<ShopBackdrop dim={0.45} />

	<div class="customisation-shelf">
		<aside class="customisation-left">
			<section class="customisation-suggestions" aria-label={forYouLabel}>
				<h2 class="customisation-section-title font-heading">{forYouLabel}</h2>
				{@render placeholderRow("suggestions")}
			</section>

			<nav class="customisation-categories" aria-label={categoriesLabel}>
				{#each AVATAR_CATEGORIES as category (category.id)}
					<button
						type="button"
						class="customisation-category font-tiny"
						data-category={category.id}
						aria-current={activeCategory === category.id ? "page" : undefined}
						onclick={() => selectCategory(category.id)}
					>
						{label(category)}
					</button>
				{/each}

				<hr class="customisation-divider" />

				<button
					type="button"
					class="customisation-category font-tiny"
					data-category={TABLE_CATEGORY.id}
					aria-current={activeCategory === TABLE_CATEGORY.id ? "page" : undefined}
					onclick={() => selectCategory(TABLE_CATEGORY.id)}
				>
					{label(TABLE_CATEGORY)}
				</button>

				<button
					type="button"
					class="customisation-category font-tiny"
					data-category={RULES_CATEGORY.id}
					aria-current={activeCategory === RULES_CATEGORY.id ? "page" : undefined}
					onclick={() => selectCategory(RULES_CATEGORY.id)}
				>
					{label(RULES_CATEGORY)}
				</button>
			</nav>
		</aside>

		<div class="customisation-right">
			<section
				class="customisation-preview"
				aria-label={previewLabel}
				data-preview-shape={previewLoadout.shape}
				data-preview-skin={previewLoadout.skin}
			>
				<AvatarStage loadout={previewLoadout} />
			</section>

			<section
				class="customisation-content"
				aria-label={activeLabel}
				data-active-category={activeCategory}
			>
				<h2 class="customisation-section-title font-heading">{activeLabel}</h2>
				<p class="customisation-placeholder-note font-tiny">{placeholderLabel}</p>

				{#if activeCategory === "table"}
					{#each tableCategories as tableCategory (tableCategory.id)}
						<div class="customisation-table-group">
							<h3 class="customisation-table-title font-tiny">{tableCategory.label}</h3>
							{@render placeholderRow(tableCategory.id)}
						</div>
					{/each}
				{:else}
					{@render placeholderRow(activeCategory)}
				{/if}
			</section>

			<section class="customisation-description" aria-label={descriptionLabel}>
				<h2 class="customisation-section-title font-heading">{descriptionLabel}</h2>
				<p class="customisation-description-text font-tiny">{descriptionEmpty}</p>
			</section>
		</div>
	</div>
</div>

<style>
	.customisation-screen {
		position: relative;
		display: flex;
		flex-direction: column;
		/* Fill the shell's main pane and scroll inside it, so the shader
		   backdrop and the shelf never spill past the TopBar/NavBar chrome. */
		height: 100%;
		min-height: 0;
		overflow-y: auto;
		padding: 1rem;
	}

	.customisation-shelf {
		position: relative;
		z-index: 1;
		display: grid;
		grid-template-columns: minmax(13rem, 17rem) minmax(0, 1fr);
		gap: 1rem;
		align-items: start;
	}

	.customisation-left {
		position: sticky;
		top: 0;
		display: flex;
		flex-direction: column;
		gap: 1rem;
		padding: 0.75rem;
		border: 2px solid var(--border);
		background: color-mix(in srgb, var(--surface-deep) 82%, transparent);
	}

	.customisation-right {
		display: flex;
		flex-direction: column;
		gap: 1rem;
		min-width: 0;
	}

	.customisation-section-title {
		margin: 0;
		color: var(--text-h);
		font-size: var(--text-small);
		letter-spacing: 0.06em;
		text-transform: uppercase;
	}

	.customisation-suggestions {
		display: flex;
		flex-direction: column;
		gap: 0.5rem;
	}

	.customisation-categories {
		display: flex;
		flex-direction: column;
		gap: 0.2rem;
	}

	.customisation-category {
		width: 100%;
		padding: 0.5rem 0.6rem;
		border: none;
		border-left: 3px solid transparent;
		border-radius: 0;
		background: transparent;
		clip-path: none;
		color: var(--text);
		text-align: left;
		cursor: pointer;
		transition:
			color 0.12s ease,
			background 0.12s ease;
	}

	.customisation-category:hover,
	.customisation-category:focus-visible {
		background: color-mix(in srgb, var(--surface) 70%, transparent);
		color: var(--text-h);
	}

	.customisation-category[aria-current="page"] {
		border-left-color: var(--accent);
		background: color-mix(in srgb, var(--surface) 85%, transparent);
		color: var(--accent);
	}

	.customisation-divider {
		width: 100%;
		margin: 0.35rem 0;
		border: 0;
		border-top: 2px solid var(--border);
	}

	.customisation-preview {
		height: clamp(16rem, 42vh, 30rem);
		min-height: 16rem;
		overflow: hidden;
		border: 2px solid var(--border);
		background: color-mix(in srgb, var(--surface-deep) 82%, transparent);
	}

	.customisation-content,
	.customisation-description {
		display: flex;
		flex-direction: column;
		gap: 0.6rem;
		padding: 0.85rem;
		border: 2px solid var(--border);
		background: color-mix(in srgb, var(--surface-deep) 82%, transparent);
	}

	.customisation-placeholder-note,
	.customisation-description-text {
		margin: 0;
		color: var(--text);
	}

	.customisation-placeholder-row {
		display: grid;
		grid-template-columns: repeat(6, minmax(0, 1fr));
		gap: 0.5rem;
	}

	.customisation-placeholder-tile {
		display: block;
		aspect-ratio: 1;
		border: 2px dashed var(--border);
		background: color-mix(in srgb, var(--surface) 60%, transparent);
	}

	.customisation-table-group {
		display: flex;
		flex-direction: column;
		gap: 0.4rem;
	}

	.customisation-table-title {
		margin: 0;
		color: var(--text-h);
	}

	@media (max-width: 900px) {
		.customisation-shelf {
			grid-template-columns: minmax(0, 1fr);
		}

		.customisation-left {
			position: static;
		}

		.customisation-placeholder-row {
			grid-template-columns: repeat(3, minmax(0, 1fr));
		}
	}
</style>
