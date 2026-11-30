<script lang="ts">
	/**
	 * @file PlayerProfileCard.svelte
	 * @brief Pure card for one player: public identity, online state and the
	 * single friend control for the current friendship state. Shows only what
	 * the friends feature already exposes: no email, ids or economy data.
	 */
	import { storeI18n } from "$stores/i18n.svelte";
	import * as m from "$lib/paraglide/messages.js";
	import LoadingSpinner from "$components/common/LoadingSpinner.svelte";
	import type { FriendRelation } from "$components/profile/profileModel";

	type CardStatus = "loading" | "ready" | "error";

	type PlayerProfileCardProps = {
		username: string | null;
		relation: FriendRelation;
		status: CardStatus;
		/** Online flag when the player is a friend; null when not known. */
		online: boolean | null;
		/** False for guests and unverified accounts, which cannot use friends. */
		canBeFriend?: boolean;
		onAdd?: (username: string) => void;
		onAccept?: (username: string) => void;
		onRemove?: (username: string) => void;
		onOpenOwn?: () => void;
		onRetry?: () => void;
	};

	let {
		username,
		relation,
		status,
		online,
		canBeFriend = true,
		onAdd,
		onAccept,
		onRemove,
		onOpenOwn,
		onRetry
	}: PlayerProfileCardProps = $props();

	const options = $derived({ locale: storeI18n.locale });
	const controlClass =
		"pixel-bordered px-3 py-2 font-pixel text-xs uppercase text-text-on-fill [--pc-border:var(--accent)] [--pc-fill:var(--accent)] disabled:opacity-60";
</script>

<div class="flex min-w-64 flex-col items-center gap-3 p-4 text-center">
	{#if !username}
		<p role="alert" class="font-tiny text-sm text-text/70">
			{m.player_profile_unknown({}, options)}
		</p>
	{:else if status === "loading"}
		<div role="status" class="flex flex-col items-center gap-2">
			<LoadingSpinner />
			<span class="font-tiny text-sm text-text/70">{m.player_profile_loading({}, options)}</span>
		</div>
	{:else if status === "error"}
		<p role="alert" class="font-tiny text-sm text-danger">{m.player_profile_error({}, options)}</p>
		<button type="button" class={controlClass} onclick={() => onRetry?.()}>
			{m.profile_retry({}, options)}
		</button>
	{:else}
		<h2 id="player-profile-title" class="font-pixel text-base text-text-h">{username}</h2>
		{#if online !== null}
			<p class="flex items-center gap-2 font-tiny text-sm text-text/70">
				<span class="h-2 w-2 shrink-0 {online ? 'bg-green-500' : 'bg-zinc-500'}" aria-hidden="true"
				></span>
				{online
					? m.chat_friends_status_online({}, options)
					: m.chat_friends_status_offline({}, options)}
			</p>
		{/if}

		{#if relation === "self"}
			<p class="font-tiny text-sm text-text/70">{m.player_profile_you({}, options)}</p>
			<button type="button" class={controlClass} onclick={() => onOpenOwn?.()}>
				{m.player_profile_my_profile({}, options)}
			</button>
		{:else if !canBeFriend}
			<p class="font-tiny text-sm text-text/70">{m.player_profile_members_only({}, options)}</p>
		{:else if relation === "none"}
			<button type="button" class={controlClass} onclick={() => onAdd?.(username)}>
				{m.player_profile_add_friend({}, options)}
			</button>
		{:else if relation === "outgoing"}
			<button type="button" class={controlClass} disabled>
				{m.player_profile_requested({}, options)}
			</button>
		{:else if relation === "incoming"}
			<button type="button" class={controlClass} onclick={() => onAccept?.(username)}>
				{m.player_profile_accept({}, options)}
			</button>
		{:else}
			<button
				type="button"
				class="{controlClass} [--pc-border:var(--danger)] [--pc-fill:var(--danger)]"
				onclick={() => onRemove?.(username)}
			>
				{m.player_profile_remove_friend({}, options)}
			</button>
		{/if}
	{/if}
</div>
