/**
 * @file workshopFormat.ts
 * @brief Presentation helpers for the Workshop screens: sizes, timestamps,
 * status badges and the browse filters. None of these read a bundle.
 */

import type { WorkshopStatus, WorkshopVisibility } from "$stores/workshopStore.svelte";

const KIB = 1024;
const MIB = 1024 * KIB;

/** A bundle size with one decimal from KiB up; bytes below that. */
export function formatBundleBytes(bytes: number): string {
	if (!Number.isFinite(bytes) || bytes < 0) return "0 B";
	if (bytes < KIB) return `${Math.round(bytes)} B`;
	if (bytes < MIB) return `${(bytes / KIB).toFixed(1)} KiB`;
	return `${(bytes / MIB).toFixed(1)} MiB`;
}

/** A server timestamp in the viewer's locale, or a dash for "never". */
export function formatWorkshopTime(seconds: number, locale: string): string {
	if (!Number.isFinite(seconds) || seconds <= 0) return "—";
	return new Intl.DateTimeFormat(locale, {
		dateStyle: "medium",
		timeStyle: "short"
	}).format(new Date(seconds * 1000));
}

/** A server timestamp as a date only, for a card line. */
export function formatWorkshopDate(seconds: number, locale: string): string {
	if (!Number.isFinite(seconds) || seconds <= 0) return "—";
	return new Intl.DateTimeFormat(locale, { dateStyle: "medium" }).format(new Date(seconds * 1000));
}

/** The first bytes of a hash, enough to tell two versions apart on screen. */
export function shortBundleHash(hash: string): string {
	return hash.length > 16 ? `${hash.slice(0, 16)}…` : hash;
}

/**
 * True when `username` wrote this item. `owned` also covers an entitlement, so
 * an owner-only control never reads it.
 */
export function isAuthorOf(author: { username: string } | null, username: string): boolean {
	return (
		author !== null && username !== "" && author.username.toLowerCase() === username.toLowerCase()
	);
}

/** A public draft waits for review; every other status is its own badge. */
export function statusBadgeKey(mod: {
	status: WorkshopStatus;
	visibility: WorkshopVisibility;
}): string {
	if (mod.status === "draft" && mod.visibility === "public") return "workshop_status_review";
	return `workshop_status_${mod.status}`;
}

/**
 * Why a mod cannot be picked in a lobby, or null when it can. The server is
 * authoritative; this only explains the status the server already answered.
 */
export function statusExplanationKey(mod: {
	status: WorkshopStatus;
	visibility: WorkshopVisibility;
}): string | null {
	if (mod.status === "blocked") return "workshop_why_blocked";
	if (mod.status === "draft" && mod.visibility === "public") return "workshop_why_review";
	if (mod.status === "draft") return "workshop_why_draft";
	return null;
}
