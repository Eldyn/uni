<!-- The Workshop item page: gallery beside the facts on a desktop, stacked on a
     phone; the description as sanitised markdown, the version list, and the
     owner's actions (edit, visibility, delete), and the free Get action. -->
<script lang="ts">
	import { storeAuth } from "$stores/auth.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import { storeNavigation } from "$stores/navigation.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import WorkshopBadge from "$components/workshop/WorkshopBadge.svelte";
	import WorkshopGallery from "$components/workshop/WorkshopGallery.svelte";
	import WorkshopMarkdown from "$components/workshop/WorkshopMarkdown.svelte";
	import WorkshopDeleteDialog from "$components/workshop/WorkshopDeleteDialog.svelte";
	import WorkshopPanel from "$components/workshop/WorkshopPanel.svelte";
	import WorkshopVisibilityPicker from "$components/workshop/WorkshopVisibilityPicker.svelte";
	import {
		formatBundleBytes,
		formatWorkshopDate,
		formatWorkshopTime,
		isAuthorOf,
		shortBundleHash,
		statusExplanationKey
	} from "$lib/workshop/workshopFormat";
	import {
		storeWorkshop,
		type WorkshopFailure,
		type WorkshopModDetail,
		type WorkshopVisibility
	} from "$stores/workshopStore.svelte";

	let {
		modId,
		onback,
		onedit,
		ondeleted
	}: {
		modId: string;
		onback: () => void;
		onedit: (modId: string) => void;
		ondeleted: () => void;
	} = $props();

	const locale = $derived(storeI18n.locale);
	// INFO: `owned` also covers an entitlement, so the owner's controls ask who
	//  wrote the item; the Owned badge keeps reading `owned`.
	const isAuthor = $derived(isAuthorOf(mod?.author ?? null, storeAuth.username));

	type DetailStatus =
		"loading" | "ready" | "error" | "unavailable" | "not_found" | "guest" | "unauthorized";

	let mod = $state<WorkshopModDetail | null>(null);
	let status = $state<DetailStatus>("loading");
	let visibilityPending = $state(false);
	let visibilityError = $state("");
	let confirmOpen = $state(false);
	let acquireState = $state<"idle" | "acquiring" | "error" | "done">("idle");
	let acquireMessage = $state("");
	// INFO: set before the first await, so a second click in the same tick
	//  cannot send twice; the disabled attribute only lands after a render.
	let acquireSent = false;

	const canAcquire = $derived(mod !== null && mod.status === "published" && !mod.owned);
	const signedIn = $derived(storeAuth.isLoggedIn && !storeAuth.isGuest);

	function failureStatus(value: WorkshopFailure): DetailStatus {
		if (value.code === "unavailable") return "unavailable";
		if (value.code === "not_found") return "not_found";
		if (value.code === "guest" || value.code === "forbidden") return "guest";
		if (value.code === "unauthorized") return "unauthorized";
		return "error";
	}

	async function load(): Promise<void> {
		status = "loading";
		const result = await storeWorkshop.getWorkshopMod(modId);
		if (result.ok) {
			mod = result.data;
			status = "ready";
			return;
		}
		mod = null;
		status = failureStatus(result);
	}

	$effect(() => {
		// INFO: the id is read here, so opening another mod reloads the panel.
		void modId;
		void load();
	});

	function explanation(): string | null {
		if (!mod) return null;
		const key = statusExplanationKey(mod);
		if (key === "workshop_why_blocked") return m.workshop_why_blocked({}, { locale });
		if (key === "workshop_why_review") return m.workshop_why_review({}, { locale });
		if (key === "workshop_why_draft") return m.workshop_why_draft({}, { locale });
		return null;
	}

	function visibilityLabel(value: WorkshopVisibility): string {
		if (value === "public") return m.workshop_visibility_public({}, { locale });
		if (value === "whitelist") return m.workshop_visibility_whitelist({}, { locale });
		if (value === "friends") return m.workshop_visibility_friends({}, { locale });
		return m.workshop_visibility_private({}, { locale });
	}

	async function acquire(): Promise<void> {
		if (!mod || acquireSent) return;
		acquireSent = true;
		acquireState = "acquiring";
		acquireMessage = "";
		const result = await storeWorkshop.acquireWorkshopMod(mod.mod_id);
		acquireSent = false;
		if (!result.ok) {
			acquireState = "error";
			acquireMessage =
				result.code === "unavailable"
					? m.workshop_error_unavailable({}, { locale })
					: m.workshop_get_failed({}, { locale });
			return;
		}
		// INFO: the store already patched the list rows; the open page takes
		//  the same answer, with no refetch of the detail.
		mod = { ...mod, owned: true, players: result.data.players };
		acquireState = "done";
		acquireMessage = m.workshop_get_done({}, { locale });
	}

	async function changeVisibility(next: WorkshopVisibility): Promise<void> {
		if (!mod || visibilityPending || next === mod.visibility) return;
		visibilityPending = true;
		visibilityError = "";
		const result = await storeWorkshop.setWorkshopVisibility(mod.mod_id, next);
		visibilityPending = false;
		if (!result.ok) {
			// INFO: the old value stays; only the server's answer moves it.
			visibilityError =
				result.code === "unavailable"
					? m.workshop_error_unavailable({}, { locale })
					: m.workshop_edit_visibility_failed({}, { locale });
			return;
		}
		await load();
	}
</script>

<div class="workshop-detail">
	<button type="button" class="workshop-back font-tiny" onclick={onback}>
		<i class="pia pixelart-icons-font-arrow-left" aria-hidden="true"></i>
		{m.workshop_back_browse({}, { locale })}
	</button>

	{#if status === "loading"}
		<WorkshopPanel title={m.workshop_loading({}, { locale })} />
	{:else if status === "unavailable"}
		<WorkshopPanel
			title={m.workshop_unavailable_title({}, { locale })}
			body={m.workshop_unavailable_body({}, { locale })}
		/>
	{:else if status === "not_found"}
		<WorkshopPanel
			title={m.workshop_not_found_title({}, { locale })}
			body={m.workshop_not_found_body({}, { locale })}
		/>
	{:else if status === "guest"}
		<WorkshopPanel
			title={m.workshop_guest_title({}, { locale })}
			body={m.workshop_guest_body({}, { locale })}
		/>
	{:else if status === "unauthorized"}
		<WorkshopPanel
			title={m.workshop_unauthorized_title({}, { locale })}
			body={m.workshop_unauthorized_body({}, { locale })}
		/>
	{:else if status === "error"}
		<WorkshopPanel title={m.workshop_error({}, { locale })} tone="danger">
			{#snippet action()}
				<button type="button" class="btn-secondary" onclick={load}>
					{m.workshop_retry({}, { locale })}
				</button>
			{/snippet}
		</WorkshopPanel>
	{:else if mod}
		<header class="workshop-detail-head">
			<div class="workshop-detail-title">
				<h2>{mod.name}</h2>
				<div class="workshop-author-card font-tiny">
					{#if mod.author}
						<p class="workshop-detail-author">
							<span class="sr-only"
								>{m.workshop_item_author({}, { locale })}:
							</span>{m.workshop_card_by({ author: mod.author.username }, { locale })}
						</p>
					{/if}
					{#if mod.credits}
						<p class="workshop-detail-credits">
							{m.workshop_item_credits({ credits: mod.credits }, { locale })}
						</p>
					{/if}
					<p class="workshop-detail-credits">
						{m.workshop_updated_on({ date: formatWorkshopDate(mod.updated_s, locale) }, { locale })}
					</p>
				</div>
				<div class="workshop-detail-badges">
					{#if mod.owned}
						<span class="workshop-owned pixel-bordered">{m.workshop_owned({}, { locale })}</span>
					{/if}
					<WorkshopBadge status={mod.status} visibility={mod.visibility} />
					{#if mod.entitlement_required}
						<span class="workshop-entitlement pixel-bordered"
							>{m.workshop_detail_entitlement({}, { locale })}</span
						>
					{/if}
				</div>
			</div>
			<div class="workshop-detail-actions">
				{#if isAuthor}
					<button type="button" class="btn" onclick={() => onedit(mod.mod_id)}>
						<i class="pia pixelart-icons-font-edit" aria-hidden="true"></i>
						{m.workshop_detail_edit({}, { locale })}
					</button>
					<button type="button" class="btn-danger" onclick={() => (confirmOpen = true)}>
						{m.workshop_detail_delete({}, { locale })}
					</button>
				{/if}
			</div>
		</header>

		{#if explanation()}
			<WorkshopPanel
				title={mod.status === "blocked"
					? m.workshop_status_blocked({}, { locale })
					: mod.visibility === "public"
						? m.workshop_status_review({}, { locale })
						: m.workshop_status_draft({}, { locale })}
				body={explanation()}
				tone={mod.status === "blocked" ? "danger" : "neutral"}
			/>
		{/if}

		<div class="workshop-detail-main">
			<WorkshopGallery
				modId={mod.mod_id}
				name={mod.name}
				capsuleUrl={mod.capsule_url}
				galleryUrls={mod.gallery_urls}
			/>

			<aside class="workshop-detail-side" aria-label={m.workshop_item_facts({}, { locale })}>
				<div class="workshop-get-slot" data-slot="get">
					{#if canAcquire && signedIn}
						<div class="workshop-get-row">
							<button
								type="button"
								class="btn workshop-get-button"
								disabled={acquireState === "acquiring"}
								onclick={acquire}
							>
								{acquireState === "acquiring"
									? m.workshop_get_busy({}, { locale })
									: m.workshop_get({}, { locale })}
							</button>
							<span class="workshop-get-free pixel-bordered"
								>{m.workshop_get_free({}, { locale })}</span
							>
						</div>
					{:else if canAcquire}
						<p class="workshop-muted font-tiny">{m.workshop_get_signin({}, { locale })}</p>
					{:else if mod.owned && signedIn}
						<div class="workshop-get-row">
							<span class="workshop-get-owned pixel-bordered"
								>{m.workshop_get_owned({}, { locale })}</span
							>
							<button
								type="button"
								class="btn-secondary workshop-get-button"
								onclick={() => storeNavigation.goto("decks")}
							>
								{m.workshop_get_in_decks({}, { locale })}
							</button>
						</div>
					{/if}
					{#if mod.players !== undefined && (mod.owned || acquireState === "done")}
						<p class="workshop-muted font-tiny">
							{m.workshop_get_players({ count: mod.players }, { locale })}
						</p>
					{/if}
					<p
						class="workshop-get-message font-tiny"
						class:workshop-inline-error={acquireState === "error"}
						role={acquireState === "error" ? "alert" : "status"}
						aria-live={acquireState === "error" ? "assertive" : "polite"}
					>
						{acquireMessage}
					</p>
				</div>

				<dl class="workshop-facts">
					<div class="workshop-fact">
						<dt>{m.workshop_version({}, { locale })}</dt>
						<dd>{m.workshop_version_value({ version: mod.version }, { locale })}</dd>
					</div>
					<div class="workshop-fact">
						<dt>{m.workshop_updated({}, { locale })}</dt>
						<dd>{formatWorkshopTime(mod.updated_s, locale)}</dd>
					</div>
					<div class="workshop-fact">
						<dt>{m.workshop_published({}, { locale })}</dt>
						<dd>{formatWorkshopTime(mod.published_s, locale)}</dd>
					</div>
					<div class="workshop-fact">
						<dt>{m.workshop_size({}, { locale })}</dt>
						<dd>{formatBundleBytes(mod.bundle_bytes)}</dd>
					</div>
					{#if isAuthor}
						<div class="workshop-fact">
							<dt>{m.workshop_visibility({}, { locale })}</dt>
							<dd>{visibilityLabel(mod.visibility)}</dd>
						</div>
						<div class="workshop-fact">
							<dt>{m.workshop_status({}, { locale })}</dt>
							<dd>
								<WorkshopBadge status={mod.status} visibility={mod.visibility} size="small" />
							</dd>
						</div>
					{/if}
					{#if mod.tags.length > 0}
						<div class="workshop-fact">
							<dt>{m.workshop_item_tags({}, { locale })}</dt>
							<dd class="workshop-detail-tags">
								{#each mod.tags as tag (tag)}
									<span class="workshop-tag-chip font-tiny">{tag}</span>
								{/each}
							</dd>
						</div>
					{/if}
				</dl>

				<div class="workshop-report">
					<button
						type="button"
						class="btn-secondary"
						disabled
						aria-describedby="workshop-report-later"
					>
						{m.workshop_report({}, { locale })}
					</button>
					<p id="workshop-report-later" class="workshop-muted font-tiny">
						{m.workshop_report_later({}, { locale })}
					</p>
				</div>
			</aside>
		</div>

		<section class="workshop-section" aria-labelledby="workshop-description-title">
			<h3 id="workshop-description-title">{m.workshop_item_description({}, { locale })}</h3>
			<WorkshopMarkdown source={mod.description_md} />
		</section>

		{#if isAuthor}
			<section class="workshop-section">
				<h3>{m.workshop_edit_visibility({}, { locale })}</h3>
				<WorkshopVisibilityPicker
					value={mod.visibility}
					pending={visibilityPending}
					onselect={changeVisibility}
				/>
				{#if visibilityError}
					<p class="workshop-inline-error" role="alert">{visibilityError}</p>
				{/if}
			</section>
		{/if}

		<section class="workshop-section">
			<h3>{m.workshop_detail_versions({}, { locale })}</h3>
			{#if mod.versions.length === 0}
				<p class="workshop-muted font-tiny">{m.workshop_detail_no_versions({}, { locale })}</p>
			{:else}
				<ol class="workshop-versions">
					{#each mod.versions as version (version.version)}
						<li class="workshop-version pixel-bordered">
							<span class="workshop-version-name">{version.version}</span>
							<span class="workshop-version-hash font-tiny" title={version.bundle_hash}
								>{shortBundleHash(version.bundle_hash)}</span
							>
							<span class="workshop-version-meta font-tiny"
								>{formatBundleBytes(version.bundle_bytes)} · {formatWorkshopTime(
									version.created_s,
									locale
								)}</span
							>
						</li>
					{/each}
				</ol>
			{/if}
		</section>

		{#if isAuthor}
			<WorkshopDeleteDialog bind:open={confirmOpen} modId={mod.mod_id} ondone={ondeleted} />
		{/if}
	{/if}
</div>

<style>
	.workshop-detail {
		display: flex;
		flex-direction: column;
		gap: 1rem;
	}

	.workshop-back {
		display: inline-flex;
		align-items: center;
		gap: var(--space-2);
		align-self: flex-start;
		min-height: 44px;
		padding: 0 var(--space-2);
		background: transparent;
		border: none;
		color: var(--accent);
		cursor: pointer;
	}

	.workshop-detail-head {
		display: flex;
		flex-wrap: wrap;
		align-items: flex-start;
		justify-content: space-between;
		gap: var(--space-3);
	}

	.workshop-detail-author {
		margin: 0;
		opacity: 0.75;
	}

	.workshop-detail-title h2 {
		margin: 0 0 var(--space-2);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.35rem;
		letter-spacing: 0.04em;
		overflow-wrap: anywhere;
		color: var(--text-h);
	}

	.workshop-detail-badges {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
	}

	.workshop-owned,
	.workshop-entitlement {
		display: inline-flex;
		align-items: center;
		padding: 1px calc(var(--space-2) + 2px);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.7rem;
		line-height: 1.3;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		--pc-fill: var(--surface-deep);
	}

	.workshop-owned {
		--pc-border: var(--accent);
		color: var(--accent);
	}

	.workshop-entitlement {
		--pc-border: var(--gold);
		color: var(--gold);
	}

	.workshop-detail-actions {
		display: flex;
		flex-wrap: wrap;
		gap: var(--space-2);
	}

	.workshop-detail-actions .btn,
	.workshop-detail-actions .btn-danger {
		display: inline-flex;
		align-items: center;
		gap: var(--space-2);
		min-height: 44px;
	}

	.workshop-detail-main {
		display: flex;
		flex-direction: column;
		gap: var(--space-3);
		min-width: 0;
	}

	@media (min-width: 1024px) {
		.workshop-detail-main {
			display: grid;
			grid-template-columns: minmax(0, 3fr) minmax(16rem, 2fr);
			align-items: start;
		}
	}

	.workshop-detail-side {
		display: flex;
		flex-direction: column;
		gap: var(--space-3);
		min-width: 0;
	}

	.workshop-get-slot {
		display: flex;
		flex-direction: column;
		gap: var(--space-2);
	}

	.workshop-get-row {
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		gap: var(--space-2);
	}

	.workshop-get-button {
		min-height: 44px;
		transition: opacity 0.15s ease;
	}

	.workshop-get-button:focus-visible {
		outline: 2px solid var(--accent);
		outline-offset: 2px;
	}

	.workshop-get-button:disabled {
		opacity: 0.6;
		cursor: progress;
	}

	.workshop-get-free,
	.workshop-get-owned {
		display: inline-flex;
		padding: 1px calc(var(--space-2) + 2px);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.7rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		--pc-fill: var(--surface-deep);
		--pc-border: var(--accent);
		color: var(--accent);
	}

	.workshop-get-message:empty {
		display: none;
	}

	@media (prefers-reduced-motion: reduce) {
		.workshop-get-button {
			transition: none;
		}
	}

	.workshop-author-card {
		display: flex;
		flex-direction: column;
		gap: 0.15rem;
		margin-bottom: var(--space-2);
	}

	.workshop-detail-credits {
		margin: 0;
		opacity: 0.75;
		overflow-wrap: anywhere;
	}

	.workshop-detail-tags {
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

	.workshop-report {
		display: flex;
		flex-direction: column;
		align-items: flex-start;
		gap: var(--space-1);
	}

	.workshop-report .btn-secondary {
		min-height: 44px;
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

	.workshop-facts {
		display: grid;
		grid-template-columns: repeat(auto-fit, minmax(9rem, 1fr));
		gap: var(--space-2) var(--space-3);
		margin: 0;
		padding: var(--space-3);
		background: var(--surface-deep);
		border: 2px solid var(--border);
	}

	.workshop-fact {
		display: flex;
		flex-direction: column;
		gap: 0.2rem;
		min-width: 0;
	}

	.workshop-fact dt {
		font-family: var(--tiny);
		font-size: 0.72rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text);
	}

	.workshop-fact dd {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		color: var(--text-h);
		overflow-wrap: anywhere;
	}

	.workshop-section {
		display: flex;
		flex-direction: column;
		gap: var(--space-2);
	}

	.workshop-section h3 {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.95rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.workshop-versions {
		display: flex;
		flex-direction: column;
		gap: 0.4rem;
		margin: 0;
		padding: 0;
		list-style: none;
	}

	.workshop-version {
		display: grid;
		grid-template-columns: minmax(0, 1fr) auto;
		gap: 0.15rem var(--space-3);
		padding: var(--space-2) var(--space-3);
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
	}

	.workshop-version-name {
		font-family: var(--pypx);
		font-weight: 800;
		color: var(--text-h);
	}

	.workshop-version-hash {
		font-family: var(--monogram);
		color: var(--text);
		overflow-wrap: anywhere;
	}

	.workshop-version-meta {
		grid-column: 1 / -1;
		color: var(--text);
	}

	.workshop-inline-error {
		margin: 0;
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--danger);
	}

	.workshop-muted {
		margin: 0;
		color: var(--text);
	}
</style>
