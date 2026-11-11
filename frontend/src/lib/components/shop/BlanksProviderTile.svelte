<!-- One way to earn Blanks in the Get Blanks sheet: icon, name, reward and
     today's count, with the current wait counted down. Without a provider it
     is the client-only "Coming soon" stub: name only, disabled, no handler. -->
<script lang="ts">
	import BlankIcon from "$components/common/BlankIcon.svelte";
	import { shopItemText } from "$components/shop/ItemCard.svelte";
	import type { BlanksProvider } from "$lib/shop/blanksProvider";
	import { blanksWaitEnd, formatCountdown, isCapReached } from "$lib/shop/blanksWait";
	import type { BlanksMessage } from "$stores/blanks.svelte";

	let {
		provider,
		nowSeconds,
		locale,
		running = false,
		message,
		onrun
	}: {
		/** The server's provider, or null for the "Coming soon" stub. */
		provider: BlanksProvider | null;
		/** The server's time now in Unix seconds. */
		nowSeconds: number;
		locale: string;
		running?: boolean;
		message?: BlanksMessage;
		onrun?: () => void;
	} = $props();

	const STUB_ID = "stub";

	const PROVIDER_ICONS: Readonly<Record<string, string>> = {
		ad: "pixelart-icons-font-video"
	};
	const DEFAULT_ICON = "pixelart-icons-font-gift";

	const FAILURE_KEYS: Readonly<Record<string, [string, string]>> = {
		cancelled: ["shop_blanks_error_no_ad", "No ad available right now."],
		unverified: ["shop_blanks_error_unverified", "The ad could not be verified."],
		provider_disabled: ["shop_blanks_error_disabled", "This offer is off right now."],
		unknown_provider: ["shop_blanks_error_unknown", "This offer is gone."],
		cooldown: ["shop_blanks_error_cooldown", "Not ready yet."],
		daily_cap: ["shop_blanks_error_cap", "Daily limit reached."],
		network: ["shop_blanks_error_network", "Connection failed. Try again."],
		guest: ["shop_blanks_error_guest", "Sign in to earn Blanks."]
	};

	const waitId = $props.id();
	const providerId = $derived(provider?.id ?? STUB_ID);
	const icon = $derived(PROVIDER_ICONS[provider?.id ?? "ad"] ?? DEFAULT_ICON);
	const label = $derived(
		shopItemText(
			`shop_blanks_provider_${provider?.id ?? "ad"}`,
			provider?.label ?? "Watch an ad",
			locale
		)
	);
	const currencyName = $derived(shopItemText("shop_currency_name", "Blank", locale));
	const rewardText = $derived(
		provider === null
			? ""
			: shopItemText("shop_blanks_reward", `Earn ${provider.reward}`, locale, {
					amount: provider.reward
				})
	);
	const todayText = $derived(
		provider === null
			? ""
			: shopItemText(
					"shop_blanks_today",
					`${provider.claimsToday}/${provider.dailyCap} today`,
					locale,
					{ count: provider.claimsToday, cap: provider.dailyCap }
				)
	);

	const secondsLeft = $derived(provider === null ? 0 : blanksWaitEnd(provider) - nowSeconds);
	const canRun = $derived(provider !== null && provider.available && !running);

	const waitText = $derived.by(() => {
		if (provider === null) return shopItemText("shop_blanks_coming_soon", "Coming soon", locale);
		if (running) return shopItemText("shop_blanks_running", "Please wait...", locale);
		if (provider.available) return "";
		const time = formatCountdown(secondsLeft);
		return isCapReached(provider)
			? shopItemText("shop_blanks_cap_reached", `Resets in ${time}`, locale, { time })
			: shopItemText("shop_blanks_ready_in", `Ready in ${time}`, locale, { time });
	});

	const statusText = $derived.by(() => {
		if (message === undefined) return "";
		if (message.kind === "granted") {
			return shopItemText("shop_blanks_granted", `+${message.reward}`, locale, {
				amount: message.reward
			});
		}
		const [key, fallback] = FAILURE_KEYS[message.reason] ?? FAILURE_KEYS.network!;
		return shopItemText(key, fallback, locale);
	});
</script>

{#snippet tileFace()}
	<span class="blanks-tile-icon pia {icon}" aria-hidden="true"></span>
	<span class="blanks-tile-label">{label}</span>
	{#if provider !== null}
		<span class="blanks-tile-reward font-pixel">
			{rewardText}
			<BlankIcon label={currencyName} />
		</span>
	{/if}
{/snippet}

<li class="blanks-tile pixel-bordered" data-blanks-provider={providerId}>
	{#if provider === null}
		<button type="button" class="blanks-tile-action" disabled aria-describedby={waitId}>
			{@render tileFace()}
		</button>
	{:else}
		<button
			type="button"
			class="blanks-tile-action"
			disabled={!canRun}
			aria-busy={running}
			aria-describedby={waitId}
			onclick={onrun}
		>
			{@render tileFace()}
		</button>
	{/if}
	{#if provider !== null}
		<p class="blanks-tile-today font-tiny">{todayText}</p>
	{/if}
	<p class="blanks-tile-wait font-tiny" id={waitId}>{waitText}</p>
	<p class="blanks-tile-status font-tiny" class:granted={message?.kind === "granted"} role="status">
		{statusText}
	</p>
</li>

<style>
	.blanks-tile {
		--pc-fill: var(--surface-deep);
		--pc-border: var(--border);
		display: flex;
		flex-direction: column;
		gap: var(--space-1);
		padding: var(--space-3);
		list-style: none;
	}

	.blanks-tile-action {
		display: grid;
		grid-template-columns: auto minmax(0, 1fr) auto;
		align-items: center;
		gap: var(--space-3);
		width: 100%;
		min-height: 48px;
		padding: var(--space-2) var(--space-3);
		border: 2px solid var(--accent);
		border-radius: 0;
		background: var(--surface);
		color: var(--text-h);
		text-align: left;
		cursor: pointer;
	}

	.blanks-tile-action:hover:not(:disabled) {
		background: color-mix(in srgb, var(--accent) 18%, var(--surface));
	}

	.blanks-tile-action:focus-visible {
		outline: 2px solid var(--text-h);
		outline-offset: 2px;
	}

	.blanks-tile-action:disabled {
		border-color: var(--border);
		color: var(--text);
		cursor: not-allowed;
	}

	.blanks-tile-icon {
		font-size: 1.5rem;
		color: var(--accent);
	}

	.blanks-tile-action:disabled .blanks-tile-icon {
		color: var(--text);
	}

	.blanks-tile-label {
		min-width: 0;
		overflow-wrap: anywhere;
		font-weight: 700;
	}

	.blanks-tile-reward {
		display: inline-flex;
		align-items: center;
		gap: var(--space-1);
		white-space: nowrap;
		color: var(--accent);
	}

	.blanks-tile-today,
	.blanks-tile-wait,
	.blanks-tile-status {
		margin: 0;
		letter-spacing: 0.06em;
		color: var(--text);
	}

	.blanks-tile-wait:empty {
		display: none;
	}

	.blanks-tile-wait {
		color: var(--gold);
	}

	.blanks-tile-status {
		color: var(--danger);
	}

	.blanks-tile-status.granted {
		color: var(--success);
	}
</style>
