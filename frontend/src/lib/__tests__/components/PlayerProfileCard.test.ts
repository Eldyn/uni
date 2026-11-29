import { describe, it, expect, vi } from "vitest";
import { render, screen, fireEvent } from "@testing-library/svelte";
import PlayerProfileCard from "$components/profile/PlayerProfileCard.svelte";
import { friendRelation } from "$components/profile/profileModel";

const lists = { friends: ["Ann"], incoming: ["Ina"], outgoing: ["Otto"] };

describe("friendRelation", () => {
	it("maps each list to one relation", () => {
		expect(friendRelation("Ann", "Me", lists)).toBe("friend");
		expect(friendRelation("Ina", "Me", lists)).toBe("incoming");
		expect(friendRelation("Otto", "Me", lists)).toBe("outgoing");
		expect(friendRelation("Zed", "Me", lists)).toBe("none");
		expect(friendRelation("Me", "Me", lists)).toBe("self");
	});
});

function setup(props: Partial<Parameters<typeof render<typeof PlayerProfileCard>>[1]> = {}) {
	const handlers = {
		onAdd: vi.fn(),
		onAccept: vi.fn(),
		onRemove: vi.fn(),
		onOpenOwn: vi.fn(),
		onRetry: vi.fn()
	};
	render(PlayerProfileCard, {
		username: "Ann",
		relation: "none",
		status: "ready",
		online: null,
		...handlers,
		...props
	} as never);
	return handlers;
}

describe("PlayerProfileCard", () => {
	it("shows the name and an Add friend control for a stranger", async () => {
		const h = setup();
		expect(screen.getByText("Ann")).toBeInTheDocument();
		await fireEvent.click(screen.getByRole("button", { name: /add friend/i }));
		expect(h.onAdd).toHaveBeenCalledWith("Ann");
	});

	it("shows a disabled Requested control for an outgoing request", () => {
		setup({ relation: "outgoing" });
		expect(screen.getByRole("button", { name: /requested/i })).toBeDisabled();
	});

	it("shows Accept for an incoming request", async () => {
		const h = setup({ relation: "incoming" });
		await fireEvent.click(screen.getByRole("button", { name: /accept/i }));
		expect(h.onAccept).toHaveBeenCalledWith("Ann");
	});

	it("shows Remove friend for a friend", async () => {
		const h = setup({ relation: "friend", online: true });
		await fireEvent.click(screen.getByRole("button", { name: /remove friend/i }));
		expect(h.onRemove).toHaveBeenCalledWith("Ann");
	});

	it("offers no friend control for yourself, only the own profile", async () => {
		const h = setup({ relation: "self" });
		expect(screen.queryByRole("button", { name: /add friend|remove friend/i })).toBeNull();
		await fireEvent.click(screen.getByRole("button", { name: /my profile/i }));
		expect(h.onOpenOwn).toHaveBeenCalled();
	});

	it("shows an unknown-user notice and no friend control without a name", () => {
		setup({ username: null });
		expect(screen.getByRole("alert")).toHaveTextContent(/unknown/i);
		expect(screen.queryByRole("button", { name: /add friend/i })).toBeNull();
	});

	it("shows a busy state while loading", () => {
		setup({ status: "loading" });
		expect(screen.getByRole("status")).toBeInTheDocument();
		expect(screen.queryByRole("button", { name: /add friend/i })).toBeNull();
	});

	it("shows an error with Retry", async () => {
		const h = setup({ status: "error" });
		expect(screen.getByRole("alert")).toBeInTheDocument();
		await fireEvent.click(screen.getByRole("button", { name: /retry/i }));
		expect(h.onRetry).toHaveBeenCalled();
	});

	it("never renders private fields", () => {
		const { container } = render(PlayerProfileCard, {
			username: "Ann",
			relation: "friend",
			status: "ready",
			online: true,
			email: "ann@example.com",
			cash: 99
		} as never);
		expect(container.textContent).not.toMatch(/example\.com|99/);
	});
});
