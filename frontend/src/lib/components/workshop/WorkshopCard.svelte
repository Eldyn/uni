<!-- One Workshop mod as a grid card: capsule, name, author, short summary,
     updated date and tag chips. Badges read server fields only. -->
<script lang="ts">
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import WorkshopBadge from "$components/workshop/WorkshopBadge.svelte";
	import WorkshopCapsule from "$components/workshop/WorkshopCapsule.svelte";
	import { formatWorkshopDate, statusExplanationKey } from "$lib/workshop/workshopFormat";
	import type { WorkshopMod } from "$stores/workshopStore.svelte";

	/** Chips shown on a card; the detail page lists them all. */
	const MAX_CHIPS = 3;

	let { mod, onopen }: { mod: WorkshopMod; onopen: (modId: string) => void } = $props();

	const locale = $derived(storeI18n.locale);
	const chips = $derived(mod.tags.slice(0, MAX_CHIPS));
	// INFO: a published row needs no status badge on a browse card.
	const showStatus = $derived(mod.status !== "published");
	const whyKey = $derived(statusExplanationKey(mod));

	function why(): string {
		if (whyKey === "workshop_why_blocked") return m.workshop_why_blocked({}, { locale });
		if (whyKey === "workshop_why_review") return m.workshop_why_review({}, { locale });
		return m.workshop_why_draft({}, { locale });
	}
</script>

<button
	type="button"
	class="workshop-card pixel-bordered"
	data-owned={mod.owned}
	onclick={() => onopen(mod.mod_id)}
>
	<span class="workshop-thumb">
		<WorkshopCapsule modId={mod.mod_id} name={mod.name} url={mod.capsule_url} />
		<span class="workshop-thumb-badges">
			{#if mod.owned}
				<span class="workshop-chip-badge font-tiny">{m.workshop_owned({}, { locale })}</span>
			{/if}
			{#if mod.entitlement_required}
				<span class="workshop-chip-badge font-tiny">
					<i class="pia pixelart-icons-font-lock" aria-hidden="true"></i>
					{m.workshop_card_locked({}, { locale })}
				</span>
			{/if}
		</span>
	</span>
	<span class="workshop-card-body">
		<span class="workshop-card-name">{mod.name}</span>
		{#if mod.author}
			<span class="workshop-card-author font-tiny"
				>{m.workshop_card_by({ author: mod.author.username }, { locale })}</span
			>
		{/if}
		{#if mod.summary}
			<span class="workshop-card-summary font-tiny">{mod.summary}</span>
		{/if}
		{#if showStatus}
			<span class="workshop-card-status">
				<WorkshopBadge status={mod.status} visibility={mod.visibility} size="small" />
			</span>
			<span class="workshop-card-why font-tiny">{why()}</span>
		{/if}
		{#if chips.length > 0}
			<span class="workshop-card-tags">
				{#each chips as tag (tag)}
					<span class="workshop-tag-chip font-tiny">{tag}</span>
				{/each}
			</span>
		{/if}
		<span class="workshop-card-updated font-tiny"
			>{m.workshop_updated_on(
				{ date: formatWorkshopDate(mod.updated_s, locale) },
				{ locale }
			)}</span
		>
	</span>
</button>

<style>
	.workshop-card {
		display: flex;
		flex-direction: column;
		width: 100%;
		height: 100%;
		min-width: 0;
		padding: 0;
		text-align: left;
		color: var(--text);
		cursor: pointer;
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
		transition: transform var(--duration-fast, 120ms) var(--ease-step, steps(4, jump-end));
	}

	.workshop-card:hover,
	.workshop-card:focus-visible {
		--pc-border: var(--accent);
		transform: translate(-2px, -2px);
	}

	.workshop-card[data-owned="true"] {
		--pc-border: var(--accent-border);
	}

	.workshop-thumb {
		position: relative;
		display: block;
		aspect-ratio: 16 / 9;
		overflow: hidden;
	}

	.workshop-thumb-badges {
		position: absolute;
		top: var(--space-2);
		left: var(--space-2);
		right: var(--space-2);
		display: flex;
		flex-wrap: wrap;
		justify-content: space-between;
		gap: var(--space-1);
	}

	.workshop-chip-badge {
		display: inline-flex;
		align-items: center;
		gap: var(--space-1);
		padding: 0 var(--space-2);
		line-height: 1.6;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--gold);
		background: var(--surface-deep);
	}

	.workshop-card-body {
		display: flex;
		flex-direction: column;
		gap: 0.3rem;
		min-width: 0;
		padding: var(--space-3);
	}

	.workshop-card-name {
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1rem;
		letter-spacing: 0.04em;
		overflow-wrap: anywhere;
		color: var(--text-h);
	}

	.workshop-card-author,
	.workshop-card-updated {
		opacity: 0.75;
		overflow-wrap: anywhere;
	}

	.workshop-card-summary {
		display: -webkit-box;
		-webkit-line-clamp: 2;
		line-clamp: 2;
		-webkit-box-orient: vertical;
		overflow: hidden;
		overflow-wrap: anywhere;
		color: var(--text);
	}

	.workshop-card-why {
		color: var(--gold);
		overflow-wrap: anywhere;
	}

	.workshop-card-tags {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-1);
	}

	.workshop-tag-chip {
		padding: 0 var(--space-2);
		border: 1px solid var(--border);
		color: var(--text);
		overflow-wrap: anywhere;
	}

	@media (prefers-reduced-motion: reduce) {
		.workshop-card {
			transition: none;
		}
		.workshop-card:hover,
		.workshop-card:focus-visible {
			transform: none;
		}
	}
</style>
