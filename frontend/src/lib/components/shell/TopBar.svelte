<script lang="ts">
	import { storeNavigation, type AppScreen } from "$stores/navigation.svelte";
	import { storeAuth } from "$stores/auth.svelte";
	import { storeAvatar } from "$stores/avatar.svelte";
	import { storeLobby } from "$stores/lobby.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import { storeShop } from "$stores/shop.svelte";
	import { storeBlanks } from "$stores/blanks.svelte";
	import Avatar from "$components/common/Avatar.svelte";
	import BalanceChip from "$components/shop/BalanceChip.svelte";
	import GetBlanksSheet from "$components/shop/GetBlanksSheet.svelte";
	import TextEffects from "$components/common/TextEffects.svelte";
	import { acceleratorKey } from "$lib/actions/keyboardAccelerators";
	import { storeTopbarContent } from "$stores/topbarContent.svelte";
	import * as m from "$lib/paraglide/messages.js";

	const SCREEN_TITLES: Partial<Record<string, () => string>> = {
		main: () => m.main_title({}, { locale: storeI18n.locale }),
		lobbies: () => m.browse_title({}, { locale: storeI18n.locale }),
		lobby: () => m.lobby_title({}, { locale: storeI18n.locale }),
		decks: () => m.decks_title({}, { locale: storeI18n.locale }),
		shop: () => m.shop_title({}, { locale: storeI18n.locale }),
		wardrobe: () => m.wardrobe_title({}, { locale: storeI18n.locale }),
		collection: () => m.collection_title({}, { locale: storeI18n.locale }),
		profile: () => m.profile_title({}, { locale: storeI18n.locale }),
		stats: () => m.leaderboard_title({}, { locale: storeI18n.locale }),
		settings: () => m.settings_title({}, { locale: storeI18n.locale })
	};

	// Shop and My Collection are two tabs of one space; the title flips between them.
	const TITLE_SWAPS: Partial<Record<AppScreen, AppScreen>> = {
		shop: "collection",
		collection: "shop"
	};

	const title = $derived(SCREEN_TITLES[storeNavigation.current]?.() ?? "");
	const swapTarget = $derived(TITLE_SWAPS[storeNavigation.current]);
	const swapLabel = $derived(
		swapTarget
			? m.title_swap_to(
					{ target: SCREEN_TITLES[swapTarget]?.() ?? "" },
					{ locale: storeI18n.locale }
				)
			: ""
	);
	// The lobby screen promotes its settings control into the topbar on mobile
	// (the secondary header keeps it on desktop), so the topbar needs to know
	// when to make room for it.
	const isLobbyScreen = $derived(storeNavigation.current === "lobby");

	const readyCount = $derived(
		storeLobby.current
			? (storeLobby.current.members as Array<{ is_ready?: boolean }>).filter((m) => m.is_ready)
					.length
			: 0
	);
	const memberCount = $derived(storeLobby.current?.members.length ?? 0);
	// The chip's status glyph mirrors the lobby seat badge: a green check while
	// the local player is ready, a yellow clock otherwise.
	const selfReady = $derived(
		storeLobby.current?.members.find((member) => member.username === storeAuth.username)
			?.is_ready ?? false
	);

	// Guests have no account economy, and an unfetched balance reads as unknown.
	const showBalance = $derived(!storeAuth.isGuest && storeShop.status === "ready");

	function openLobby() {
		storeNavigation.goto("lobby");
	}

	function openProfile() {
		storeNavigation.goto("profile");
	}

	function openGetBlanks() {
		void storeBlanks.openSheet();
	}
</script>

<header class="shell-topbar">
	<div class="shell-topbar-left">
		{#if swapTarget}
			<div class="shell-topbar-swap-slot">
				<button
					class="shell-topbar-swap pixel-corners"
					onclick={() => storeNavigation.goto(swapTarget, { replace: true })}
					title={swapLabel}
					aria-label={swapLabel}
				>
					<i class="pia pixelart-icons-font-arrows-horizontal" aria-hidden="true"></i>
				</button>
			</div>
		{/if}
		<h1 class="shell-topbar-title" class:hide-mobile-title={isLobbyScreen}>{title}</h1>
		{#if storeTopbarContent.actions}
			<div class="shell-topbar-actions">
				{@render storeTopbarContent.actions()}
			</div>
		{/if}
	</div>

	{#if storeTopbarContent.current}
		<div class="shell-topbar-content" class:hide-mobile-content={isLobbyScreen}>
			{@render storeTopbarContent.current()}
		</div>
	{/if}

	<div class="shell-topbar-right">
		{#if storeLobby.isInLobby && !isLobbyScreen}
			<button
				class="shell-topbar-chip"
				onclick={openLobby}
				title={m.lobby_topbar_open_tooltip({}, { locale: storeI18n.locale })}
			>
				<i class="pia pixelart-icons-font-users text-sm" aria-hidden="true"></i>
				<span class="opacity-60">{readyCount}/{memberCount}</span>
				<i
					class="pia {selfReady
						? 'pixelart-icons-font-check text-success'
						: 'pixelart-icons-font-clock text-gold'} text-sm"
					aria-hidden="true"
				></i>
			</button>
		{/if}
		{#if storeLobby.isInLobby && !isLobbyScreen}
			<!-- Fast exit while the player is elsewhere in the app (the lobby
			     screen itself has its own red leave button in the header). -->
			<button
				class="shell-topbar-exit"
				onclick={() => storeLobby.leave()}
				title={m.lobby_exit_tooltip({}, { locale: storeI18n.locale })}
				aria-label={m.lobby_exit_tooltip({}, { locale: storeI18n.locale })}
			>
				<i class="pia pixelart-icons-font-logout text-sm" aria-hidden="true"></i>
			</button>
		{/if}
		<button
			class="shell-topbar-identity"
			onclick={openProfile}
			aria-label={storeAuth.username}
			aria-keyshortcuts={acceleratorKey("profile")}
		>
			<Avatar loadout={storeAvatar.loadout} size={32} />
			<span class="shell-topbar-username">
				<TextEffects
					text={storeAuth.username}
					effect="undulate"
					class="font-tiny text-accent"
					amplitude={6}
					speed={2}
					frequency={0.15}
				/>
			</span>
		</button>
		{#if showBalance}
			<BalanceChip balance={storeShop.balance} onadd={openGetBlanks} />
		{/if}
	</div>
</header>

{#if storeBlanks.open}
	<GetBlanksSheet />
{/if}

<style>
	.shell-topbar {
		position: relative;
		z-index: 10;
		display: flex;
		align-items: center;
		justify-content: space-between;
		gap: var(--space-3);
		min-height: 52px;
		padding: var(--space-2) var(--space-4);
		background: var(--bg);
		border-bottom: 2px solid var(--border);
		--swap-glyph-size: 1.75rem;
	}
	.shell-topbar-left {
		display: flex;
		align-items: center;
		gap: var(--space-2);
		min-width: 0;
	}
	.shell-topbar-title {
		font-family: var(--heading);
		font-size: var(--text-title);
		margin: 0;
		min-width: 0;
		white-space: nowrap;
		overflow: hidden;
		text-overflow: ellipsis;
	}
	/* INFO: the swap leads the row in a fixed slot, so the Shop and My
	   Collection titles (any length, any locale) never move or resize it. */
	.shell-topbar-swap-slot {
		display: flex;
		flex: none;
		width: 44px;
		height: 44px;
	}
	.shell-topbar-swap {
		display: flex;
		align-items: center;
		justify-content: center;
		width: 44px;
		height: 44px;
		padding: 0;
		background: transparent;
		border: 2px solid var(--border);
		color: var(--text-h);
		font-size: var(--swap-glyph-size);
		cursor: pointer;
	}
	.shell-topbar-swap:hover {
		border-color: var(--accent);
		color: var(--accent);
	}
	/* The pixel-corners clip hides any outline drawn outside the box, so the
	   focus ring sits inside the border. */
	.shell-topbar-swap:focus-visible {
		border-color: var(--accent);
		color: var(--accent);
		outline: 2px solid var(--accent);
		outline-offset: -6px;
	}
	.shell-topbar-exit {
		display: flex;
		align-items: center;
		min-height: 44px;
		padding: 0 var(--space-2);
		background: transparent;
		border: none;
		color: var(--danger);
		cursor: pointer;
	}
	.shell-topbar-exit:hover {
		filter: brightness(1.25);
	}
	.shell-topbar-content {
		flex: 1;
		min-width: 0;
		display: flex;
		justify-content: center;
	}
	.shell-topbar-right {
		display: flex;
		align-items: center;
		gap: var(--space-3);
	}
	/* Screen-promoted controls (e.g. the lobby's settings button) live here on
	   the bottom-nav/phone layout; the screen's own secondary header keeps them
	   from the rail breakpoint up. */
	.shell-topbar-actions {
		display: flex;
		align-items: center;
		gap: var(--space-2);
	}
	@media (min-width: 768px), (max-height: 599px) {
		.shell-topbar-actions {
			display: none;
		}
	}
	@media (max-width: 767px) and (min-height: 600px) {
		/* The phone row shares its width with the swap and identity buttons, so
		   the identity drops to its avatar and long titles ("My Collection")
		   step down a size instead of wrapping. */
		.shell-topbar {
			--swap-glyph-size: 28px;
		}
		.shell-topbar-title {
			font-size: clamp(0.875rem, 4vw - 0.125rem, 1.25rem);
		}
		.shell-topbar-username {
			display: none;
		}
		.shell-topbar-right {
			flex-shrink: 0;
		}
		.shell-topbar-title.hide-mobile-title {
			display: none;
		}
		/* The lobby renders its name down in the secondary header on mobile, so
		   the topbar's centre slot would be a duplicate. */
		.shell-topbar-content.hide-mobile-content {
			display: none;
		}
	}
	.shell-topbar-chip,
	.shell-topbar-identity {
		display: flex;
		align-items: center;
		gap: var(--space-2);
		min-height: 44px;
		padding: 0 var(--space-2);
		background: transparent;
		border: none;
		color: var(--text-h);
		font-family: var(--tiny);
		font-size: var(--text-small);
		cursor: pointer;
	}
</style>
