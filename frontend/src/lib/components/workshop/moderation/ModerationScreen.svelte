<!-- The operator review queue: pending items, paging and the selected item's
     preview with approve, reject and take down. A 404 on the queue is the
     hidden-route answer, so it reads as "not available" and names nothing. -->
<script lang="ts">
	import { onMount } from "svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import { storeNavigation } from "$stores/navigation.svelte";
	import WorkshopPanel from "$components/workshop/WorkshopPanel.svelte";
	import { formatWorkshopTime } from "$lib/workshop/workshopFormat";
	import {
		moderationFailureMessage,
		moderationStatusLabel
	} from "$lib/workshop/moderationFormat";
	import ModPreview from "$components/workshop/moderation/ModPreview.svelte";
	import ModerationActionDialog from "$components/workshop/moderation/ModerationActionDialog.svelte";
	import {
		MODERATION_PAGE_SIZE,
		storeWorkshopModeration,
		type ModerationFailure,
		type ModerationPreview,
		type ModerationQueueItem,
		type ModerationResult
	} from "$stores/workshopModerationStore.svelte";

	type QueueStatus = "loading" | "ready" | "error" | "not_available" | "unauthorized";
	type PreviewStatus = "idle" | "loading" | "ready" | "error" | "not_found";
	type ActionKind = "approve" | "reject" | "takedown";

	const locale = $derived(storeI18n.locale);

	let items = $state<ModerationQueueItem[]>([]);
	let page = $state(1);
	let pageSize = $state(MODERATION_PAGE_SIZE);
	let total = $state<number | null>(null);
	let queueStatus = $state<QueueStatus>("loading");
	let queueFailure = $state<ModerationFailure | null>(null);

	let selectedId = $state<string | null>(null);
	let preview = $state<ModerationPreview | null>(null);
	let previewStatus = $state<PreviewStatus>("idle");

	let dialogOpen = $state(false);
	let actionKind = $state<ActionKind>("approve");
	let success = $state<ActionKind | null>(null);

	const pendingLabel = $derived(
		m.workshop_mod_pending_count({ count: total ?? items.length }, { locale })
	);
	const hasNext = $derived(
		total !== null ? page * pageSize < total : items.length >= pageSize
	);
	const hasPrevious = $derived(page > 1);
	const successLabel = $derived(
		success === "approve"
			? m.workshop_mod_success_approved({}, { locale })
			: success === "reject"
				? m.workshop_mod_success_rejected({}, { locale })
				: success === "takedown"
					? m.workshop_mod_success_taken_down({}, { locale })
					: ""
	);

	async function loadQueue(target: number): Promise<void> {
		queueStatus = "loading";
		queueFailure = null;
		const result = await storeWorkshopModeration.listQueue(target);
		if (result.ok) {
			items = result.data.items;
			page = result.data.page;
			pageSize = result.data.page_size;
			total = result.data.total;
			queueStatus = "ready";
			return;
		}
		queueFailure = result;
		queueStatus =
			result.code === "not_available"
				? "not_available"
				: result.code === "unauthorized" || result.code === "forbidden"
					? "unauthorized"
					: "error";
	}

	async function selectItem(modId: string): Promise<void> {
		selectedId = modId;
		preview = null;
		success = null;
		previewStatus = "loading";
		const result = await storeWorkshopModeration.getPreview(modId);
		// INFO: a later click wins; the older answer is dropped.
		if (selectedId !== modId) return;
		if (result.ok) {
			preview = result.data;
			previewStatus = "ready";
			return;
		}
		previewStatus = result.code === "not_found" ? "not_found" : "error";
	}

	function retryPreview(): void {
		if (selectedId) void selectItem(selectedId);
	}

	function openAction(kind: ActionKind): void {
		actionKind = kind;
		dialogOpen = true;
	}

	function submitAction(reason: string): Promise<ModerationResult<true>> {
		if (!selectedId) {
			return Promise.resolve<ModerationResult<true>>({ ok: false, code: "not_found" });
		}
		if (actionKind === "approve") return storeWorkshopModeration.approve(selectedId);
		if (actionKind === "reject") return storeWorkshopModeration.reject(selectedId, reason);
		return storeWorkshopModeration.takedown(selectedId, reason);
	}

	function actionDone(): void {
		success = actionKind;
		selectedId = null;
		preview = null;
		previewStatus = "idle";
		// INFO: the last row of a later page leaves an empty page behind.
		const target = items.length <= 1 && page > 1 ? page - 1 : page;
		void loadQueue(target);
	}

	function signIn(): void {
		storeNavigation.gotoAuth("login");
	}

	onMount(() => {
		void loadQueue(1);
	});
</script>

<div class="workshop-mod">
	<header class="workshop-mod-head">
		<div class="workshop-mod-head-text">
			<h2 class="workshop-mod-title">{m.workshop_mod_title({}, { locale })}</h2>
			<p class="workshop-mod-subtitle font-tiny">{m.workshop_mod_subtitle({}, { locale })}</p>
		</div>
		{#if queueStatus === "ready"}
			<p class="workshop-mod-pending font-tiny">{pendingLabel}</p>
		{/if}
	</header>

	{#if success}
		<p class="workshop-mod-success" role="status">{successLabel}</p>
	{/if}

	{#if queueStatus === "loading" && items.length === 0}
		<WorkshopPanel title={m.workshop_mod_loading({}, { locale })}>
			<div class="workshop-mod-loading-bar" aria-hidden="true"></div>
		</WorkshopPanel>
	{:else if queueStatus === "not_available"}
		<WorkshopPanel
			title={m.workshop_mod_unavailable_title({}, { locale })}
			body={m.workshop_mod_unavailable_body({}, { locale })}
		/>
	{:else if queueStatus === "unauthorized"}
		<WorkshopPanel
			title={m.workshop_unauthorized_title({}, { locale })}
			body={m.workshop_unauthorized_body({}, { locale })}
		>
			{#snippet action()}
				<button type="button" class="btn" onclick={signIn}>
					{m.workshop_sign_in({}, { locale })}
				</button>
			{/snippet}
		</WorkshopPanel>
	{:else if queueStatus === "error"}
		<WorkshopPanel
			title={m.workshop_mod_error({}, { locale })}
			body={queueFailure ? moderationFailureMessage(queueFailure.code, locale) : ""}
			tone="danger"
		>
			{#snippet action()}
				<button type="button" class="btn-secondary" onclick={() => loadQueue(page)}>
					{m.workshop_mod_retry({}, { locale })}
				</button>
			{/snippet}
		</WorkshopPanel>
	{:else if items.length === 0}
		<WorkshopPanel
			title={m.workshop_mod_empty_title({}, { locale })}
			body={m.workshop_mod_empty_body({}, { locale })}
		/>
	{:else}
		<div class="workshop-mod-layout">
			<section class="workshop-mod-queue" aria-label={m.workshop_mod_queue_label({}, { locale })}>
				<h3 class="workshop-mod-queue-title">{m.workshop_mod_queue({}, { locale })}</h3>
				<div class="workshop-mod-columns font-tiny" aria-hidden="true">
					<span>{m.workshop_mod_col_name({}, { locale })}</span>
					<span>{m.workshop_mod_col_author({}, { locale })}</span>
					<span>{m.workshop_mod_col_version({}, { locale })}</span>
					<span>{m.workshop_mod_col_updated({}, { locale })}</span>
					<span>{m.workshop_mod_col_status({}, { locale })}</span>
				</div>
				<ul class="workshop-mod-rows">
					{#each items as item (item.mod_id)}
						<li>
							<button
								type="button"
								class="workshop-mod-row pixel-bordered"
								data-selected={selectedId === item.mod_id}
								aria-current={selectedId === item.mod_id ? "true" : undefined}
								onclick={() => selectItem(item.mod_id)}
							>
								<span class="workshop-mod-cell" data-col="name">
									<span class="workshop-mod-cell-label">{m.workshop_mod_col_name({}, { locale })}</span>
									<span class="workshop-mod-name">{item.name}</span>
									<span class="workshop-mod-id font-tiny">{item.mod_id}</span>
								</span>
								<span class="workshop-mod-cell font-tiny" data-col="author">
									<span class="workshop-mod-cell-label"
										>{m.workshop_mod_col_author({}, { locale })}</span
									>
									<span>{item.author ?? "—"}</span>
								</span>
								<span class="workshop-mod-cell font-tiny" data-col="version">
									<span class="workshop-mod-cell-label"
										>{m.workshop_mod_col_version({}, { locale })}</span
									>
									<span>{item.version === "" ? "—" : item.version}</span>
								</span>
								<span class="workshop-mod-cell font-tiny" data-col="updated">
									<span class="workshop-mod-cell-label"
										>{m.workshop_mod_col_updated({}, { locale })}</span
									>
									<span>{formatWorkshopTime(item.updated_s, locale)}</span>
								</span>
								<span class="workshop-mod-cell" data-col="status">
									<span class="workshop-mod-cell-label"
										>{m.workshop_mod_col_status({}, { locale })}</span
									>
									<span class="workshop-mod-status pixel-bordered" data-tone={item.status}>
										{moderationStatusLabel(item.status, locale)}
									</span>
								</span>
							</button>
						</li>
					{/each}
				</ul>

				<nav class="workshop-mod-paging" aria-label={m.workshop_mod_queue({}, { locale })}>
					<button
						type="button"
						class="btn-secondary"
						disabled={!hasPrevious}
						onclick={() => loadQueue(page - 1)}
					>
						{m.workshop_mod_prev({}, { locale })}
					</button>
					<span class="font-tiny">
						{m.workshop_mod_page_of(
							{ page, pages: total === null ? page : Math.max(1, Math.ceil(total / pageSize)) },
							{ locale }
						)}
					</span>
					<button
						type="button"
						class="btn-secondary"
						disabled={!hasNext}
						onclick={() => loadQueue(page + 1)}
					>
						{m.workshop_mod_next({}, { locale })}
					</button>
				</nav>
			</section>

			<ModPreview
				{preview}
				status={previewStatus}
				onretry={retryPreview}
				onapprove={() => openAction("approve")}
				onreject={() => openAction("reject")}
				ontakedown={() => openAction("takedown")}
			/>
		</div>
	{/if}
</div>

<ModerationActionDialog
	bind:open={dialogOpen}
	kind={actionKind}
	itemName={preview?.name ?? ""}
	onsubmit={submitAction}
	ondone={actionDone}
/>

<style>
	.workshop-mod {
		display: flex;
		flex-direction: column;
		gap: var(--space-3);
		min-width: 0;
	}

	.workshop-mod-head {
		display: flex;
		flex-wrap: wrap;
		align-items: flex-end;
		justify-content: space-between;
		gap: var(--space-2) var(--space-3);
	}

	.workshop-mod-head-text {
		display: flex;
		flex-direction: column;
		gap: 0.2rem;
		min-width: 0;
	}

	.workshop-mod-title {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.5rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
		text-shadow: 2px 2px 0 var(--pixel-shadow);
	}

	.workshop-mod-subtitle {
		margin: 0;
		color: var(--text);
	}

	.workshop-mod-pending {
		margin: 0;
		color: var(--gold);
	}

	.workshop-mod-success {
		margin: 0;
		padding: var(--space-2) var(--space-3);
		font-family: var(--tiny);
		font-size: var(--text-small);
		color: var(--accent);
		background: var(--surface-deep);
		border-left: 3px solid var(--accent);
	}

	.workshop-mod-layout {
		display: grid;
		grid-template-columns: minmax(0, 1fr);
		gap: var(--space-3);
		min-width: 0;
	}

	@media (min-width: 900px) {
		.workshop-mod-layout {
			grid-template-columns: minmax(0, 1.5fr) minmax(0, 1fr);
			align-items: start;
		}
	}

	.workshop-mod-queue {
		display: flex;
		flex-direction: column;
		gap: var(--space-2);
		min-width: 0;
	}

	.workshop-mod-queue-title {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.workshop-mod-columns {
		display: none;
	}

	.workshop-mod-rows {
		display: flex;
		flex-direction: column;
		gap: 0.4rem;
		margin: 0;
		padding: 0;
		list-style: none;
	}

	.workshop-mod-row {
		display: grid;
		grid-template-columns: minmax(0, 1fr);
		gap: 0.2rem var(--space-3);
		width: 100%;
		padding: var(--space-2) var(--space-3);
		text-align: left;
		color: var(--text);
		cursor: pointer;
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
		transition: transform var(--duration-fast, 120ms) var(--ease-step, steps(4, jump-end));
	}

	.workshop-mod-row:hover,
	.workshop-mod-row:focus-visible {
		--pc-border: var(--accent);
	}

	.workshop-mod-row[data-selected="true"] {
		--pc-border: var(--accent);
	}

	.workshop-mod-cell {
		display: flex;
		flex-direction: column;
		gap: 0.1rem;
		min-width: 0;
	}

	.workshop-mod-cell-label {
		font-family: var(--tiny);
		font-size: 0.68rem;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		color: var(--text);
		opacity: 0.75;
	}

	.workshop-mod-name {
		font-family: var(--pypx);
		font-weight: 800;
		color: var(--text-h);
		overflow-wrap: anywhere;
	}

	.workshop-mod-id {
		opacity: 0.7;
		overflow-wrap: anywhere;
	}

	.workshop-mod-cell[data-col="status"] .workshop-mod-status {
		align-self: flex-start;
	}

	.workshop-mod-status {
		display: inline-flex;
		padding: 1px calc(var(--space-2) + 2px);
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 0.62rem;
		line-height: 1.3;
		letter-spacing: 0.06em;
		text-transform: uppercase;
		--pc-fill: var(--surface);
		--pc-border: var(--border);
		color: var(--text);
	}

	.workshop-mod-status[data-tone="pending"] {
		--pc-border: var(--gold);
		color: var(--gold);
	}

	.workshop-mod-status[data-tone="published"] {
		--pc-border: var(--accent);
		color: var(--accent);
	}

	.workshop-mod-status[data-tone="rejected"],
	.workshop-mod-status[data-tone="taken_down"] {
		--pc-border: var(--danger);
		color: var(--danger);
	}

	.workshop-mod-paging {
		display: flex;
		flex-wrap: wrap;
		align-items: center;
		justify-content: space-between;
		gap: var(--space-2);
	}

	.workshop-mod-paging .btn-secondary {
		min-height: 44px;
	}

	@media (min-width: 720px) {
		.workshop-mod-columns {
			display: grid;
			grid-template-columns:
				minmax(0, 2fr) minmax(0, 1fr) minmax(0, 0.8fr) minmax(0, 1fr)
				minmax(0, 0.8fr);
			gap: var(--space-3);
			padding: 0 var(--space-3);
			color: var(--text);
			letter-spacing: 0.06em;
			text-transform: uppercase;
		}

		.workshop-mod-row {
			grid-template-columns:
				minmax(0, 2fr) minmax(0, 1fr) minmax(0, 0.8fr) minmax(0, 1fr)
				minmax(0, 0.8fr);
			align-items: center;
		}

		.workshop-mod-cell-label {
			display: none;
		}
	}

	.workshop-mod-loading-bar {
		width: 100%;
		height: 6px;
		background: repeating-linear-gradient(90deg, var(--accent) 0 8px, var(--surface) 8px 16px);
		animation: workshop-mod-loading 1s steps(8, end) infinite;
	}

	@keyframes workshop-mod-loading {
		to {
			background-position: 16px 0;
		}
	}

	@media (prefers-reduced-motion: reduce) {
		.workshop-mod-row {
			transition: none;
		}

		.workshop-mod-loading-bar {
			animation: none;
		}
	}
</style>
