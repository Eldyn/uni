/**
 * @file lobby.svelte.ts
 * @brief Reactive global store for managing lobbies and saved matches.
 * Handles creation, joining, settings updates and the public list.
 */

import { z } from "zod";
import type { SessionStore } from "$stores/sessionStore";
import { failureText } from "./errors";
import { ErrorCode, LOBBY_NAME_MAX } from "$lib/generated/schemas";
import { storeAudio } from "./audio.svelte";
import { storeAnalytics } from "./analytics.svelte";
import { storeAuth } from "./auth.svelte";
import { storeGame } from "./game.svelte";
import { storeNavigation } from "./navigation.svelte";
import { storeToast } from "./toast.svelte";
import { ClientAction, ServerAction, ws } from "./ws.svelte";
import { storeI18n } from "./i18n.svelte";
import { parseLoadout } from "$lib/avatar/loadoutSchema";
import type { Loadout } from "$lib/avatar/types";
import type { DeckInlinePayload } from "$lib/decks/deckEditor";
import * as m from "$lib/paraglide/messages.js";

/**
 * @enum BotTakeoverMode
 * @brief Behaviour mode when a bot replaces or is replaced by a player.
 */
export enum BotTakeoverMode {
	/** The bot plays its move instantly as soon as its turn arrives. */
	PlayInstantly,
	/** The bot waits up to 5 seconds for its turn, or until the end of the turn for other AFK players. */
	WaitUntilTurnEnd
}

export interface LobbySettings {
	/** If true, the lobby will appear in the public list of matches. */
	is_public: boolean;
	/** When false, match is excluded from leaderboard stats. */
	ranked: boolean;
	/** Array of special rules (Mods) enabled for this match. */
	active_mods: string[];
	/** Time limit in milliseconds allowed to complete a turn (e.g. 15000). */
	turn_time_limit_ms: number;

	/** If true, a player's voluntary quit will permanently delete the save. */
	quit_deletes_match: boolean;

	/** Maximum humans+bots this lobby accepts. */
	max_players: number;
	/** Number of bots to add automatically when the match starts. */
	bot_count: number;
	/** Bot behaviour (e.g. play immediately or wait for the timer). */
	bot_mode: BotTakeoverMode;
	/** If true, new human players can join an ongoing match by replacing a bot. */
	allow_bot_takeover: boolean;
	/** If true, a human player who quits is replaced by a bot instead of ending the game. */
	allow_bot_replacement: boolean;

	/** Game mode: standard or race. */
	mode?: "standard" | "race";
	/** Creative mode. Forces unranked, no stats. */
	creative?: boolean;
	/** Dev-only Creative scene file applied at match start. */
	scene?: string;
	/** Share of the seats that must finish to end a race, in percent. */
	race_percent?: number;
	/** The saved deck this configuration came from, or null for a custom one. */
	saved_deck_uid?: number | null;

	/**
	 * Selected deck snapshot from the server, or absent/empty for
	 * freestyle. Mirrors the `decks/*.json` shape; only the fields the client
	 * reads are typed, the rest stays opaque until a consumer needs it.
	 */
	deck?: {
		/** Deck id (`namespace:id` when namespaced, bare id otherwise). */
		id?: string;
		/** Human-readable deck name. */
		name?: string;
		/** Id of the mod that owns the deck. */
		namespace?: string;
		/** Ids of the mods this deck depends on and activates. */
		mods?: string[];
		/** Card multiset the deck defines, already resolved by the server. */
		cards?: Record<string, number>;
		/** Deck-level settings bag applied on selection, keyed `<mod>:<setting>`. */
		settings?: Record<string, number>;
		/** Deal declaration; `hand_size` may reference a `settings` bag key. */
		deal?: { hand_size?: string | number };
	};
}

/**
 * @interface SettingsUpdateResult
 * @brief Outcome of a settings commit, so callers can react to specific codes.
 */
export interface SettingsUpdateResult {
	/** True when the server accepted the update. */
	ok: boolean;
	/** Wire ErrorCode when the server rejected the update. */
	code?: string;
	/** Server detail for the rejection, usually the rejected mod id. */
	detail?: string;
}

/**
 * @interface LobbyMember
 * @brief Represents a single connected player inside a lobby.
 */
export interface LobbyMember {
	/** The display name of the player. */
	username: string;
	/** Indicates whether the player is currently connected via WebSocket or is reconnecting. */
	is_connected: boolean;
	/** True if this player is the owner/host of the lobby and can start the match. */
	is_host: boolean;
	/** True if this "member" is actually a bot account managed by the server. */
	is_bot: boolean;
	/** True if this player has indicated they are ready to start the match. */
	is_ready: boolean;
	/** True if this member is currently spectating rather than an active player. */
	is_spectator?: boolean;
	/** The member's equipped loadout, or null when it is unknown (bots carry none). */
	loadout?: Loadout | null;
}

/**
 * @interface Lobby
 * @brief Represents a complete game lobby with all its state data.
 */
export interface Lobby {
	/** The unique 6-character alphanumeric code used to join. */
	invite_code: string;
	/** The username of the creator (Host) of the lobby. */
	host: string;
	/** The custom name of the lobby shown in the public list. */
	name: string;
	/** Detailed list of the players currently in the lobby. */
	members: LobbyMember[];
	/** The settings configured for this game room. */
	settings: LobbySettings;
}

/**
 * @interface ListedLobby
 * @brief Minimized data sent by the server to render the list of public lobbies.
 * Saves bandwidth by not sending the full member list and the detailed rules.
 */
export interface ListedLobby {
	/** The custom name of the lobby. */
	name: string;
	/** Total number of human players currently connected. */
	member_count: number;
	/** Total number of bots present in this lobby. */
	bot_count: number;
	/** Maximum humans+bots this lobby accepts. */
	max_players: number;
	/** The invite code allowing the client to join with one click. */
	invite_code: string;
	/** Derived lobby status: "open" | "in-game" | "full". */
	status: "open" | "in-game" | "full";
	/** Special rules (mods) currently active in this lobby. */
	active_mods: string[];
	/** If true, a human player can join an in-progress match by replacing a bot. */
	allow_bot_takeover: boolean;
}

// INFO: Incoming lobby payloads are validated at the WS boundary, outgoing //
// frames already go through the generated Zod schemas, incoming ones don't. //
// Loose objects: unknown extra fields pass through untouched.               //

const LobbyMemberSchema = z.looseObject({
	username: z.string(),
	is_connected: z.boolean(),
	is_host: z.boolean(),
	is_bot: z.boolean(),
	is_ready: z.boolean(),
	loadout: z.unknown().optional()
});

const LobbySchema = z.looseObject({
	invite_code: z.string(),
	host: z.string(),
	name: z.string(),
	members: z.array(LobbyMemberSchema).default([]),
	settings: z.looseObject({
		active_mods: z.array(z.string()).default([]),
		allow_bot_takeover: z.boolean().default(false),
		max_players: z.number().default(4)
	})
});

const ListedLobbySchema = z.looseObject({
	name: z.string(),
	member_count: z.number().default(0),
	bot_count: z.number().default(0),
	max_players: z.number().default(4),
	invite_code: z.string(),
	status: z.enum(["open", "in-game", "full"]).default("open"),
	active_mods: z.array(z.string()).default([]),
	allow_bot_takeover: z.boolean().default(false)
});

/** Parses a raw lobby payload; returns null (and logs) when malformed. */
function parseLobby(raw: unknown): Lobby | null {
	const parsed = LobbySchema.safeParse(raw);
	if (!parsed.success) {
		console.error("[lobby] Malformed lobby payload:", parsed.error.issues);
		return null;
	}
	const lobby = parsed.data as unknown as Lobby;
	// INFO: members' loadouts are parsed separately so one malformed loadout
	// resolves to null instead of rejecting the whole lobby payload.
	return {
		...lobby,
		members: lobby.members.map((member) => ({
			...member,
			loadout: parseLoadout(member.loadout)
		}))
	};
}

/**
 * @class StoreLobby
 * @brief Singleton store that manages all lobby-related state and the associated WebSocket interactions.
 */
class StoreLobby implements SessionStore {
	/** The lobby the user is currently in. Null if not in a lobby. */
	current = $state<Lobby | null>(null);

	/** The list of public lobbies available to join. */
	available = $state<ListedLobby[]>([]);

	/** True while fetching the list of public lobbies from the server. */
	isLoadingList = $state(false);

	/**
	 * True when the most recent fetchList() failed (server rejection, malformed
	 * payload, or network/WS error), distinct from a successful fetch that
	 * legitimately found zero lobbies, so the UI can tell "nothing to join"
	 * apart from "couldn't check."
	 */
	listError = $state(false);

	/** True while a lobby creation or join request is in progress. */
	isLoadingJoin = $state(false);

	/** True while a start-match request is in flight. */
	isLoadingStart = $state(false);

	#listenersRegistered = false;

	/** Consecutive matches started in this lobby; 0 before the first. Feeds `rematch`. */
	#matchesStarted = 0;

	/** Random per-match join key shared by match_start/match_end/match_saved. */
	#matchKey: string | null = null;

	/** Timestamp (ms) the local player entered this lobby, for dwell analytics. */
	#enteredLobbyAt: number | null = null;

	// Shared match-redirect guard: LobbyJoined and #tryRejoin both wait for a
	// MatchStateUpdated frame right after (re)join; only one listener may be
	// armed at a time so goto("game") fires at most once.
	#matchRedirectUnsub: (() => void) | null = null;
	#matchRedirectTimer: ReturnType<typeof setTimeout> | null = null;

	// Ready-on-screen sync: a member is only kept ready while the lobby screen
	// is showing. Serialized through a single pending-desired slot so a fast
	// leave→return settles on the latest value instead of racing toggles.
	#readySyncRunning = false;
	#readySyncDesired: boolean | null = null;

	/**
	 * @brief Derived property to quickly check whether the user is in a lobby.
	 * @returns True if the user is in a lobby, false otherwise.
	 */
	get isInLobby(): boolean {
		return this.current !== null;
	}

	/**
	 * @brief Random per-match analytics join key, or null outside a match.
	 * Non-identifying and regenerated every match, so match_start/match_end/
	 * match_saved/match_abandoned can be joined per-match in BigQuery without
	 * any persistent user identity.
	 */
	get matchKey(): string | null {
		return this.#matchKey;
	}

	/**
	 * @brief Initializes the store and binds the basic connection events.
	 */
	constructor() {
		this.#registerListeners();
		ws.onOpen(async () => {
			await this.#tryRejoin();
		});
	}

	/**
	 * @brief Promotes a user to the host role of the lobby.
	 * @param username The name of the player to promote.
	 */
	async promote(username: string): Promise<void> {
		await ws.connect();
		const response = await ws.emitAndWait(ClientAction.LobbyPromote, { username });

		if (!response.ok) {
			storeToast.error(response.message);
			return;
		}

		// PLACEHOLDER-SFX: sfx.lobby.promote, confirmation chime when a member
		// is promoted to host.
		storeAudio.playSfx("sfx.lobby.promote");
		storeToast.success(m.lobby_toast_promoted({ username }, { locale: storeI18n.locale }));
	}

	/**
	 * @brief Kicks a player from the lobby.
	 * @param username The name of the player to kick.
	 */
	async kick(username: string): Promise<void> {
		await ws.connect();
		const response = await ws.emitAndWait(ClientAction.LobbyKick, { username });

		if (!response.ok) {
			storeToast.error(response.message);
			return;
		}

		// PLACEHOLDER-SFX: sfx.lobby.kick, punchy "removed" sting when a member
		// is kicked from the lobby.
		storeAudio.playSfx("sfx.lobby.kick");
		// Bots are now removed by a targeted kick like anyone else, but the
		// server owns their names and re-derives bot_count, so a "kicked <name>"
		// toast would just be noise.
		const target = this.current?.members.find((member) => member.username === username);
		if (!target?.is_bot) {
			storeToast.success(m.lobby_toast_kicked({ username }, { locale: storeI18n.locale }));
		}
	}

	/**
	 * @brief Requests the server to start the match for the current lobby.
	 * Shows an error toast if the server rejects the request.
	 */
	async startMatch(): Promise<void> {
		if (this.isLoadingStart) return;
		this.isLoadingStart = true;
		try {
			await ws.connect();
			const response = await ws.emitAndWait(ClientAction.LobbyStartMatch);
			if (!response.ok) {
				storeToast.error(response.message);
			} else {
				// PLACEHOLDER-SFX: sfx.lobby.start, kickoff sting when the host
				// successfully starts the match.
				storeAudio.playSfx("sfx.lobby.start");
				this.#trackMatchStart();
			}
		} finally {
			this.isLoadingStart = false;
		}
	}

	/**
	 * @brief Flips the local player's own ready state.
	 * The server is authoritative: this doesn't optimistically flip local
	 * state, the broadcast that follows (handled by the existing lobby_updated
	 * listener) is what actually updates `current`.
	 */
	async toggleReady(): Promise<void> {
		await ws.emitAndWait(ClientAction.LobbyToggleReady, undefined, 5000);
	}

	/**
	 * @brief Idempotently drives the local player's ready flag toward the
	 * state the screen implies: ready only while the lobby screen is showing.
	 *
	 * The server owns `is_ready`, so this compares against the last broadcast
	 * and emits a toggle only when it disagrees. Calls are serialized through
	 * a shared pending-desired slot: while one toggle is in flight, further
	 * requests just overwrite the target, and the loop converges on the latest
	 * value once each round-trip (broadcast-before-ack) lands.
	 * @param wantsReady Whether the local player should currently be ready.
	 */
	async setReadyToScreen(wantsReady: boolean): Promise<void> {
		this.#readySyncDesired = wantsReady;
		if (this.#readySyncRunning) return;
		this.#readySyncRunning = true;
		try {
			while (this.#readySyncDesired !== null) {
				const target = this.#readySyncDesired;
				this.#readySyncDesired = null;

				const self = this.current?.members.find((member) => member.username === storeAuth.username);
				if (!self || self.is_bot) continue;
				if (self.is_ready === target) continue;

				try {
					await this.toggleReady();
				} catch {
					// Socket dropped mid-flight; let the next screen change or
					// the reconnect broadcast re-sync instead of spinning.
					this.#readySyncDesired = null;
					break;
				}
			}
		} finally {
			this.#readySyncRunning = false;
		}
	}

	/**
	 * @brief Whether the host can currently press Start, and why not if not.
	 * Mirrors the server's own HandleStartGame checks so the button can
	 * explain itself instead of just being disabled.
	 */
	get startEligibility(): { canStart: boolean; reason: string | null } {
		if (!this.current) return { canStart: false, reason: null };

		if (this.current.members.length < 2) {
			return {
				canStart: false,
				reason: m.lobby_start_waiting_min_players({}, { locale: storeI18n.locale })
			};
		}

		const notReady = this.current.members.filter((m) => !m.is_bot && !m.is_ready);
		if (notReady.length > 0) {
			const count = notReady.length;
			const reason =
				count === 1
					? m.lobby_start_waiting_on_players_one({ count }, { locale: storeI18n.locale })
					: m.lobby_start_waiting_on_players_other({ count }, { locale: storeI18n.locale });
			return {
				canStart: false,
				reason
			};
		}

		return { canStart: true, reason: null };
	}

	/**
	 * @brief Reports a started match to analytics (host-only, funnel tracking only).
	 * Only the host can call `startMatch()`, so this fires exactly once per game.
	 * Kept intentionally minimal (no ruleset detail) since a started match doesn't
	 * guarantee completion; the full ruleset is reported instead by `match_settings`
	 * at match end, alongside `match_end`/`match_saved`. See analytics.svelte.ts for
	 * the data-use policy: gameplay research only, no personal data.
	 */
	#trackMatchStart(): void {
		const s = this.current?.settings;
		const active_mods = s?.active_mods ?? [];
		const humanCount = this.current?.members.filter((m) => !m.is_bot).length;
		this.#matchesStarted += 1;
		this.#matchKey = makeMatchKey();
		storeAnalytics.track("match_start", {
			match_key: this.#matchKey,
			player_count: humanCount,
			mod_count: active_mods.length,
			is_public: s?.is_public
		});
		// A second or later start in the same lobby is a "play again" signal.
		// Host-only, like match_start, since only the host calls startMatch().
		if (this.#matchesStarted > 1) {
			storeAnalytics.track("rematch", {
				match_key: this.#matchKey,
				match_index: this.#matchesStarted,
				player_count: humanCount,
				mod_count: active_mods.length
			});
		}
	}

	/**
	 * @brief Updates the lobby settings (including name and visibility).
	 * @param settings The settings fields to modify.
	 * @returns The commit outcome, including the wire code when rejected.
	 */
	async updateSettings(
		settings: Partial<LobbySettings> &
			Partial<{ name: string; deck_id: string; deck_settings: Record<string, number> }>
	): Promise<SettingsUpdateResult> {
		try {
			await ws.connect();
			const response = await ws.emitAndWait(ClientAction.LobbyUpdateSettings, settings);

			if (!response.ok) {
				storeToast.error(response.message);
				const detail =
					typeof response.get === "function" ? response.get<string>("detail") : undefined;
				return { ok: false, code: response.code, detail: detail ?? undefined };
			}
			return { ok: true };
		} catch (error) {
			storeToast.error(failureText(error));
			return { ok: false };
		}
	}

	/**
	 * @brief Applies one saved deck to the lobby. The server broadcasts the
	 * authoritative new settings; nothing is applied locally.
	 */
	selectDeck(deckId: number): Promise<SettingsUpdateResult> {
		return this.#deckAction("lobby_select_deck", { deck_id: deckId });
	}

	/** @brief Returns the lobby to a custom configuration (host only). */
	clearDeck(): Promise<SettingsUpdateResult> {
		return this.#deckAction("lobby_clear_deck", {});
	}

	/** @brief Applies an inline deck without saving it (host only). */
	applyDeck(payload: DeckInlinePayload): Promise<SettingsUpdateResult> {
		return this.#deckAction("lobby_apply_deck", { ...payload });
	}

	/** @brief Saves the lobby configuration into the caller's own deck slots. */
	saveDeck(name: string, description: string): Promise<SettingsUpdateResult> {
		return this.#deckAction("lobby_save_deck", { name, description });
	}

	/**
	 * Sends a deck action. The action names are not in this branch's generated
	 * contract types, so they are sent as literal strings; an unknown action
	 * has no outgoing schema and reaches the server untouched. No state is
	 * written here: `lobby_updated` is the only source of the new settings.
	 */
	async #deckAction(
		action: string,
		payload: Record<string, unknown>
	): Promise<SettingsUpdateResult> {
		try {
			await ws.connect();
			const response = await ws.emitAndWait(action as never, payload as never);
			if (!response.ok) {
				const detail =
					typeof response.get === "function" ? response.get<string>("detail") : undefined;
				return { ok: false, code: response.code, detail: detail ?? undefined };
			}
			return { ok: true };
		} catch (error) {
			return { ok: false, detail: failureText(error) };
		}
	}

	/**
	 * @brief Creates a new game lobby on the server.
	 * Automatically connects to the WebSocket and emits the creation payload.
	 * @param data The configuration for the new lobby.
	 * @returns True when the lobby was created, false on rejection or network error.
	 */
	async create(data: { is_public: boolean; name: string }): Promise<boolean> {
		this.isLoadingJoin = true;

		try {
			await ws.connect();
			const response = await ws.emitAndWait(ClientAction.LobbyCreate, data);

			if (!response.ok) {
				storeToast.error(response.message);
				return false;
			}
			// PLACEHOLDER-SFX: sfx.lobby.create, confirmation chime when a new
			// lobby is successfully created.
			storeAudio.playSfx("sfx.lobby.create");
			storeAnalytics.track("lobby_create", { is_public: data.is_public });
			return true;
		} catch (error) {
			storeToast.error(failureText(error));
			return false;
		} finally {
			this.isLoadingJoin = false;
		}
	}

	/**
	 * @brief Joins an existing lobby using a 6-character invite code.
	 * @param code The unique 6-character identifier of the lobby.
	 * @returns True when the lobby was joined, false on rejection or network error.
	 */
	async join(code: string): Promise<boolean> {
		if (!code) {
			storeToast.error(m.lobby_toast_enter_code({}, { locale: storeI18n.locale }));
			return false;
		}

		if (this.current?.invite_code === code.toUpperCase()) {
			storeNavigation.goto(storeGame.inMatch ? "game" : "lobby");
			return true;
		}

		this.isLoadingJoin = true;

		try {
			await ws.connect();
			const response = await ws.emitAndWait(ClientAction.LobbyJoin, { code: code.toUpperCase() });

			if (!response.ok) {
				storeToast.error(response.message);
				return false;
			}
			// PLACEHOLDER-SFX: sfx.lobby.join, confirmation chime when the local
			// player successfully joins a lobby via invite code.
			storeAudio.playSfx("sfx.lobby.join");
			storeAnalytics.track("lobby_join");
			storeToast.success(m.lobby_toast_joined({}, { locale: storeI18n.locale }));
			return true;
		} catch (error) {
			storeToast.error(failureText(error));
			return false;
		} finally {
			this.isLoadingJoin = false;
		}
	}

	/**
	 * @brief Joins the fullest open public lobby with a free slot; when no
	 * public lobby is open at all, creates one named after the player instead.
	 * Stopgap until ranked matchmaking exists — this is
	 * intentionally simple and server-side, so concurrent quick-joiners can't
	 * race each other into a lobby that just filled on the client's stale view.
	 * "No lobbies open" is a normal outcome, not an error: the button's job is
	 * to get the player into a game, so it starts one rather than surfacing a
	 * failure nobody can act on.
	 * @returns True if a lobby was joined or created, false on a real failure.
	 */
	async quickJoin(): Promise<boolean> {
		try {
			await ws.connect();
			const response = await ws.emitAndWait(ClientAction.LobbyQuickJoin);

			if (!response.ok) {
				if (response.code === ErrorCode.LobbyNotFound) {
					return this.create({ is_public: true, name: this.#defaultLobbyName() });
				}
				storeToast.error(response.message);
				return false;
			}
			return true;
		} catch (error) {
			storeToast.error(failureText(error));
			return false;
		}
	}

	/** The fallback lobby name for quick play: "<username>'s Lobby", capped to
	 *  the contract's lobby-name limit so a max-length username can't overflow. */
	#defaultLobbyName(): string {
		return `${storeAuth.username ?? ""}'s Lobby`.slice(0, LOBBY_NAME_MAX);
	}

	/**
	 * @brief Fetches the updated list of available public lobbies from the server.
	 * Updates the `available` state array.
	 * @returns A Promise that resolves when the list has been updated.
	 */
	async fetchList(): Promise<void> {
		if (this.isLoadingList) return; // Poll ticks must not overlap an in-flight fetch.
		this.isLoadingList = true;

		try {
			await ws.connect();
			const response = await ws.emitAndWait(ClientAction.LobbyList);

			if (!response.ok) {
				this.available = [];
				this.listError = true;
				return;
			}
			const parsed = z.array(ListedLobbySchema).safeParse(response.get("lobbies") ?? []);
			if (!parsed.success) {
				console.error("[lobby] Malformed lobby list payload:", parsed.error.issues);
				this.listError = true;
				return;
			}
			this.available = parsed.data as ListedLobby[];
			this.listError = false;
		} catch (error) {
			// Toast only on the transition into failure, not every retry:
			// LobbyBrowse polls this every 8s, and once broken the always-
			// visible error card (with its own Retry action) already says so;
			// re-toasting each tick would just be noise on top of that.
			if (!this.listError) storeToast.error(failureText(error));
			this.listError = true;
		} finally {
			this.isLoadingList = false;
		}
	}

	/**
	 * @brief Emits a request to leave the current lobby.
	 */
	async leave(): Promise<void> {
		// Capture pre-reset fields for the abandonment signal, then null them.
		const dwell_ms = this.#enteredLobbyAt !== null ? Date.now() - this.#enteredLobbyAt : undefined;
		const member_count = this.current?.members.length;
		const is_host = this.current?.host === storeAuth.username;
		const had_match = this.#matchesStarted > 0;

		// Optimistic: drop local lobby state and navigate away immediately
		// rather than waiting for the server's LobbyLeft echo, so the UI
		// doesn't stall on round-trip latency for an action that's virtually
		// never rejected.
		this.#reset();
		storeNavigation.goto("lobbies");
		storeAudio.playSfx("sfx.lobby.leave");
		storeAnalytics.track("lobby_leave");
		// Leaving before the first match abandons the intent to play, distinct
		// from leaving after a game (a normal end-of-session). Dwell time shows
		// how long the lobby held them before they gave up.
		if (!had_match) {
			storeAnalytics.track("lobby_abandoned", { dwell_ms, member_count, is_host });
		}

		try {
			// emit() silently drops frames on a closed socket, reconnect first so
			// the server actually processes the leave.
			await ws.connect();
			ws.emit(ClientAction.LobbyLeave);
		} catch {
			storeToast.error(m.lobby_toast_connection_lost({}, { locale: storeI18n.locale }));
		}
	}

	/**
	 * @brief Subscribes to all WebSocket events sent by the server related to lobbies.
	 * Handles events such as joining, receiving updates or being evicted.
	 */
	#registerListeners(): void {
		if (this.#listenersRegistered) return;
		this.#listenersRegistered = true;

		ws.on(ServerAction.LobbyJoined, async (data) => {
			const lobby = parseLobby(data.lobby);
			if (!lobby) return;
			const alreadyInThisLobby = this.current?.invite_code === lobby.invite_code;

			this.current = lobby;
			localStorage.setItem("lobby_code", lobby.invite_code);
			if (!alreadyInThisLobby) this.#enteredLobbyAt = Date.now();

			// Deduplicate: OnOpen push + HandleRejoin response both fire this handler.
			// Only the first arrival does navigation / listener / fetch.
			if (alreadyInThisLobby) return;

			// If a match state follows immediately (server-proactive reconnect with active match),
			// navigate to game. The 500ms window is generous, both messages are sent back-to-back.
			this.#armMatchRedirect(500);

			storeNavigation.goto("lobby");

			// Ready state is owned by the screen-sync effect (App.svelte):
			// landing on the lobby screen readies the player. Doing it here too
			// would double-toggle them straight back to not-ready.
		});

		ws.on(ServerAction.LobbyUpdated, (data) => {
			const updatedLobby = parseLobby(data.lobby);
			if (!updatedLobby) return;

			// Guard on invite_code: never let a stray broadcast for another
			// lobby overwrite the one the user is actually in.
			if (this.current?.invite_code === updatedLobby.invite_code) {
				this.current = updatedLobby;
			}

			const idx = this.available.findIndex((l) => l.invite_code === updatedLobby.invite_code);
			if (idx !== -1) {
				// INFO: The update payload carries no member_count/bot_count fields,  //
				// derive both from the members list to match the LobbyList semantics.  //
				const humans = updatedLobby.members.filter((m) => !m.is_bot).length;
				this.available[idx].member_count = humans;
				this.available[idx].bot_count = updatedLobby.members.length - humans;
				this.available[idx].max_players = updatedLobby.settings.max_players;
				this.available[idx].name = updatedLobby.name;
				this.available[idx].active_mods = updatedLobby.settings.active_mods;
				this.available[idx].allow_bot_takeover = updatedLobby.settings.allow_bot_takeover;
				// The update payload carries no match info: keep "in-game" from the
				// last fetchList(), but track full/open live from the member count.
				if (this.available[idx].status !== "in-game") {
					this.available[idx].status =
						updatedLobby.members.length >= updatedLobby.settings.max_players ? "full" : "open";
				}
			}
		});

		ws.on(ServerAction.LoadoutChanged, (data) => {
			const username = data.username;
			if (typeof username !== "string") return;
			const member = this.current?.members.find((m) => m.username === username);
			if (!member) return;
			member.loadout = parseLoadout(data.loadout);
		});

		const handleDisconnection = () => {
			const dwell_ms =
				this.#enteredLobbyAt !== null ? Date.now() - this.#enteredLobbyAt : undefined;
			const member_count = this.current?.members.length;
			const is_host = this.current?.host === storeAuth.username;
			const had_match = this.#matchesStarted > 0;
			this.#reset();
			if (!had_match) {
				storeAnalytics.track("lobby_abandoned", {
					dwell_ms,
					member_count,
					is_host,
					reason: "disconnected"
				});
			}
			storeNavigation.goto("lobbies");
		};

		ws.on(ServerAction.LobbyLeft, handleDisconnection);
		ws.on(ServerAction.LobbyEvicted, handleDisconnection);
	}

	/**
	 * @brief Arms the shared one-shot redirect to the game screen.
	 * Waits up to `windowMs` for a MatchStateUpdated frame; re-arming cancels
	 * any previous listener so the redirect can never fire twice.
	 */
	#armMatchRedirect(windowMs: number): void {
		this.#disarmMatchRedirect();
		this.#matchRedirectUnsub = ws.on(ServerAction.MatchStateUpdated, () => {
			this.#disarmMatchRedirect();
			storeNavigation.goto("game");
		});
		this.#matchRedirectTimer = setTimeout(() => this.#disarmMatchRedirect(), windowMs);
	}

	#disarmMatchRedirect(): void {
		if (this.#matchRedirectTimer) clearTimeout(this.#matchRedirectTimer);
		this.#matchRedirectTimer = null;
		this.#matchRedirectUnsub?.();
		this.#matchRedirectUnsub = null;
	}

	/**
	 * @brief Silently attempts to reconnect to a lobby using a stored session code.
	 * Reads `lobby_code` from localStorage. Triggered automatically after a reload or disconnection.
	 * @returns A Promise that resolves when the reconnection flow completes.
	 */
	async #tryRejoin(): Promise<void> {
		const code = localStorage.getItem("lobby_code");
		if (!code) return;

		try {
			// Guard against MatchStateUpdated leaking past a failed or no-match rejoin.
			this.#armMatchRedirect(1000);

			const response = await ws.emitAndWait(ClientAction.LobbyRejoin, { code });

			if (!response.ok) {
				this.#disarmMatchRedirect();
				this.#reset();
				if (response.action !== ServerAction.LobbyEvicted) {
					storeToast.error(
						m.lobby_toast_rejoin_failed({ message: response.message }, { locale: storeI18n.locale })
					);
				}
				return;
			}

			const lobby = parseLobby(response.get("lobby"));
			if (!lobby) throw new Error("Invalid lobby data received.");

			// If the LobbyJoined event from OnOpen already populated state for this lobby,
			// skip duplicate navigation and fetch, the event handler already did the work.
			if (this.current?.invite_code === lobby.invite_code) return;

			this.current = lobby;
			this.#enteredLobbyAt = Date.now();
			storeNavigation.goto("lobby");
		} catch {
			this.#disarmMatchRedirect();
			this.#reset();
		}
	}

	/**
	 * @brief Clears the active lobby state and local storage.
	 */
	#reset(): void {
		this.current = null;
		this.#matchesStarted = 0;
		this.#matchKey = null;
		this.#enteredLobbyAt = null;
		this.#readySyncDesired = null;
		localStorage.removeItem("lobby_code");
	}

	/**
	 * @brief Clears session-scoped lobby state.
	 *
	 * WebSocket handlers stay registered (they are guarded by
	 * `#listenersRegistered` and registered once per module lifetime).
	 * Delegates to `#reset()` for the `current`/localStorage cleanup so the
	 * stored `lobby_code` never survives into the next session (it would
	 * otherwise arm a rejoin attempt against the previous account's lobby).
	 */
	reset(): void {
		this.#disarmMatchRedirect();
		this.#reset();
		this.available = [];
		this.isLoadingList = false;
		this.isLoadingJoin = false;
		this.isLoadingStart = false;
		this.listError = false;
	}
}

export const storeLobby = new StoreLobby();

/**
 * @brief Mints a random, non-identifying key for one match.
 *
 * Used only to join the host's match_start/match_end/match_saved/
 * match_abandoned analytics events per-match; it is scoped to a single match
 * and regenerated every time, so it carries no cross-session identity.
 */
function makeMatchKey(): string {
	if (typeof crypto !== "undefined" && typeof crypto.randomUUID === "function") {
		return crypto.randomUUID();
	}
	return `${Date.now().toString(36)}-${Math.random().toString(36).slice(2, 10)}`;
}
