import { describe, it, expect } from "vitest";
import { ClientAction, RemoveFriendPayloadSchema } from "$lib/generated/schemas";

describe("remove_friend contract", () => {
	it("exposes the action constant", () => {
		expect(ClientAction.RemoveFriend).toBe("remove_friend");
	});

	it("accepts a username and rejects a missing one", () => {
		expect(RemoveFriendPayloadSchema.safeParse({ username: "Suki" }).success).toBe(true);
		expect(RemoveFriendPayloadSchema.safeParse({}).success).toBe(false);
	});
});
