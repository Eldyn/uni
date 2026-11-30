// The wizard's step order, gating and refusal mapping, without a browser.

import { describe, expect, it } from "vitest";
import {
	WIZARD_STEPS,
	addUsername,
	canEnterStep,
	needsWhitelist,
	nextStep,
	previousStep,
	removeUsername,
	stepForFailure,
	waitsForReview
} from "$lib/workshop/wizardModel";
import { failureMessageKey } from "$lib/workshop/wizardErrors";

describe("wizard steps", () => {
	it("runs bundle, identity, art, access, review", () => {
		expect(WIZARD_STEPS).toEqual(["bundle", "identity", "art", "access", "review"]);
	});

	it("clamps next and previous at the ends", () => {
		expect(nextStep("bundle")).toBe("identity");
		expect(nextStep("review")).toBe("review");
		expect(previousStep("review")).toBe("access");
		expect(previousStep("bundle")).toBe("bundle");
	});

	it("opens every step after a readable bundle only", () => {
		expect(canEnterStep("bundle", false)).toBe(true);
		expect(canEnterStep("identity", false)).toBe(false);
		expect(canEnterStep("identity", true)).toBe(true);
		expect(canEnterStep("review", true)).toBe(true);
	});
});

describe("wizard refusals", () => {
	it("sends art refusals to the art step and bundle refusals to the bundle step", () => {
		expect(stepForFailure("invalid_art")).toBe("art");
		expect(stepForFailure("invalid_bundle")).toBe("bundle");
		expect(stepForFailure("bad_json")).toBe("bundle");
		expect(stepForFailure("mod_id_mismatch")).toBe("bundle");
	});

	it("sends a whitelist refusal to the access step and the rest to review", () => {
		expect(stepForFailure("too_many")).toBe("access");
		expect(stepForFailure("network")).toBe("review");
		expect(stepForFailure("quota")).toBe("review");
		expect(stepForFailure("something_new")).toBe("review");
	});

	it("maps each code to its own localised message", () => {
		expect(failureMessageKey("invalid_art")).toBe("workshop_error_invalid_art");
		expect(failureMessageKey("too_many")).toBe("workshop_error_too_many");
		expect(failureMessageKey("request_id_reused")).toBe("workshop_error_request_id_reused");
		expect(failureMessageKey("forbidden")).toBe("workshop_error_guest");
		expect(failureMessageKey("unmapped")).toBe("workshop_error_server");
	});
});

describe("wizard visibility", () => {
	it("needs a player list only for the whitelist", () => {
		expect(needsWhitelist("whitelist")).toBe(true);
		expect(needsWhitelist("friends")).toBe(false);
	});

	it("waits for review for public and friends", () => {
		expect(waitsForReview("public")).toBe(true);
		expect(waitsForReview("friends")).toBe(true);
		expect(waitsForReview("private")).toBe(false);
		expect(waitsForReview("whitelist")).toBe(false);
	});
});

describe("wizard usernames", () => {
	it("adds a trimmed name once and removes it again", () => {
		expect(addUsername([], "  mia ")).toEqual(["mia"]);
		expect(addUsername(["mia"], "mia")).toEqual(["mia"]);
		expect(addUsername(["mia"], " ")).toEqual(["mia"]);
		expect(removeUsername(["mia", "sam"], "mia")).toEqual(["sam"]);
	});
});
