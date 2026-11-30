<!-- The Workshop browse screen, and the same screen for "Your files". Search,
     tag and sort go to the server through `onquery`; this component filters
     nothing itself. With no filter on it opens with a hero, a spotlight and
     a strip of the newest updates. -->
<script lang="ts">
	import { onDestroy } from "svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import { storeNavigation } from "$stores/navigation.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import WorkshopCapsule from "$components/workshop/WorkshopCapsule.svelte";
	import WorkshopCard from "$components/workshop/WorkshopCard.svelte";
	import WorkshopPanel from "$components/workshop/WorkshopPanel.svelte";
	import { storeAnimation } from "$stores/animation.svelte";
	import { storePresentation } from "$stores/presentation.svelte";
	import { storeWebglCapability } from "$stores/webglCapability.svelte";
	import { formatWorkshopDate } from "$lib/workshop/workshopFormat";
	import { isCalm } from "$lib/workshop/workshopCalm";
	import {
		PAGER_SIBLINGS_PHONE,
		PAGER_SIBLINGS_WIDE,
		pageWindow,
		pagerSlots
	} from "$lib/workshop/workshopPager";
	import type {
		WorkshopFailure,
		WorkshopListQuery,
		WorkshopListStatus,
		WorkshopMod,
		WorkshopRange,
		WorkshopSort,
		WorkshopTagFacet
	} from "$stores/workshopStore.svelte";

	/** Wait after the last key before the search goes to the server. */
	const SEARCH_DEBOUNCE_MS = 300;
	/** Card frames of the loading skeleton. */
	const SKELETON_CARDS = 12;
	const SORTS: WorkshopSort[] = ["popular", "updated", "newest", "name"];
	const RANGES: WorkshopRange[] = ["week", "month", "all"];

	let {
		mods,
		status,
		failure,
		tags,
		query,
		total,
		pageCount,
		strip,
		featured,
		onquery,
		onretry,
		onupload,
		onopen
	}: {
		mods: WorkshopMod[];
		status: WorkshopListStatus;
		failure: WorkshopFailure | null;
		tags: WorkshopTagFacet[];
		query: WorkshopListQuery;
		/** Rows that matched over every page. */
		total: number;
		/** Pages of the result, at least one. */
		pageCount: number;
		/** The newest approved rows; empty hides the spotlight and strip. */
		strip: WorkshopMod[];
		/** The most played rows; empty hides the featured row. */
		featured: WorkshopMod[];
		onquery: (next: Partial<WorkshopListQuery>) => void;
		onretry: () => void;
		onupload: () => void;
		onopen: (modId: string) => void;
	} = $props();

	const locale = $derived(storeI18n.locale);
	const mine = $derived(query.scope === "mine");
	const filtered = $derived(query.tag !== "" || query.q.trim() !== "");
	const home = $derived(!mine && !filtered && query.sort === "updated" && query.page === 1);
	const showHome = $derived(home && strip.length > 0);
	const spotlight = $derived(strip[0] ?? null);
	const hasRows = $derived(mods.length > 0);
	// INFO: a failed refresh keeps the last good rows under a dim.
	const stale = $derived(status === "error" && hasRows);

	// INFO: calm mode drops every animation and lift of this screen. The `low`
	//       tier asks for it because a page of 24 clip-path frames that animate
	//       or lift on hover costs frames on weak devices; reduced motion and the
	//       in-game animation switch ask for it by choice. Nothing else changes:
	//       the same rows, the same layout.
	const calm = $derived(
		isCalm(storePresentation.tier, storeWebglCapability.reducedMotion, storeAnimation.enabled)
	);

	const pager = $derived(
		pagerSlots(query.page, pageCount, phone ? PAGER_SIBLINGS_PHONE : PAGER_SIBLINGS_WIDE)
	);

	const rows = $derived(pageWindow(query.page, query.pageSize, total));

	let resultsElement = $state<HTMLElement | null>(null);

	/** Opens another page of the same search, and brings the grid back into view. */
	function goToPage(page: number): void {
		onquery({ page });
		resultsElement?.scrollIntoView?.({ block: "start", behavior: calm ? "auto" : "smooth" });
	}

	let draft = $state("");
	let timer: ReturnType<typeof setTimeout> | undefined;

	// INFO: the box follows the query when something else clears it.
	$effect(() => {
		draft = query.q;
	});

	function typed(value: string): void {
		draft = value;
		clearTimeout(timer);
		timer = setTimeout(() => onquery({ q: value }), SEARCH_DEBOUNCE_MS);
	}

	function submitSearch(event: SubmitEvent): void {
		event.preventDefault();
		clearTimeout(timer);
		onquery({ q: draft });
	}

	function clearFilters(): void {
		clearTimeout(timer);
		draft = "";
		onquery({ tag: "", q: "" });
	}

	onDestroy(() => clearTimeout(timer));

	// INFO: the tag rail is a side column on desktop and a closed disclosure on a
	//       phone, so a phone sees the grid first.
	let wide = $state(false);
	let phone = $state(false);
	let tagsOpen = $state(false);

	$effect(() => {
		if (typeof window.matchMedia !== "function") return;
		const media = window.matchMedia("(max-width: 599px)");
		phone = media.matches;
		const follow = (event: MediaQueryListEvent): void => {
			phone = event.matches;
		};
		media.addEventListener("change", follow);
		return () => media.removeEventListener("change", follow);
	});

	$effect(() => {
		if (typeof window.matchMedia !== "function") return;
		const media = window.matchMedia("(min-width: 1024px)");
		wide = media.matches;
		const follow = (event: MediaQueryListEvent): void => {
			wide = event.matches;
		};
		media.addEventListener("change", follow);
		return () => media.removeEventListener("change", follow);
	});

	$effect(() => {
		tagsOpen = wide;
	});

	function rangeLabel(range: WorkshopRange): string {
		if (range === "month") return m.workshop_range_month({}, { locale });
		if (range === "all") return m.workshop_range_all({}, { locale });
		return m.workshop_range_week({}, { locale });
	}

	function sortLabel(sort: WorkshopSort): string {
		if (sort === "popular") return m.workshop_sort_popular({}, { locale });
		if (sort === "newest") return m.workshop_sort_newest({}, { locale });
		if (sort === "name") return m.workshop_sort_name({}, { locale });
		return m.workshop_sort_updated({}, { locale });
	}

	function register(): void {
		storeNavigation.gotoAuth("register");
	}

	function signIn(): void {
		storeNavigation.gotoAuth("login");
	}
</script>

<div class="workshop-browse" data-calm={calm}>
	<header class="workshop-hero pixel-bordered">
		<div class="workshop-hero-text">
			<h2 class="workshop-hero-title">
				{mine ? m.workshop_mine_title({}, { locale }) : m.workshop_hero_title({}, { locale })}
			</h2>
			<p class="workshop-hero-subtitle font-tiny">{m.workshop_hero_subtitle({}, { locale })}</p>
			{#if status === "ready" && hasRows}
				<p class="workshop-hero-stats font-tiny">
					<span>{m.workshop_hero_count({ count: total }, { locale })}</span>
				</p>
			{/if}
		</div>
		<button type="button" class="btn workshop-upload-button" onclick={onupload}>
			<i class="pia pixelart-icons-font-upload" aria-hidden="true"></i>
			{m.workshop_upload_button({}, { locale })}
		</button>
	</header>

	{#if home && featured.length > 0}
		<section class="workshop-strip-section" aria-labelledby="workshop-featured-title">
			<h3 id="workshop-featured-title" class="workshop-section-title">
				{m.workshop_featured_title({}, { locale })}
			</h3>
			<ul class="workshop-strip">
				{#each featured as mod (mod.mod_id)}
					<li><WorkshopCard {mod} {onopen} /></li>
				{/each}
			</ul>
		</section>
	{/if}

	{#if showHome && spotlight}
		<section
			class="workshop-spotlight pixel-bordered"
			aria-label={m.workshop_spotlight_label({}, { locale })}
		>
			<div class="workshop-spotlight-art">
				<WorkshopCapsule
					modId={spotlight.mod_id}
					name={spotlight.name}
					url={spotlight.capsule_url}
				/>
			</div>
			<div class="workshop-spotlight-text">
				<p class="workshop-spotlight-kicker font-tiny">
					{m.workshop_spotlight_label({}, { locale })} · {formatWorkshopDate(
						spotlight.updated_s,
						locale
					)}
				</p>
				<h3 class="workshop-spotlight-name">{spotlight.name}</h3>
				{#if spotlight.author}
					<p class="workshop-spotlight-author font-tiny">
						{m.workshop_card_by({ author: spotlight.author.username }, { locale })}
					</p>
				{/if}
				{#if spotlight.summary}
					<p class="workshop-spotlight-summary font-tiny">{spotlight.summary}</p>
				{/if}
				<button type="button" class="btn" onclick={() => onopen(spotlight.mod_id)}>
					{m.workshop_spotlight_open({}, { locale })}
					<span class="sr-only">: {spotlight.name}</span>
				</button>
			</div>
		</section>
	{/if}

	{#if showHome}
		<section class="workshop-strip-section" aria-labelledby="workshop-strip-title">
			<h3 id="workshop-strip-title" class="workshop-section-title">
				{m.workshop_sort_updated({}, { locale })}
			</h3>
			<ul class="workshop-strip">
				{#each strip as mod (mod.mod_id)}
					<li><WorkshopCard {mod} {onopen} /></li>
				{/each}
			</ul>
		</section>
	{/if}

	<form class="workshop-toolbar" role="search" onsubmit={submitSearch}>
		<label class="workshop-field workshop-search">
			<span class="workshop-field-label font-tiny">{m.workshop_search_label({}, { locale })}</span>
			<input
				class="workshop-control font-tiny"
				type="search"
				value={draft}
				oninput={(event) => typed(event.currentTarget.value)}
				placeholder={m.workshop_search_placeholder({}, { locale })}
			/>
		</label>

		<div class="workshop-sorts" role="group" aria-label={m.workshop_sort_label({}, { locale })}>
			{#each SORTS as sort (sort)}
				<button
					type="button"
					class="workshop-sort font-tiny"
					aria-pressed={query.sort === sort}
					onclick={() => onquery({ sort })}
				>
					{sortLabel(sort)}
				</button>
			{/each}
		</div>

		{#if query.sort === "popular"}
			<label class="workshop-field workshop-range">
				<span class="workshop-field-label font-tiny">{m.workshop_range_label({}, { locale })}</span>
				<select
					class="workshop-control font-tiny"
					value={query.range}
					onchange={(event) => onquery({ range: event.currentTarget.value as WorkshopRange })}
				>
					{#each RANGES as range (range)}
						<option value={range}>{rangeLabel(range)}</option>
					{/each}
				</select>
			</label>
		{/if}
	</form>

	<div class="workshop-body">
		{#if !mine && (tags.length > 0 || query.tag !== "")}
			<details class="workshop-tags" bind:open={tagsOpen}>
				<summary class="workshop-tags-summary font-tiny">
					{m.workshop_tags_title({}, { locale })}{query.tag !== "" ? `: ${query.tag}` : ""}
				</summary>
				<ul class="workshop-tag-list" aria-label={m.workshop_tags_title({}, { locale })}>
					<li>
						<button
							type="button"
							class="workshop-tag font-tiny"
							aria-pressed={query.tag === ""}
							onclick={() => onquery({ tag: "" })}
						>
							{m.workshop_tags_all({}, { locale })}
						</button>
					</li>
					{#each tags as facet (facet.tag)}
						<li>
							<button
								type="button"
								class="workshop-tag font-tiny"
								aria-pressed={query.tag === facet.tag}
								onclick={() => onquery({ tag: query.tag === facet.tag ? "" : facet.tag })}
							>
								<span class="workshop-tag-name">{facet.tag}</span>
								<span class="workshop-tag-count">{facet.count}</span>
							</button>
						</li>
					{/each}
				</ul>
			</details>
		{/if}

		<div class="workshop-results" bind:this={resultsElement}>
			{#if status === "loading" || (status === "idle" && !hasRows)}
				<p class="sr-only" role="status">{m.workshop_skeleton_label({}, { locale })}</p>
				<ul class="workshop-grid" aria-hidden="true">
					{#each Array.from({ length: SKELETON_CARDS }, (_, index) => index) as index (index)}
						<li><div class="workshop-skeleton pixel-bordered"></div></li>
					{/each}
				</ul>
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
			{:else}
				{#if status === "error"}
					<WorkshopPanel
						title={failure?.code === "network"
							? m.workshop_error_network({}, { locale })
							: m.workshop_error({}, { locale })}
						body={failure?.detail || (stale ? m.workshop_stale_note({}, { locale }) : "")}
						tone="danger"
					>
						{#snippet action()}
							<button type="button" class="btn-secondary" onclick={onretry}>
								{m.workshop_retry({}, { locale })}
							</button>
						{/snippet}
					</WorkshopPanel>
				{/if}

				{#if !hasRows && status === "ready"}
					{#if filtered}
						<WorkshopPanel title={m.workshop_no_results({}, { locale })}>
							{#snippet action()}
								<button type="button" class="btn-secondary" onclick={clearFilters}>
									{m.workshop_clear_filters({}, { locale })}
								</button>
							{/snippet}
						</WorkshopPanel>
					{:else}
						<WorkshopPanel
							title={mine
								? m.workshop_mine_title({}, { locale })
								: m.workshop_empty_title({}, { locale })}
							body={mine
								? m.workshop_empty_mine({}, { locale })
								: m.workshop_empty_browse_body({}, { locale })}
						>
							{#snippet action()}
								<button type="button" class="btn" onclick={onupload}>
									{m.workshop_upload_button({}, { locale })}
								</button>
							{/snippet}
						</WorkshopPanel>
					{/if}
				{:else if hasRows}
					<p class="workshop-count font-tiny" aria-live="polite">
						{m.workshop_result_count({ count: total }, { locale })}
					</p>
					<ul
						class="workshop-grid"
						class:workshop-dim={stale}
						aria-label={m.workshop_list_label({}, { locale })}
					>
						{#each mods as mod (mod.mod_id)}
							<li><WorkshopCard {mod} {onopen} /></li>
						{/each}
					</ul>

					{#if pager.length > 0}
						<nav class="workshop-pager" aria-label={m.workshop_pager_label({}, { locale })}>
							<button
								type="button"
								class="workshop-page font-tiny"
								disabled={query.page <= 1}
								aria-label={m.workshop_pager_prev({}, { locale })}
								onclick={() => goToPage(query.page - 1)}
							>
								<span class="pixelart-icons-font-chevron-left" aria-hidden="true"></span>
							</button>
							{#each pager as slot (slot.kind === "page" ? `p${slot.page}` : `g${slot.after}`)}
								{#if slot.kind === "page"}
									<button
										type="button"
										class="workshop-page font-tiny"
										aria-current={slot.page === query.page ? "page" : undefined}
										aria-label={m.workshop_pager_page({ page: slot.page }, { locale })}
										onclick={() => goToPage(slot.page)}
									>
										{slot.page}
									</button>
								{:else}
									<span class="workshop-page-gap font-tiny" aria-hidden="true">…</span>
								{/if}
							{/each}
							<button
								type="button"
								class="workshop-page font-tiny"
								disabled={query.page >= pageCount}
								aria-label={m.workshop_pager_next({}, { locale })}
								onclick={() => goToPage(query.page + 1)}
							>
								<span class="pixelart-icons-font-chevron-right" aria-hidden="true"></span>
							</button>
							{#if rows}
								<p class="workshop-pager-status font-tiny" aria-live="polite">
									{m.workshop_pager_status(
										{
											page: query.page,
											pages: pageCount,
											first: rows.first,
											last: rows.last,
											total
										},
										{ locale }
									)}
								</p>
							{/if}
						</nav>
					{/if}
				{/if}
			{/if}
		</div>
	</div>
</div>

{#snippet stateWithAction(title: string, body: string, label: string, onaction: () => void)}
	<WorkshopPanel {title} {body}>
		{#snippet action()}
			<button type="button" class="btn" onclick={onaction}>{label}</button>
		{/snippet}
	</WorkshopPanel>
{/snippet}

<style>
	.workshop-browse {
		display: flex;
		flex-direction: column;
		gap: 1rem;
		min-width: 0;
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
		overflow-wrap: anywhere;
		color: var(--text-h);
		text-shadow: 2px 2px 0 var(--pixel-shadow);
	}

	.workshop-hero-subtitle {
		margin: 0;
		color: var(--text);
	}

	.workshop-hero-stats {
		display: flex;
		gap: var(--space-3);
		margin: 0;
		color: var(--gold);
	}

	.workshop-upload-button {
		display: inline-flex;
		align-items: center;
		justify-content: center;
		gap: var(--space-2);
		min-height: 44px;
	}

	.workshop-spotlight {
		display: grid;
		grid-template-columns: minmax(0, 1fr);
		gap: var(--space-3);
		padding: var(--space-3);
		--pc-fill: var(--surface-deep);
		--pc-border: var(--accent-border);
	}

	@media (min-width: 720px) {
		.workshop-spotlight {
			grid-template-columns: minmax(0, 3fr) minmax(0, 2fr);
			align-items: center;
		}
	}

	.workshop-spotlight-art {
		aspect-ratio: 16 / 9;
		overflow: hidden;
		min-width: 0;
	}

	.workshop-spotlight-text {
		display: flex;
		flex-direction: column;
		align-items: flex-start;
		gap: var(--space-2);
		min-width: 0;
	}

	.workshop-spotlight-kicker,
	.workshop-spotlight-author,
	.workshop-spotlight-summary {
		margin: 0;
		overflow-wrap: anywhere;
	}

	.workshop-spotlight-kicker {
		color: var(--gold);
		letter-spacing: 0.06em;
		text-transform: uppercase;
	}

	.workshop-spotlight-name {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.3rem;
		overflow-wrap: anywhere;
		color: var(--text-h);
	}

	.workshop-spotlight-text .btn {
		min-height: 44px;
	}

	.workshop-section-title {
		margin: 0 0 var(--space-2);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.95rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.workshop-strip {
		display: grid;
		grid-auto-flow: column;
		grid-auto-columns: minmax(14rem, 16rem);
		gap: var(--space-3);
		margin: 0;
		padding: 0 0 var(--space-2);
		list-style: none;
		overflow-x: auto;
		scroll-snap-type: x proximity;
	}

	.workshop-strip > li {
		scroll-snap-align: start;
		min-width: 0;
	}

	.workshop-toolbar {
		display: grid;
		grid-template-columns: minmax(0, 1fr);
		align-items: end;
		gap: var(--space-2) var(--space-3);
	}

	@media (min-width: 720px) {
		.workshop-toolbar {
			grid-template-columns: minmax(0, 2fr) minmax(0, 3fr);
		}
	}

	.workshop-field {
		display: flex;
		flex-direction: column;
		gap: 0.2rem;
		min-width: 0;
	}

	.workshop-field-label {
		color: var(--text);
		letter-spacing: 0.06em;
		text-transform: uppercase;
	}

	.workshop-control {
		width: 100%;
		min-width: 0;
		min-height: 44px;
		padding: 0.35rem 0.45rem;
		border: 1px solid var(--surface-deep);
		border-radius: 0;
		background: var(--surface);
		color: var(--text-h);
	}

	.workshop-sorts {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
		min-width: 0;
	}

	.workshop-sort,
	.workshop-tag {
		min-height: 44px;
		padding: 0 var(--space-3);
		border: 1px solid var(--border);
		background: var(--surface-deep);
		color: var(--text);
		cursor: pointer;
		overflow-wrap: anywhere;
	}

	/* INFO: the pressed state also gets a heavier frame, so it does not rest on colour alone. */
	.workshop-sort[aria-pressed="true"],
	.workshop-tag[aria-pressed="true"] {
		border: 3px double var(--accent);
		color: var(--text-h);
		font-weight: 800;
	}

	.workshop-range {
		min-width: 0;
	}

	.workshop-pager {
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		justify-content: center;
		gap: var(--space-2);
		min-width: 0;
	}

	.workshop-page {
		min-width: 44px;
		min-height: 44px;
		padding: 0 var(--space-2);
		border: 1px solid var(--border);
		background: var(--surface-deep);
		color: var(--text);
		cursor: pointer;
	}

	.workshop-page[aria-current="page"] {
		border: 3px double var(--accent);
		color: var(--text-h);
		font-weight: 800;
	}

	.workshop-page:disabled {
		opacity: 0.45;
		cursor: default;
	}

	.workshop-page-gap {
		min-width: 1.5rem;
		text-align: center;
		color: var(--text);
	}

	.workshop-pager-status {
		flex-basis: 100%;
		margin: 0;
		text-align: center;
		color: var(--text);
		overflow-wrap: anywhere;
	}

	.workshop-body {
		display: grid;
		grid-template-columns: minmax(0, 1fr);
		gap: var(--space-3);
		min-width: 0;
	}

	@media (min-width: 1024px) {
		.workshop-body {
			grid-template-columns: minmax(10rem, 14rem) minmax(0, 1fr);
			align-items: start;
		}
	}

	.workshop-tags-summary {
		display: flex;
		align-items: center;
		min-height: 44px;
		cursor: pointer;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	@media (min-width: 1024px) {
		.workshop-tags-summary {
			pointer-events: none;
		}
		.workshop-tags-summary::marker {
			content: "";
		}
	}

	.workshop-tag-list {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
		margin: 0;
		padding: 0;
		list-style: none;
	}

	@media (min-width: 1024px) {
		.workshop-tag-list {
			flex-direction: column;
			flex-wrap: nowrap;
		}
		.workshop-tag-list .workshop-tag {
			width: 100%;
			text-align: left;
		}
	}

	.workshop-tag {
		display: inline-flex;
		align-items: center;
		justify-content: space-between;
		gap: var(--space-2);
	}

	.workshop-tag-count {
		opacity: 0.75;
	}

	.workshop-results {
		display: flex;
		flex-direction: column;
		gap: var(--space-3);
		min-width: 0;
	}

	.workshop-grid {
		display: grid;
		grid-template-columns: repeat(2, minmax(0, 1fr));
		gap: var(--space-3);
		margin: 0;
		padding: 0;
		list-style: none;
	}

	@media (min-width: 600px) {
		.workshop-grid {
			grid-template-columns: repeat(auto-fill, minmax(15rem, 1fr));
		}
	}

	.workshop-grid > li {
		min-width: 0;
	}

	.workshop-dim {
		opacity: 0.55;
	}

	.workshop-skeleton {
		aspect-ratio: 4 / 3;
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
		animation: workshop-pulse 1s steps(2, end) infinite;
	}

	@keyframes workshop-pulse {
		50% {
			opacity: 0.6;
		}
	}

	.workshop-count {
		margin: 0;
		color: var(--text);
	}

	.sr-only {
		position: absolute;
		width: 1px;
		height: 1px;
		margin: -1px;
		padding: 0;
		overflow: hidden;
		clip-path: inset(50%);
		white-space: nowrap;
	}

	@media (prefers-reduced-motion: reduce) {
		.workshop-skeleton {
			animation: none;
		}
	}

	/* INFO: calm mode (tier low, reduced motion, animations off) stops the one
	   looping animation of this screen and the hover lift of every card. */
	.workshop-browse[data-calm="true"] .workshop-skeleton {
		animation: none;
	}

	.workshop-browse[data-calm="true"] :global(.workshop-card) {
		transition: none;
	}

	.workshop-browse[data-calm="true"] :global(.workshop-card:hover),
	.workshop-browse[data-calm="true"] :global(.workshop-card:focus-visible) {
		transform: none;
	}

	.workshop-browse[data-calm="true"] .workshop-strip {
		scroll-snap-type: none;
		scroll-behavior: auto;
	}
</style>
