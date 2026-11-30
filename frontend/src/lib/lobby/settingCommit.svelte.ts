/**
 * @file settingCommit.svelte.ts
 * @brief Result-aware commits for lobby setting controls.
 *
 * A control keeps the value it was dragged to. The server may refuse the
 * update or clamp it, and neither shows up in the store when the stored value
 * did not change. This helper reads the server's answer back, bumps a revision
 * so the control returns to the server value, and keeps an inline message.
 */

import { errorText } from "$stores/errors";
import { storeI18n } from "$stores/i18n.svelte";
import type { SettingsUpdateResult } from "$stores/lobby.svelte";
import * as m from "$lib/paraglide/messages.js";

/** Lets the lobby broadcast that follows the ack land before the read-back. */
const SETTLE_MS = 0;

function settle(): Promise<void> {
	return new Promise((resolve) => setTimeout(resolve, SETTLE_MS));
}

export class SettingCommitFeedback {
	/** Inline message per control key; absent when the last commit was clean. */
	notices = $state<Record<string, string>>({});

	/** Per-control counter a control reads to resync with the store. */
	revisions = $state<Record<string, number>>({});

	revisionOf(key: string): number {
		return this.revisions[key] ?? 0;
	}

	noticeOf(key: string): string | undefined {
		return this.notices[key];
	}

	#clear(key: string) {
		if (!(key in this.notices)) return;
		const next = { ...this.notices };
		delete next[key];
		this.notices = next;
	}

	#resync(key: string, message: string) {
		this.revisions = { ...this.revisions, [key]: this.revisionOf(key) + 1 };
		this.notices = { ...this.notices, [key]: message };
	}

	/**
	 * Sends one value and reconciles the control with the server's answer.
	 * @param key Stable control key.
	 * @param requested Value the control sent.
	 * @param send Performs the update.
	 * @param read Reads the authoritative value back from the store.
	 * @param show Formats a value for the inline message.
	 */
	async commit(
		key: string,
		requested: number,
		send: () => Promise<SettingsUpdateResult | undefined>,
		read: () => number | undefined,
		show: (value: number) => string = String
	): Promise<void> {
		const result = await send();
		if (!result?.ok) {
			this.#resync(key, errorText(result?.code, result?.detail));
			return;
		}
		await settle();
		const actual = read();
		if (actual === undefined || actual === requested) {
			this.#clear(key);
			return;
		}
		this.#resync(
			key,
			m.lobby_settings_value_adjusted({ value: show(actual) }, { locale: storeI18n.locale })
		);
	}
}
