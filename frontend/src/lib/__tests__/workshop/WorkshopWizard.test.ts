// The five-step upload wizard: state kept across steps, a bad bundle blocks
// step 2, the whitelist picker works by username, an art refusal jumps back
// with the file kept, and a successful publish returns the mod to the caller.

import { beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, waitFor } from "@testing-library/svelte";
import WorkshopWizard from "$components/workshop/WorkshopWizard.svelte";
import type { WorkshopMod } from "$stores/workshopStore.svelte";

const { uploadMod, uploadVersion, setVisibility, setAccess } = vi.hoisted(() => ({
	uploadMod: vi.fn(),
	uploadVersion: vi.fn(),
	setVisibility: vi.fn(),
	setAccess: vi.fn()
}));

vi.mock("$stores/workshopStore.svelte", () => ({
	newRequestId: () => "req-wizard",
	storeWorkshop: {
		uploadWorkshopMod: uploadMod,
		uploadWorkshopVersion: uploadVersion,
		setWorkshopVisibility: setVisibility,
		setWorkshopAccess: setAccess
	}
}));

vi.mock("$stores/chat.svelte", () => ({
	chatStore: { friends: [{ username: "mia", status: "online", color: "#fff" }] }
}));

const MOD: WorkshopMod = {
	mod_id: "eldyn:cards",
	version: "1.0.0",
	visibility: "private",
	status: "draft",
	bundle_bytes: 200,
	updated_s: 1,
	published_s: 0,
	entitlement_required: false,
	owned: true,
	name: "Cards Deluxe",
	summary: "",
	author: { username: "eldyn" },
	credits: null,
	capsule_url: null,
	tags: []
};

function base64(text: string): string {
	const bytes = new TextEncoder().encode(text);
	let binary = "";
	for (const byte of bytes) binary += String.fromCharCode(byte);
	return btoa(binary);
}

function bundleFile(name = "pack.json"): File {
	const manifest = {
		mod: {
			identifier: "cards",
			name: "Cards Deluxe",
			description: "Forty new cards.",
			author: "Eldyn"
		}
	};
	const body = {
		format_version: "1.0.0",
		mod_id: "eldyn:cards",
		version: "1.0.0",
		files: { "mod.json": base64(JSON.stringify(manifest)) }
	};
	return new File([JSON.stringify(body)], name, { type: "application/json" });
}

async function choose(file: File): Promise<void> {
	const input = document.querySelector<HTMLInputElement>('input[type="file"]');
	if (!input) throw new Error("no file input");
	Object.defineProperty(input, "files", { value: [file], configurable: true });
	await fireEvent.change(input);
}

async function next(): Promise<void> {
	await fireEvent.click(screen.getByRole("button", { name: "Next" }));
}

function heading(name: string): HTMLElement {
	return screen.getByRole("heading", { level: 3, name });
}

async function reachAccess(): Promise<File> {
	const file = bundleFile();
	await choose(file);
	await screen.findByText("eldyn:cards");
	await next();
	await screen.findByRole("heading", { level: 3, name: "Details" });
	await next();
	await screen.findByRole("heading", { level: 3, name: "Art" });
	await next();
	await screen.findByRole("heading", { level: 3, name: "Visibility" });
	return file;
}

describe("WorkshopWizard", () => {
	beforeEach(() => {
		vi.resetAllMocks();
	});

	it("keeps the chosen bundle when moving between steps", async () => {
		render(WorkshopWizard, { ondone: vi.fn(), oncancel: vi.fn() });
		await choose(bundleFile());
		await screen.findByText("eldyn:cards");

		await next();
		expect(await screen.findByRole("heading", { level: 3, name: "Details" })).toBeInTheDocument();

		await fireEvent.click(screen.getByRole("button", { name: "Back" }));
		expect(await screen.findByText("pack.json")).toBeInTheDocument();
		expect(screen.getByRole("button", { name: "Next" })).toBeEnabled();
	});

	it("blocks step 2 while the bundle cannot be read", async () => {
		render(WorkshopWizard, { ondone: vi.fn(), oncancel: vi.fn() });
		await choose(new File(["{not json"], "pack.json"));

		expect(await screen.findByText("This file is not JSON.")).toBeInTheDocument();
		expect(screen.getByRole("button", { name: "Next" })).toBeDisabled();
		expect(screen.getByRole("button", { name: "Details" })).toBeDisabled();
		expect(heading("Bundle")).toBeInTheDocument();
	});

	it("adds a friend to the whitelist by username and removes it", async () => {
		render(WorkshopWizard, { ondone: vi.fn(), oncancel: vi.fn() });
		await reachAccess();

		await fireEvent.click(screen.getByRole("radio", { name: "Whitelist" }));
		await fireEvent.click(await screen.findByRole("button", { name: "Add: mia" }));
		expect(await screen.findByText("mia")).toBeInTheDocument();

		await fireEvent.click(screen.getByRole("button", { name: "Remove: mia" }));
		await waitFor(() =>
			expect(screen.queryByRole("button", { name: "Remove: mia" })).not.toBeInTheDocument()
		);
		expect(await screen.findByRole("button", { name: "Add: mia" })).toBeInTheDocument();
	});

	it("maps 422 invalid_art to the localised art refusal and keeps the file", async () => {
		uploadMod.mockResolvedValueOnce({
			ok: false,
			code: "invalid_art",
			detail: "workshop/capsule.png: too_many_colours",
			status: 422
		});
		const ondone = vi.fn();
		render(WorkshopWizard, { ondone, oncancel: vi.fn() });

		const file = bundleFile();
		await choose(file);
		await screen.findByText("eldyn:cards");
		await next();
		await next();
		await next();
		await next();
		await screen.findByRole("heading", { level: 3, name: "Review" });

		await fireEvent.click(screen.getByRole("button", { name: "Publish" }));

		expect(
			await screen.findByText("The server rejected the art in the bundle.")
		).toBeInTheDocument();
		expect(heading("Art")).toBeInTheDocument();
		expect(uploadMod.mock.calls[0][0]).toBe(file);

		await fireEvent.click(screen.getByRole("button", { name: "Bundle" }));
		expect(await screen.findByText("pack.json")).toBeInTheDocument();
		expect(ondone).not.toHaveBeenCalled();
	});

	it("publishes with a username whitelist and returns the mod", async () => {
		uploadMod.mockResolvedValueOnce({ ok: true, data: MOD });
		setVisibility.mockResolvedValueOnce({
			ok: true,
			data: { mod_id: "eldyn:cards", visibility: "whitelist" }
		});
		setAccess.mockResolvedValueOnce({ ok: true, data: { mod_id: "eldyn:cards" } });
		const ondone = vi.fn();
		render(WorkshopWizard, { ondone, oncancel: vi.fn() });
		const file = await reachAccess();

		await fireEvent.click(screen.getByRole("radio", { name: "Whitelist" }));
		await fireEvent.click(await screen.findByRole("button", { name: "Add: mia" }));
		await next();
		await screen.findByRole("heading", { level: 3, name: "Review" });

		await fireEvent.click(screen.getByRole("button", { name: "Publish" }));

		await waitFor(() => expect(ondone).toHaveBeenCalledTimes(1));
		expect(uploadMod).toHaveBeenCalledWith(file, "req-wizard", expect.any(Function));
		expect(setVisibility).toHaveBeenCalledWith("eldyn:cards", "whitelist");
		expect(setAccess).toHaveBeenCalledWith("eldyn:cards", ["mia"]);
		expect(ondone.mock.calls[0][0]).toMatchObject({
			mod_id: "eldyn:cards",
			visibility: "whitelist"
		});
	});
});
