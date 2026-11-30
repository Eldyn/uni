/**
 * @file wizardErrors.ts
 * @brief One place that turns a refused Workshop request into the message key
 * the wizard shows and the step it sends the author back to.
 */

import type { WorkshopFailureCode } from "$stores/workshopStore.svelte";

/** The message keys the wizard maps a refusal to. */
export type WizardFailureMessageKey =
	| "workshop_error_bad_json"
	| "workshop_error_request_id"
	| "workshop_error_request_id_reused"
	| "workshop_error_exists"
	| "workshop_error_official_id"
	| "workshop_error_mod_id_mismatch"
	| "workshop_error_quota"
	| "workshop_error_invalid_bundle"
	| "workshop_error_invalid_art"
	| "workshop_error_too_many"
	| "workshop_error_unauthorized"
	| "workshop_error_guest"
	| "workshop_error_unavailable"
	| "workshop_error_storage"
	| "workshop_error_not_found"
	| "workshop_error_server"
	| "workshop_error_network";

/** The localised message key for a server code. */
export function failureMessageKey(code: WorkshopFailureCode | string): WizardFailureMessageKey {
	switch (code) {
		case "bad_json":
			return "workshop_error_bad_json";
		case "request_id":
			return "workshop_error_request_id";
		case "request_id_reused":
			return "workshop_error_request_id_reused";
		case "exists":
			return "workshop_error_exists";
		case "official_id":
			return "workshop_error_official_id";
		case "mod_id_mismatch":
			return "workshop_error_mod_id_mismatch";
		case "quota":
			return "workshop_error_quota";
		case "invalid_art":
			return "workshop_error_invalid_art";
		case "too_many":
			return "workshop_error_too_many";
		case "invalid_bundle":
			return "workshop_error_invalid_bundle";
		case "unauthorized":
			return "workshop_error_unauthorized";
		case "guest":
		case "forbidden":
			return "workshop_error_guest";
		case "unavailable":
			return "workshop_error_unavailable";
		case "storage":
			return "workshop_error_storage";
		case "not_found":
			return "workshop_error_not_found";
		case "network":
			return "workshop_error_network";
		default:
			return "workshop_error_server";
	}
}
