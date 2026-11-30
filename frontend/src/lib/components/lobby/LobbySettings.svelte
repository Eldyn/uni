<script lang="ts">
	import Toggle from "./settings/Toggle.svelte";
	import Slider from "./settings/Slider.svelte";
	import DeckSettingsForm from "./settings/DeckSettingsForm.svelte";
	import Divisor from "$components/common/Divisor.svelte";
	import EnumSelector from "./settings/EnumSelector.svelte";
	import RulesGrid from "./settings/RulesGrid.svelte";
	import type { RuleDef } from "./settings/RulesGrid.svelte";
	import LobbyDeckPanel from "$components/decks/LobbyDeckPanel.svelte";
	import { onMount } from "svelte";
	import { BotTakeoverMode, type LobbySettings, storeLobby } from "$stores/lobby.svelte";
	import { storeDeckCatalog } from "$stores/deckCatalog.svelte";
	import { storeCatalog, type RuleDefinition } from "$stores/catalog.svelte";
	import { storeAuth } from "$stores/auth.svelte";
	import { storeI18n } from "$stores/i18n.svelte";
	import { getGlossaryEntry } from "$lib/glossary/glossary";
	import { ruleLabel, ruleNotOwnedHint } from "$lib/data/lobbyCatalogs";
	import * as m from "$lib/paraglide/messages.js";
	import { ErrorCode } from "$lib/generated/schemas";
	import { SettingCommitFeedback } from "$lib/lobby/settingCommit.svelte";
	import {
		TURN_TIME_MIN_MS,
		TURN_TIME_MAX_MS,
		BOT_COUNT_MIN,
		BOT_COUNT_MAX,
		MAX_LOBBY_MEMBERS,
		RACE_PERCENT_MIN,
		RACE_PERCENT_MAX,
		RACE_PERCENT_STEP,
		RACE_PERCENT_DEFAULT
	} from "$lib/generated/schemas";

	/** Backend floor from LobbySettings::Sanitize(), not contract-generated. */
	const MIN_MAX_PLAYERS = 2;

	/**
	 * The subset of lobby settings keys this panel can modify.
	 * Kept explicit so updateSettings retains type safety.
	 */
	type SettingsKey = keyof LobbySettings;

	let isHost = $derived(storeAuth.username === storeLobby.current?.host);

	/** A started match freezes every setting until the lobby returns. */
	let locked = $derived(storeLobby.current?.status === "in-game");

	/** Every setting control shares one disabled state. */
	let controlsDisabled = $derived(!isHost || locked);

	// INFO: Each entry maps directly to a storeLobby.updateSettings key.
	let settings = $derived({
		is_public: storeLobby.current?.settings.is_public ?? false,
		ranked: storeLobby.current?.settings.ranked ?? true,
		creative: storeLobby.current?.settings.creative ?? false,
		scene: storeLobby.current?.settings.scene ?? "",
		turn_time_limit_ms: storeLobby.current?.settings.turn_time_limit_ms ?? 15_000,

		allow_bot_replacement: storeLobby.current?.settings.allow_bot_replacement ?? false,
		allow_bot_takeover: storeLobby.current?.settings.allow_bot_takeover ?? false,

		max_players: storeLobby.current?.settings.max_players ?? 4,

		quit_deletes_match: storeLobby.current?.settings.quit_deletes_match ?? false,

		bot_mode: storeLobby.current?.settings.bot_mode ?? BotTakeoverMode.WaitUntilTurnEnd,

		bot_count: storeLobby.current?.settings.bot_count ?? 0,

		mode: storeLobby.current?.settings.mode ?? "standard",
		race_percent: storeLobby.current?.settings.race_percent ?? RACE_PERCENT_DEFAULT
	} as LobbySettings);

	onMount(() => {
		storeCatalog.ensureLoaded();
		storeDeckCatalog.fetchDecks();
	});

	/** The rule the server last rejected as unowned, or null after a clean commit. */
	let deniedRuleId = $state<string | null>(null);

	/** Changes after a failed commit so every checkbox resyncs with the store. */
	let rulesRevision = $state(0);

	let rules = $derived<RuleDef[]>(
		storeCatalog.rules.map((rule: RuleDefinition) => {
			const glossary = getGlossaryEntry(`uni:${rule.id}`, storeI18n.locale);
			const enabled = storeLobby.current?.settings.active_mods.includes(rule.id) ?? false;
			// INFO: an enabled rule is never locked, so a stale state can be unset.
			const unowned = rule.owned === false && rule.item != null && !enabled;
			const denied = rule.id === deniedRuleId;
			return {
				id: rule.id,
				label: glossary?.title ?? ruleLabel(rule, storeI18n.locale as any),
				description: glossary?.description ?? rule.description,
				enabled,
				locked: unowned,
				hint: unowned || denied ? ruleNotOwnedHint(rule.item) : undefined
			};
		})
	);

	/** A lobby always needs at least one human seat, so bots can fill the rest. */
	let humanCount = $derived(storeLobby.current?.members?.filter((m) => !m.is_bot).length ?? 1);
	let botCountMax = $derived(
		Math.min(BOT_COUNT_MAX, settings.max_players - Math.max(1, humanCount))
	);

	/** The server resolves the race target from the seats filled at start. */
	let seatCount = $derived(storeLobby.current?.members?.length || settings.max_players);

	/** A seat count can never evict a seated member, nor pass the ceiling. */
	let seatFloor = $derived(Math.max(MIN_MAX_PLAYERS, seatCount));

	/** Mirrors LobbySettings::RaceTarget. */
	let raceTarget = $derived(
		Math.min(
			Math.max(Math.ceil(((settings.race_percent ?? RACE_PERCENT_DEFAULT) * seatCount) / 100), 1),
			Math.max(1, seatCount - 1)
		)
	);

	function commit(key: SettingsKey, value: boolean | number | string) {
		if (!isHost) return;
		storeLobby.updateSettings({ [key]: value });
	}

	const feedback = new SettingCommitFeedback();

	/**
	 * Commits a numeric control and reconciles it with the server's answer: a
	 * refusal or a clamp returns the control to the server value with a message.
	 */
	function commitNumber(
		key: "turn_time_limit_ms" | "max_players" | "bot_count" | "race_percent",
		value: number,
		show: (value: number) => string = String
	) {
		if (!isHost) return;
		void feedback.commit(
			key,
			value,
			() => storeLobby.updateSettings({ [key]: value }),
			() => storeLobby.current?.settings[key] ?? undefined,
			show
		);
	}

	function handleRuleChange(id: string, enabled: boolean) {
		if (!isHost) return;
		const current = storeLobby.current?.settings.active_mods ?? [];
		const activeRuleIds = enabled ? [...current, id] : current.filter((m) => m !== id);
		void commitRules(id, activeRuleIds);
	}

	/**
	 * Commits the full active-mod list. A `rule_not_owned` rejection shows the
	 * shop hint on the rejected rule and resyncs the checkbox with the store;
	 * the local toggle is never treated as accepted.
	 */
	async function commitRules(id: string, activeRuleIds: string[]) {
		const result = await storeLobby.updateSettings({ active_mods: activeRuleIds });
		if (result?.code === ErrorCode.RuleNotOwned) {
			deniedRuleId = result.detail ?? id;
			rulesRevision += 1;
			return;
		}
		if (!result?.ok) {
			rulesRevision += 1;
			return;
		}
		if (deniedRuleId === id) deniedRuleId = null;
	}
</script>

{#snippet notice(key: string)}
	{#if feedback.noticeOf(key)}
		<p class="setting-notice" role="alert">{feedback.noticeOf(key)}</p>
	{/if}
{/snippet}

<div
	class="lobby-settings-panel"
	role="region"
	aria-label={m.lobby_settings_heading({}, { locale: storeI18n.locale })}
>
	<h3 class="settings-title">
		<i class="pia pixelart-icons-font-gear text-accent"></i>
		{m.lobby_settings_heading({}, { locale: storeI18n.locale })}
	</h3>

	{#if locked}
		<p class="settings-note" role="status">
			{m.lobby_settings_locked_note({}, { locale: storeI18n.locale })}
		</p>
	{:else if !isHost}
		<p class="settings-note font-tiny">
			{m.lobby_settings_host_note({}, { locale: storeI18n.locale })}
		</p>
	{/if}

	<!-- General Section -->
	<section class="settings-section">
		<Divisor text={m.lobby_settings_section_general({}, { locale: storeI18n.locale })} />
		<div class="section-content">
			<Toggle
				label={m.lobby_settings_public_lobby({}, { locale: storeI18n.locale })}
				checked={settings.is_public}
				disabled={controlsDisabled}
				oncommit={(v) => commit("is_public", v)}
			/>
			<Toggle
				label={m.lobby_settings_ranked({}, { locale: storeI18n.locale })}
				description={m.lobby_settings_ranked_desc({}, { locale: storeI18n.locale })}
				checked={settings.ranked}
				disabled={controlsDisabled}
				oncommit={(v) => commit("ranked", v)}
			/>
			<Toggle
				label={m.lobby_settings_quit_stops_match({}, { locale: storeI18n.locale })}
				description={m.lobby_settings_quit_stops_match_desc({}, { locale: storeI18n.locale })}
				checked={settings.quit_deletes_match}
				disabled={controlsDisabled}
				oncommit={(v) => commit("quit_deletes_match", v)}
			/>
			{#if settings.creative}
				<label class="scene-row">
					<span>Scene file (dev only)</span>
					<input
						type="text"
						value={settings.scene ?? ""}
						disabled={controlsDisabled}
						placeholder="sample_opening"
						onchange={(e) => commit("scene", e.currentTarget.value)}
					/>
				</label>
			{/if}
		</div>
	</section>

	<!-- Deck Section -->
	<section class="settings-section">
		<Divisor text={m.lobby_settings_section_deck({}, { locale: storeI18n.locale })} />
		<div class="section-content">
			<LobbyDeckPanel />
			<DeckSettingsForm disabled={controlsDisabled} />
		</div>
	</section>

	<!-- Game Rules Section -->
	<section class="settings-section">
		<Divisor text={m.lobby_settings_section_rules({}, { locale: storeI18n.locale })} />
		<div class="section-content">
			<EnumSelector
				label={m.lobby_settings_game_mode({}, { locale: storeI18n.locale })}
				description={m.lobby_settings_game_mode_desc({}, { locale: storeI18n.locale })}
				value={settings.creative ? "creative" : (settings.mode ?? "standard")}
				disabled={controlsDisabled}
				options={[
					{
						value: "standard",
						label: m.lobby_mode_standard({}, { locale: storeI18n.locale }),
						description: m.lobby_mode_standard_desc({}, { locale: storeI18n.locale })
					},
					{
						value: "race",
						label: m.lobby_mode_race({}, { locale: storeI18n.locale }),
						description: m.lobby_mode_race_desc({}, { locale: storeI18n.locale })
					},
					{
						value: "creative",
						label: m.lobby_mode_creative({}, { locale: storeI18n.locale }),
						description: m.lobby_mode_creative_desc({}, { locale: storeI18n.locale })
					}
				]}
				oncommit={(v) => {
					if (!isHost) return;
					if (v === "creative") {
						storeLobby.updateSettings({ mode: "standard", creative: true });
					} else {
						storeLobby.updateSettings({ mode: v, creative: false });
					}
				}}
			/>
			{#if settings.mode === "race"}
				<Slider
					id="race-percent"
					label={m.lobby_settings_race_percent({}, { locale: storeI18n.locale })}
					description={m.lobby_settings_race_percent_desc({}, { locale: storeI18n.locale })}
					value={settings.race_percent ?? RACE_PERCENT_DEFAULT}
					min={RACE_PERCENT_MIN}
					max={RACE_PERCENT_MAX}
					step={RACE_PERCENT_STEP}
					disabled={controlsDisabled}
					format={(v) => `${v}%`}
					revision={feedback.revisionOf("race_percent")}
					oncommit={(v) => commitNumber("race_percent", v, (n) => `${n}%`)}
				/>
				{@render notice("race_percent")}
				<p class="race-target-hint">
					{m.lobby_settings_race_target_hint(
						{
							percent: settings.race_percent ?? RACE_PERCENT_DEFAULT,
							count: raceTarget,
							total: seatCount
						},
						{ locale: storeI18n.locale }
					)}
				</p>
			{/if}
			<Slider
				id="turn-timer"
				label={m.lobby_settings_turn_timer({}, { locale: storeI18n.locale })}
				value={settings.turn_time_limit_ms / 1000}
				min={TURN_TIME_MIN_MS / 1000}
				max={TURN_TIME_MAX_MS / 1000}
				disabled={controlsDisabled}
				format={(v) => m.lobby_settings_seconds_format({ count: v }, { locale: storeI18n.locale })}
				revision={feedback.revisionOf("turn_time_limit_ms")}
				oncommit={(v) =>
					commitNumber("turn_time_limit_ms", v * 1000, (ms) =>
						m.lobby_settings_seconds_format({ count: ms / 1000 }, { locale: storeI18n.locale })
					)}
			/>
			{@render notice("turn_time_limit_ms")}
			<Slider
				id="max-players"
				label={m.lobby_settings_max_players({}, { locale: storeI18n.locale })}
				value={settings.max_players}
				min={seatFloor}
				max={MAX_LOBBY_MEMBERS}
				disabled={controlsDisabled}
				format={(v) => m.lobby_settings_players_format({ count: v }, { locale: storeI18n.locale })}
				revision={feedback.revisionOf("max_players")}
				oncommit={(v) =>
					commitNumber("max_players", v, (n) =>
						m.lobby_settings_players_format({ count: n }, { locale: storeI18n.locale })
					)}
			/>
			{@render notice("max_players")}
		</div>
	</section>

	<!-- Bots Section -->
	<section class="settings-section">
		<Divisor text={m.lobby_settings_section_bots({}, { locale: storeI18n.locale })} />
		<div class="section-content">
			<Slider
				id="bot-count"
				label={m.lobby_settings_bot_count({}, { locale: storeI18n.locale })}
				value={settings.bot_count}
				min={BOT_COUNT_MIN}
				max={botCountMax}
				disabled={controlsDisabled}
				revision={feedback.revisionOf("bot_count")}
				oncommit={(v) => commitNumber("bot_count", v)}
			/>
			{@render notice("bot_count")}
			<EnumSelector
				extraClass="bot-mode"
				label={m.lobby_settings_bot_mode({}, { locale: storeI18n.locale })}
				description={m.lobby_settings_bot_mode_desc({}, { locale: storeI18n.locale })}
				value={settings.bot_mode}
				disabled={controlsDisabled}
				options={[
					{
						value: 0,
						label: m.lobby_settings_bot_mode_instant({}, { locale: storeI18n.locale }),
						description: m.lobby_settings_bot_mode_instant_desc({}, { locale: storeI18n.locale })
					},
					{
						value: 1,
						label: m.lobby_settings_bot_mode_wait({}, { locale: storeI18n.locale }),
						description: m.lobby_settings_bot_mode_wait_desc({}, { locale: storeI18n.locale })
					}
				]}
				oncommit={(v) => commit("bot_mode", v)}
			/>
			<Toggle
				label={m.lobby_settings_players_replace_bots({}, { locale: storeI18n.locale })}
				description={m.lobby_settings_players_replace_bots_desc({}, { locale: storeI18n.locale })}
				checked={settings.allow_bot_takeover}
				disabled={controlsDisabled}
				oncommit={(v) => commit("allow_bot_takeover", v)}
			/>
			<Toggle
				label={m.lobby_settings_bot_takes_over_seat({}, { locale: storeI18n.locale })}
				description={m.lobby_settings_bot_takes_over_seat_desc({}, { locale: storeI18n.locale })}
				checked={settings.allow_bot_replacement}
				disabled={controlsDisabled}
				oncommit={(v) => commit("allow_bot_replacement", v)}
			/>
		</div>
	</section>

	<!-- Custom Rules Section -->
	<section class="settings-section">
		<Divisor text={m.lobby_settings_section_custom({}, { locale: storeI18n.locale })} />
		<div class="section-content">
			<RulesGrid
				{rules}
				heading={false}
				disabled={controlsDisabled}
				revision={rulesRevision}
				onrulechange={handleRuleChange}
			/>
		</div>
	</section>
</div>

<style>
	.race-target-hint {
		margin: 0;
		font-family: var(--tiny);
		font-size: 13px;
		color: var(--text);
	}

	.setting-notice {
		margin: 0;
		font-family: var(--tiny);
		font-size: 13px;
		color: var(--accent);
	}

	.scene-row {
		display: flex;
		flex-direction: column;
		gap: 4px;
		font-size: 13px;
	}

	.lobby-settings-panel {
		display: flex;
		flex-direction: column;
		gap: 24px;
		width: 100%;
		box-sizing: border-box;
	}

	.settings-title {
		margin: 0 0 4px 0;
		font-size: 1.1rem;
		font-weight: 600;
		color: var(--text-h);
	}

	.settings-note {
		margin: 0;
		font-size: 13px;
		color: var(--text);
	}

	.settings-section {
		display: flex;
		flex-direction: column;
		gap: 12px;
	}

	.section-content {
		display: flex;
		flex-direction: column;
		gap: 12px;
	}
</style>
