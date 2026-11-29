// Contract guards for the lobby deck ops: freestyle is gone from the wire, and
// the signed-out refusal has its own code instead of a generic invalid_payload.

import { describe, expect, it } from "vitest";
import { ClientAction, ErrorCode } from "$lib/generated/schemas";

describe("lobby deck contract", () => {
	it("no longer carries the freestyle clear op", () => {
		expect(Object.values(ClientAction)).not.toContain("lobby_clear_deck");
		expect(Object.keys(ClientAction)).not.toContain("LobbyClearDeck");
	});

	it("answers a signed-out deck action with its own code", () => {
		expect(ErrorCode.SignInRequired).toBe("sign_in_required");
	});

	it("answers a locked lobby with the match-started code", () => {
		expect(ErrorCode.MatchAlreadyStarted).toBe("match_already_started");
	});
});
