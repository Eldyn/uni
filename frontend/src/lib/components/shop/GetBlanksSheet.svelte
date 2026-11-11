<!-- The Get Blanks sheet: the ways to earn Blanks the server enables, one tile
     each. A centred modal on the rail, a bottom sheet in the bottom-bar
     layout. With no provider it shows the client-only "Coming soon" stub.
     It never sets the balance: claims go through the store to the server. -->
<script lang="ts">
	import { onMount } from "svelte";
	import Modal from "$components/common/Modal.svelte";
	import BlanksProviderTile from "$components/shop/BlanksProviderTile.svelte";
	import { shopItemText } from "$components/shop/ItemCard.svelte";
	import { blanksWaitEnd } from "$lib/shop/blanksWait";
	import { storeBlanks } from "$stores/blanks.svelte";
	import { storeI18n } from "$stores/i18n.svelte";

	const TICK_MS = 1000;

	const titleId = $props.id();
	const locale = $derived(storeI18n.locale);

	let nowSeconds = $state(storeBlanks.serverNow());

	const title = $derived(shopItemText("shop_blanks_title", "Get Blanks", locale));
	const closeLabel = $derived(shopItemText("shop_blanks_close", "Close", locale));
	const loadingText = $derived(shopItemText("shop_blanks_loading", "Loading offers...", locale));
	const loadErrorText = $derived(
		shopItemText("shop_blanks_load_error", "Could not load the offers.", locale)
	);
	const retryLabel = $derived(shopItemText("shop_blanks_retry", "Try again", locale));
	const emptyText = $derived(
		shopItemText("shop_blanks_empty", "No offers right now. Win matches to earn Blanks.", locale)
	);

	const providers = $derived(storeBlanks.providers);
	const hasProviders = $derived(providers.length > 0);
	const isLoading = $derived(storeBlanks.status === "loading" && !hasProviders);
	const loadFailed = $derived(storeBlanks.status === "error" && !hasProviders);

	/** Wait ends that already asked for fresh counters, so each asks once. */
	const reloadedWaitEnds = new Set<string>();

	$effect(() => {
		void providers;
		nowSeconds = storeBlanks.serverNow();
	});

	$effect(() => {
		if (storeBlanks.status !== "ready") return;
		const ended = providers.find(
			(provider) => !provider.available && nowSeconds >= blanksWaitEnd(provider)
		);
		if (ended === undefined) return;
		const waitKey = `${ended.id}:${blanksWaitEnd(ended)}`;
		if (reloadedWaitEnds.has(waitKey)) return;
		reloadedWaitEnds.add(waitKey);
		void storeBlanks.load();
	});

	function close(): void {
		storeBlanks.close();
	}

	onMount(() => {
		// INFO: the sheet mounts only while open, so the clock ticks only then.
		const timer = setInterval(() => (nowSeconds = storeBlanks.serverNow()), TICK_MS);
		return () => clearInterval(timer);
	});
</script>

<Modal
	open={true}
	onclose={close}
	{titleId}
	overlayClass="get-blanks-overlay"
	contentClass="get-blanks-panel pixel-bordered"
>
	<header class="blanks-header">
		<h2 class="blanks-title" id={titleId}>{title}</h2>
		<button type="button" class="blanks-close" aria-label={closeLabel} onclick={close}>
			<span class="pia pixelart-icons-font-close" aria-hidden="true"></span>
		</button>
	</header>

	<div class="blanks-body">
		{#if isLoading}
			<p class="blanks-note font-tiny" role="status">{loadingText}</p>
		{:else if loadFailed}
			<div class="blanks-error">
				<p class="blanks-note" role="status">{loadErrorText}</p>
				<button type="button" class="blanks-retry btn-secondary" onclick={() => storeBlanks.load()}
					>{retryLabel}</button
				>
			</div>
		{:else if storeBlanks.isEmpty}
			<ul class="blanks-tiles">
				<BlanksProviderTile provider={null} {nowSeconds} {locale} />
			</ul>
			<p class="blanks-note font-tiny">{emptyText}</p>
		{:else}
			<ul class="blanks-tiles">
				{#each providers as provider (provider.id)}
					<BlanksProviderTile
						{provider}
						{nowSeconds}
						{locale}
						running={storeBlanks.running.has(provider.id)}
						message={storeBlanks.messages[provider.id]}
						onrun={() => storeBlanks.run(provider.id)}
					/>
				{/each}
			</ul>
		{/if}
	</div>
</Modal>

<style>
	/* INFO: Modal portals to <body>, so its overlay and panel take global rules. */
	:global(.modal-overlay.get-blanks-overlay) {
		padding: var(--space-6);
	}

	:global(.modal-content.get-blanks-panel) {
		--pc-fill: var(--bg);
		--pc-border: var(--accent);
		display: flex;
		flex-direction: column;
		gap: var(--space-3);
		width: 100%;
		max-width: 28rem;
		max-height: 100%;
		padding: var(--space-4);
		border: none;
		background: transparent;
		overflow: hidden;
	}

	@media (max-width: 767px) and (min-height: 600px) {
		:global(.modal-overlay.get-blanks-overlay) {
			align-items: flex-end;
			padding: 0;
		}

		:global(.modal-content.get-blanks-panel) {
			max-width: 100%;
			max-height: 85%;
			margin: 0;
			padding: var(--space-3) var(--space-3) var(--space-8);
			box-shadow: none;
		}

		/* INFO: env() stays a standalone value; jsdom cannot parse it nested. */
		.blanks-body {
			padding-bottom: env(safe-area-inset-bottom);
		}
	}

	@media (max-width: 767px) and (min-height: 600px) and (prefers-reduced-motion: no-preference) {
		:global(.modal-content.get-blanks-panel) {
			animation: blanks-sheet-rise 220ms ease-out;
		}
	}

	@keyframes -global-blanks-sheet-rise {
		from {
			transform: translateY(100%);
		}
		to {
			transform: translateY(0);
		}
	}

	.blanks-header {
		display: flex;
		flex: none;
		align-items: center;
		justify-content: space-between;
		gap: var(--space-3);
	}

	.blanks-title {
		margin: 0;
		font-family: var(--pypx);
		font-weight: 800;
		font-size: 1.1rem;
		letter-spacing: 0.08em;
		text-transform: uppercase;
		color: var(--text-h);
	}

	.blanks-close {
		display: inline-flex;
		flex: none;
		align-items: center;
		justify-content: center;
		min-width: 48px;
		min-height: 48px;
		padding: 0;
		border: 2px solid var(--border);
		background: var(--surface-deep);
		color: var(--text-h);
		font-size: 1.25rem;
		cursor: pointer;
	}

	.blanks-close:hover {
		border-color: var(--accent);
	}

	.blanks-body {
		display: flex;
		flex: 1;
		flex-direction: column;
		gap: var(--space-3);
		min-height: 0;
		overflow-y: auto;
		overscroll-behavior: contain;
	}

	.blanks-tiles {
		display: flex;
		flex-direction: column;
		gap: var(--space-3);
		margin: 0;
		padding: 0;
	}

	.blanks-note {
		margin: 0;
		color: var(--text);
		letter-spacing: 0.06em;
		text-align: center;
	}

	.blanks-error {
		display: flex;
		flex-direction: column;
		align-items: center;
		gap: var(--space-3);
		padding: var(--space-4);
	}

	.blanks-retry {
		min-width: 48px;
		min-height: 48px;
		padding: 0 var(--space-4);
	}
</style>
