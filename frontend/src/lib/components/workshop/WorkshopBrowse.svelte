<!-- The Workshop browse screen: the public mods plus the caller's own, with a
     name search and status, visibility and ownership filters. Each row opens
     the detail screen; a draft or blocked row says why it cannot be used. -->
<script lang="ts">
	import { storeI18n } from "$stores/i18n.svelte";
	import { storeNavigation } from "$stores/navigation.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import WorkshopBadge from "$components/workshop/WorkshopBadge.svelte";
	import WorkshopPanel from "$components/workshop/WorkshopPanel.svelte";
	import {
		emptyWorkshopFilter,
		filterWorkshopMods,
		formatBundleBytes,
		formatWorkshopTime,
		statusExplanationKey
	} from "$lib/workshop/workshopFormat";
	import { THUMB_SIZE, workshopThumb } from "$lib/workshop/workshopThumb";
	import type {
		WorkshopFailure,
		WorkshopListStatus,
		WorkshopMod,
		WorkshopStatus,
		WorkshopVisibility
	} from "$stores/workshopStore.svelte";

	let {
		mods,
		status,
		failure,
		onretry,
		onupload,
		onopen
	}: {
		mods: WorkshopMod[];
		status: WorkshopListStatus;
		failure: WorkshopFailure | null;
		onretry: () => void;
		onupload: () => void;
		onopen: (modId: string) => void;
	} = $props();

	const locale = $derived(storeI18n.locale);
	let filter = $state(emptyWorkshopFilter());

	const visible = $derived(filterWorkshopMods(mods, filter));
	const ownedCount = $derived(mods.filter((mod) => mod.owned).length);
	const listReady = $derived(status !== "loading" && status !== "error" && mods.length > 0);
	const filtered = $derived(
		filter.query.trim() !== "" ||
			filter.status !== "all" ||
			filter.visibility !== "all" ||
			filter.mineOnly
	);

	const STATUSES: WorkshopStatus[] = ["draft", "published", "blocked"];
	const VISIBILITIES: WorkshopVisibility[] = ["private", "public", "whitelist", "friends"];

	function statusLabel(value: WorkshopStatus): string {
		if (value === "published") return m.workshop_status_published({}, { locale });
		if (value === "blocked") return m.workshop_status_blocked({}, { locale });
		return m.workshop_status_draft({}, { locale });
	}

	function visibilityLabel(value: WorkshopVisibility): string {
		if (value === "public") return m.workshop_visibility_public({}, { locale });
		if (value === "whitelist") return m.workshop_visibility_whitelist({}, { locale });
		if (value === "friends") return m.workshop_visibility_friends({}, { locale });
		return m.workshop_visibility_private({}, { locale });
	}

	function explanation(mod: WorkshopMod): string | null {
		const key = statusExplanationKey(mod);
		if (key === "workshop_why_blocked") return m.workshop_why_blocked({}, { locale });
		if (key === "workshop_why_review") return m.workshop_why_review({}, { locale });
		if (key === "workshop_why_draft") return m.workshop_why_draft({}, { locale });
		return null;
	}

	function updatedLabel(mod: WorkshopMod): string {
		return m.workshop_updated_on({ date: formatWorkshopTime(mod.updated_s, locale) }, { locale });
	}

	function register(): void {
		storeNavigation.gotoAuth("register");
	}

	function signIn(): void {
		storeNavigation.gotoAuth("login");
	}
</script>

<div class="workshop-browse">
	<header class="workshop-hero pixel-bordered">
		<div class="workshop-hero-text">
			<h2 class="workshop-hero-title">{m.workshop_hero_title({}, { locale })}</h2>
			<p class="workshop-hero-subtitle font-tiny">{m.workshop_hero_subtitle({}, { locale })}</p>
			{#if listReady}
				<p class="workshop-hero-stats font-tiny">
					<span>{m.workshop_hero_count({ count: mods.length }, { locale })}</span>
					<span class="workshop-hero-yours"
						>{m.workshop_card_yours({}, { locale })}: {ownedCount}</span
					>
				</p>
			{/if}
		</div>
		<button type="button" class="btn workshop-upload-button" onclick={onupload}>
			<i class="pia pixelart-icons-font-upload" aria-hidden="true"></i>
			{m.workshop_upload_button({}, { locale })}
		</button>
	</header>

	<div class="workshop-toolbar" role="search">
		<label class="workshop-field" data-area="search">
			<span class="workshop-field-label font-tiny">{m.workshop_browse_search({}, { locale })}</span>
			<input
				class="workshop-control font-tiny"
				type="search"
				bind:value={filter.query}
				placeholder={m.workshop_browse_search({}, { locale })}
			/>
		</label>

		<label class="workshop-field" data-area="status">
			<span class="workshop-field-label font-tiny"
				>{m.workshop_browse_filter_status({}, { locale })}</span
			>
			<select class="workshop-control font-tiny" bind:value={filter.status}>
				<option value="all">{m.workshop_filter_all({}, { locale })}</option>
				{#each STATUSES as value (value)}
					<option {value}>{statusLabel(value)}</option>
				{/each}
			</select>
		</label>

		<label class="workshop-field" data-area="visibility">
			<span class="workshop-field-label font-tiny"
				>{m.workshop_browse_filter_visibility({}, { locale })}</span
			>
			<select class="workshop-control font-tiny" bind:value={filter.visibility}>
				<option value="all">{m.workshop_filter_all({}, { locale })}</option>
				{#each VISIBILITIES as value (value)}
					<option {value}>{visibilityLabel(value)}</option>
				{/each}
			</select>
		</label>

		<label class="workshop-field" data-area="scope">
			<span class="workshop-field-label font-tiny"
				>{m.workshop_browse_filter_scope({}, { locale })}</span
			>
			<select class="workshop-control font-tiny" bind:value={filter.mineOnly}>
				<option value={false}>{m.workshop_scope_all({}, { locale })}</option>
				<option value={true}>{m.workshop_scope_mine({}, { locale })}</option>
			</select>
		</label>
	</div>

	{#if status === "loading"}
		<WorkshopPanel title={m.workshop_loading({}, { locale })}>
			<div class="workshop-loading-bar" aria-hidden="true"></div>
		</WorkshopPanel>
	{:else if status === "unavailable"}
		<WorkshopPanel
			title={m.workshop_unavailable_title({}, { locale })}
			body={m.workshop_unavailable_body({}, { locale })}
		/>
	{:else if status === "unauthorized"}
		{@render stateWithAction(
			m.workshop_unauthorized_title({}, { locale }),
			m.workshop_unauthorized_body({}, { locale }),
			m.workshop_sign_in({}, { locale }),
			signIn
		)}
	{:else if status === "guest"}
		{@render stateWithAction(
			m.workshop_guest_title({}, { locale }),
			m.workshop_guest_body({}, { locale }),
			m.workshop_register({}, { locale }),
			register
		)}
	{:else if status === "error"}
		<WorkshopPanel
			title={m.workshop_error({}, { locale })}
			body={failure?.detail ?? ""}
			tone="danger"
		>
			{#snippet action()}
				<button type="button" class="btn-secondary" onclick={onretry}>
					{m.workshop_retry({}, { locale })}
				</button>
			{/snippet}
		</WorkshopPanel>
	{:else if mods.length === 0}
		{@render emptyWorkshop()}
	{:else if visible.length === 0}
		<WorkshopPanel title={m.workshop_no_results({}, { locale })}>
			{#snippet action()}
				<button
					type="button"
					class="btn-secondary"
					onclick={() => (filter = emptyWorkshopFilter())}
				>
					{m.workshop_clear_filters({}, { locale })}
				</button>
			{/snippet}
		</WorkshopPanel>
	{:else}
		<ul class="workshop-grid" aria-label={m.workshop_list_label({}, { locale })}>
			{#each visible as mod (mod.mod_id)}
				{@const thumb = workshopThumb(mod.mod_id)}
				<li>
					<button
						type="button"
						class="workshop-card pixel-bordered"
						data-owned={mod.owned}
						onclick={() => onopen(mod.mod_id)}
					>
						<span class="workshop-thumb dither-4" style="--thumb-colour: var({thumb.colour})">
							<span
								class="workshop-thumb-sprite"
								style="--thumb-size: {THUMB_SIZE}"
								aria-hidden="true"
							>
								{#each thumb.cells as lit, index (index)}
									<span class="workshop-thumb-cell" class:lit></span>
								{/each}
							</span>
							<span class="workshop-kind font-tiny">{m.workshop_card_kind_mod({}, { locale })}</span
							>
							{#if mod.entitlement_required}
								<span class="workshop-lock font-tiny">
									<i class="pia pixelart-icons-font-lock" aria-hidden="true"></i>
									{m.workshop_card_locked({}, { locale })}
								</span>
							{/if}
						</span>
						<span class="workshop-card-body">
							<span class="workshop-row-name">{mod.mod_id}</span>
							<span class="workshop-row-badges">
								{#if mod.owned}
									<span class="workshop-owned pixel-bordered"
										>{m.workshop_owned({}, { locale })}</span
									>
								{:else}
									<span class="workshop-community font-tiny"
										>{m.workshop_card_community({}, { locale })}</span
									>
								{/if}
								<WorkshopBadge status={mod.status} visibility={mod.visibility} size="small" />
							</span>
							<span class="workshop-row-meta">
								<span>{m.workshop_version_value({ version: mod.version }, { locale })}</span>
								<span>{visibilityLabel(mod.visibility)}</span>
								<span>{formatBundleBytes(mod.bundle_bytes)}</span>
								<span>{updatedLabel(mod)}</span>
							</span>
							{#if explanation(mod)}
								<span class="workshop-row-why">{explanation(mod)}</span>
							{/if}
						</span>
					</button>
				</li>
			{/each}
		</ul>

		{#if filtered && visible.length > 0}
			<p class="workshop-count font-tiny" aria-live="polite">
				{m.workshop_result_count({ count: visible.length }, { locale })}
			</p>
		{/if}
	{/if}
</div>

{#snippet stateWithAction(title: string, body: string, label: string, onaction: () => void)}
	<WorkshopPanel {title} {body}>
		{#snippet action()}
			<button type="button" class="btn" onclick={onaction}>{label}</button>
		{/snippet}
	</WorkshopPanel>
{/snippet}

{#snippet emptyWorkshop()}
	<WorkshopPanel
		title={m.workshop_empty_title({}, { locale })}
		body={m.workshop_empty_mine({}, { locale })}
	>
		{#snippet action()}
			<button type="button" class="btn" onclick={onupload}>
				{m.workshop_upload_button({}, { locale })}
			</button>
		{/snippet}
	</WorkshopPanel>
{/snippet}

<style>
	.workshop-browse {
		display: flex;
		flex-direction: column;
		gap: 1rem;
	}

	.workshop-toolbar {
		display: grid;
		grid-template-columns: repeat(2, minmax(0, 1fr));
		grid-template-areas:
			"search search"
			"status visibility"
			"scope scope";
		align-items: end;
		gap: 0.5rem 0.75rem;
	}

	@media (min-width: 720px) {
		.workshop-toolbar {
			grid-template-columns: minmax(0, 2fr) repeat(3, minmax(0, 1fr));
			grid-template-areas: "search status visibility scope";
		}
	}

	.workshop-field {
		display: flex;
		flex-direction: column;
		gap: 0.2rem;
		min-width: 0;
	}

	.workshop-field[data-area="search"] {
		grid-area: search;
	}
	.workshop-field[data-area="status"] {
		grid-area: status;
	}
	.workshop-field[data-area="visibility"] {
		grid-area: visibility;
	}
	.workshop-field[data-area="scope"] {
		grid-area: scope;
	}

	.workshop-field-label {
		color: var(--backdrop-text);
		letter-spacing: 0.06em;
		text-transform: uppercase;
	}

	.workshop-control {
		width: 100%;
		min-width: 0;
		padding: 0.35rem 0.45rem;
		border: 1px solid var(--surface-deep);
		border-radius: 0;
		background: var(--surface);
		color: var(--text-h);
	}

	.workshop-hero {
		display: flex;
		flex-wrap: wrap;
		align-items: flex-end;
		justify-content: space-between;
		gap: var(--space-3);
		padding: var(--space-4) var(--space-4) var(--space-3);
		--pc-fill: color-mix(in srgb, var(--surface-violet) 70%, transparent);
		--pc-border: var(--accent-border);
	}

	.workshop-hero-text {
		display: flex;
		flex-direction: column;
		gap: var(--space-1);
		min-width: 0;
	}

	.workshop-hero-title {
		margin: 0;
		font-family: var(--fatpixel, var(--pypx));
		font-size: 1.6rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
		text-shadow: 2px 2px 0 var(--pixel-shadow);
	}

	.workshop-hero-subtitle {
		margin: 0;
		color: var(--backdrop-text, var(--text));
	}

	.workshop-hero-stats {
		display: flex;
		gap: var(--space-3);
		margin: 0;
		color: var(--gold);
	}

	.workshop-hero-yours {
		color: var(--accent);
	}

	.workshop-upload-button {
		display: inline-flex;
		align-items: center;
		justify-content: center;
		gap: var(--space-2);
		min-height: 44px;
	}

	.workshop-grid {
		display: grid;
		grid-template-columns: repeat(auto-fill, minmax(15rem, 1fr));
		gap: var(--space-3);
		margin: 0;
		padding: 0;
		list-style: none;
	}

	.workshop-card {
		display: flex;
		flex-direction: column;
		width: 100%;
		height: 100%;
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
		display: flex;
		align-items: center;
		justify-content: center;
		aspect-ratio: 16 / 9;
		background-color: color-mix(in srgb, var(--thumb-colour) 22%, var(--table));
	}

	.workshop-thumb-sprite {
		display: grid;
		grid-template-columns: repeat(var(--thumb-size), 10px);
		grid-auto-rows: 10px;
		filter: drop-shadow(2px 2px 0 var(--pixel-shadow));
	}

	.workshop-thumb-cell.lit {
		background: var(--thumb-colour);
	}

	.workshop-kind,
	.workshop-lock {
		position: absolute;
		top: var(--space-2);
		padding: 0 var(--space-2);
		line-height: 1.6;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		background: var(--surface-deep);
	}

	.workshop-kind {
		left: var(--space-2);
		color: var(--text-h);
	}

	.workshop-lock {
		right: var(--space-2);
		display: inline-flex;
		align-items: center;
		gap: var(--space-1);
		color: var(--gold);
	}

	.workshop-card-body {
		display: flex;
		flex-direction: column;
		gap: 0.35rem;
		padding: var(--space-3);
	}

	.workshop-community {
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text);
	}

	.workshop-row-name {
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1rem;
		letter-spacing: 0.04em;
		overflow-wrap: anywhere;
		color: var(--text-h);
	}

	.workshop-row-badges {
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		gap: var(--space-2);
	}

	.workshop-owned {
		padding: 1px calc(var(--space-2) + 2px);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.62rem;
		line-height: 1.3;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--accent);
		--pc-fill: var(--surface-deep);
		--pc-border: var(--accent);
	}

	.workshop-row-meta {
		display: flex;
		flex-wrap: wrap;
		gap: 0.25rem 0.85rem;
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--text);
	}

	.workshop-row-why {
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--gold);
	}

	.workshop-count {
		margin: 0;
		color: var(--text);
	}

	.workshop-loading-bar {
		width: 100%;
		height: 6px;
		background: repeating-linear-gradient(90deg, var(--accent) 0 8px, var(--surface) 8px 16px);
		animation: workshop-loading 1s steps(8, end) infinite;
	}

	@keyframes workshop-loading {
		to {
			background-position: 16px 0;
		}
	}

	@media (prefers-reduced-motion: reduce) {
		.workshop-loading-bar {
			animation: none;
		}
		.workshop-card {
			transition: none;
		}
		.workshop-card:hover,
		.workshop-card:focus-visible {
			transform: none;
		}
	}
</style>
