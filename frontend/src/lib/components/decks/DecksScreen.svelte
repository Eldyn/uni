<!-- The Decks screen: browse, one deck, the shared-by-code view and the create
     and edit editor. It owns the list and slot loads; the detail and editor
     own their own deck requests. -->
<script lang="ts">
	import { onMount } from "svelte";
	import { storeAuth } from "$stores/auth.svelte";
	import { storeNavigation } from "$stores/navigation.svelte";
	import { storeShop } from "$stores/shop.svelte";
	import { storeShopSpace } from "$stores/shopSpace.svelte";
	import { HOME_BACKGROUND_HINT_CSS } from "$lib/shaders/homePalette";
	import ShopBackdrop from "$components/shop/ShopBackdrop.svelte";
	import DeckDetail from "$components/decks/DeckDetail.svelte";
	import DeckEditor from "$components/decks/DeckEditor.svelte";
	import DeckUnlockDialog from "$components/decks/DeckUnlockDialog.svelte";
	import DecksBrowse from "$components/decks/DecksBrowse.svelte";
	import { sharedCodeFromSearch } from "$lib/decks/decksFormat";
	import { storeDecks, type DeckListQuery } from "$stores/decksStore.svelte";

	const BROWSE_PAGE_SIZE = 50;

	type DecksView =
		| { kind: "browse" }
		| { kind: "detail"; deckId: number }
		| { kind: "shared"; code: string }
		| { kind: "edit"; deckId: number | null };

	const isGuest = $derived(storeAuth.isGuest);
	const balance = $derived(storeShop.status === "ready" ? storeShop.balance : null);

	let view = $state<DecksView>(viewFromKey(storeNavigation.currentView));
	/** The view the editor opened over, so a save can return to it. */
	let editorBase = $state<DecksView | null>(null);
	let unlockOpen = $state(false);
	// INFO: the filters and page outlive the browse view, so a return from a
	//       deck lands on the same page.
	let browseQuery = $state.raw<DeckListQuery>({
		scope: "own",
		limit: BROWSE_PAGE_SIZE,
		offset: 0
	});

	async function loadPage(query: DeckListQuery): Promise<void> {
		browseQuery = query;
		const result = await storeDecks.listDecks(query);
		// INFO: a newer query replaced this one while it was in flight, and the
		//       store total now belongs to that newer query.
		if (browseQuery !== query) return;
		const offset = query.offset ?? 0;
		const limit = query.limit ?? BROWSE_PAGE_SIZE;
		// INFO: deleting the last deck of a page leaves it empty; step back.
		if (result.ok && result.data.length === 0 && offset > 0 && storeDecks.total > 0) {
			const lastOffset = Math.floor((storeDecks.total - 1) / limit) * limit;
			// INFO: the count and the page are separate reads, so they can disagree;
			//       only a page below this one is a real step back.
			if (lastOffset < offset) await loadPage({ ...query, offset: lastOffset });
		}
	}

	function refresh(): void {
		void loadPage(browseQuery);
		if (storeAuth.isLoggedIn) void storeDecks.loadSlots();
	}

	/** The key a view carries on its history entry. */
	function viewKey(next: DecksView): string {
		switch (next.kind) {
			case "browse":
				return "browse";
			case "detail":
				return `detail:${next.deckId}`;
			case "shared":
				return `shared:${next.code}`;
			case "edit":
				return next.deckId === null ? "create" : `edit:${next.deckId}`;
		}
	}

	function viewFromKey(key: string | null): DecksView {
		if (key !== null && key.startsWith("detail:")) {
			return { kind: "detail", deckId: Number(key.slice("detail:".length)) };
		}
		if (key !== null && key.startsWith("shared:")) {
			return { kind: "shared", code: key.slice("shared:".length) };
		}
		if (key !== null && key.startsWith("edit:")) {
			return { kind: "edit", deckId: Number(key.slice("edit:".length)) };
		}
		if (key === "create") return { kind: "edit", deckId: null };
		return { kind: "browse" };
	}

	/** Opens a view on its own history entry, so Back returns to this one. */
	function showView(next: DecksView): void {
		view = next;
		storeNavigation.pushView(viewKey(next));
	}

	/** Applies the view a back or forward gesture landed on. */
	function applyView(key: string | null): void {
		const next = viewFromKey(key);
		if (viewKey(next) === viewKey(view)) return;
		view = next;
		if (next.kind === "browse") refresh();
	}

	function openBrowse(): void {
		view = { kind: "browse" };
		refresh();
		storeNavigation.closeViews();
	}

	function openDetail(deckId: number): void {
		showView({ kind: "detail", deckId });
	}

	function openShared(code: string): void {
		showView({ kind: "shared", code });
	}

	function openEdit(deckId: number): void {
		editorBase = view;
		showView({ kind: "edit", deckId });
	}

	function openCreate(): void {
		editorBase = view;
		showView({ kind: "edit", deckId: null });
	}

	/**
	 * Shows the saved deck. The editor's entry is consumed when the same deck
	 * sits under it, so Back still returns to the browse list; otherwise the
	 * entry becomes the deck, so the deck is not left above a stale editor.
	 */
	function saved(deckId: number): void {
		refresh();
		const beneath = editorBase;
		editorBase = null;
		view = { kind: "detail", deckId };
		if (beneath?.kind !== "detail" || beneath.deckId !== deckId) {
			storeNavigation.replaceView(viewKey(view));
			return;
		}
		storeNavigation.closeView();
	}

	function backFromEdit(): void {
		if (view.kind !== "edit") return;
		if (view.deckId === null) {
			openBrowse();
			return;
		}
		view = { kind: "detail", deckId: view.deckId };
		storeNavigation.closeView();
	}

	function copied(deckId: number): void {
		refresh();
		openDetail(deckId);
	}

	function deleted(): void {
		openBrowse();
	}

	function unlocked(): void {
		refresh();
		void storeShop.fetchMine();
	}

	onMount(() => {
		storeShopSpace.remember("decks");
		storeNavigation.setViewRestore(applyView);

		// INFO: a copied share link lands on /decks?code=CODE.
		const code = sharedCodeFromSearch(window.location.search);
		if (code !== null && viewKey(view) !== `shared:${code}`) openShared(code);

		refresh();
		return () => storeNavigation.setViewRestore(null);
	});
</script>

<div class="decks-screen" style:background-color={HOME_BACKGROUND_HINT_CSS}>
	<ShopBackdrop dim={0.35} />

	<main class="decks-main">
		{#if view.kind === "browse"}
			<DecksBrowse
				decks={storeDecks.decks}
				total={storeDecks.total}
				offset={storeDecks.offset}
				pageSize={storeDecks.pageSize}
				query={browseQuery}
				onquery={(next) => void loadPage(next)}
				status={storeDecks.status}
				failure={storeDecks.failure}
				slots={storeDecks.slots}
				slotsStatus={storeDecks.slotsStatus}
				{isGuest}
				onretry={refresh}
				onunlock={() => (unlockOpen = true)}
				onopen={openDetail}
				onopencode={openShared}
				oncreate={openCreate}
			/>
		{:else if view.kind === "detail"}
			<DeckDetail
				deckId={view.deckId}
				onback={openBrowse}
				onedit={openEdit}
				ondeleted={deleted}
				oncopied={copied}
			/>
		{:else if view.kind === "shared"}
			<DeckDetail
				shareCode={view.code}
				onback={openBrowse}
				onedit={openEdit}
				ondeleted={deleted}
				oncopied={copied}
			/>
		{:else}
			<DeckEditor deckId={view.deckId} onback={backFromEdit} onsaved={saved} />
		{/if}
	</main>

	{#if storeDecks.slots}
		<DeckUnlockDialog
			bind:open={unlockOpen}
			slots={storeDecks.slots}
			{balance}
			onunlocked={unlocked}
		/>
	{/if}
</div>

<style>
	.decks-screen {
		position: relative;
		display: flex;
		flex-direction: column;
		height: 100%;
		min-height: 0;
		overflow-y: auto;
		padding: 1rem;
	}

	.decks-main {
		position: relative;
		z-index: 1;
		display: flex;
		flex-direction: column;
		gap: 1rem;
		min-width: 0;
		min-height: 0;
	}
</style>
