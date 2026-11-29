// The upload form: the file name and size, one fresh request id per attempt,
// the visible progress bar, the pending state and the server's error list.

import { beforeEach, describe, expect, it, vi } from "vitest";
import { fireEvent, render, screen, waitFor } from "@testing-library/svelte";
import WorkshopBundleForm from "$components/workshop/WorkshopBundleForm.svelte";
import type { WorkshopMod } from "$stores/workshopStore.svelte";

const { uploadMod, uploadVersion } = vi.hoisted(() => ({
	uploadMod: vi.fn(),
	uploadVersion: vi.fn()
}));

vi.mock("$stores/workshopStore.svelte", () => ({
	newRequestId: () => "req-attempt-1",
	storeWorkshop: {
		uploadWorkshopMod: uploadMod,
		uploadWorkshopVersion: uploadVersion
	}
}));

const MOD: WorkshopMod = {
	mod_id: "eldyn:cards",
	version: "1.0.0",
	visibility: "private",
	status: "draft",
	bundle_bytes: 2,
	updated_s: 1,
	published_s: 0,
	entitlement_required: false,
	owned: true,
	name: "Cards Deluxe",
	summary: "",
	author: { id: 1, username: "eldyn" },
	credits: null,
	capsule_url: null,
	tags: []
};

function fileOf(name = "pack.json", body = "{}"): File {
	return new File([body], name, { type: "application/json" });
}

/** Puts `file` into the input the way a real picker would. */
async function choose(file: File): Promise<void> {
	const input = document.querySelector<HTMLInputElement>('input[type="file"]');
	if (!input) throw new Error("no file input");
	Object.defineProperty(input, "files", { value: [file], configurable: true });
	await fireEvent.change(input);
}

describe("WorkshopBundleForm", () => {
	beforeEach(() => {
		vi.resetAllMocks();
	});

	it("shows the chosen file's name and size", async () => {
		render(WorkshopBundleForm, { ondone: vi.fn() });
		expect(screen.getByText("No file chosen")).toBeInTheDocument();

		await choose(fileOf("pack.json", "0123456789"));

		expect(screen.getByText("pack.json")).toBeInTheDocument();
		expect(screen.getByText("10 B")).toBeInTheDocument();
	});

	it("sends the file with a fresh request id and shows progress", async () => {
		const ondone = vi.fn();
		uploadMod.mockImplementationOnce(
			async (_file: File, _id: string, onprogress?: (value: unknown) => void) => {
				onprogress?.({ loaded: 5, total: 10, percent: 50 });
				return { ok: true, data: MOD };
			}
		);
		render(WorkshopBundleForm, { ondone });
		const file = fileOf();
		await choose(file);

		await fireEvent.click(screen.getByRole("button", { name: "Upload" }));

		expect(uploadMod).toHaveBeenCalledTimes(1);
		expect(uploadMod.mock.calls[0][0]).toBe(file);
		expect(uploadMod.mock.calls[0][1]).toBe("req-attempt-1");
		expect(screen.getByText("req-attempt-1")).toBeInTheDocument();
		expect(screen.getByText(/100%/)).toBeInTheDocument();
		await waitFor(() => expect(ondone).toHaveBeenCalledWith(MOD));
	});

	it("keeps the pending state visible until the server answers", async () => {
		let resolveUpload!: (value: unknown) => void;
		uploadMod.mockImplementationOnce(
			() =>
				new Promise((resolve) => {
					resolveUpload = resolve;
				})
		);
		render(WorkshopBundleForm, { ondone: vi.fn() });
		await choose(fileOf());

		await fireEvent.click(screen.getByRole("button", { name: "Upload" }));

		expect(screen.getAllByText("Uploading…").length).toBeGreaterThan(0);
		expect(screen.getByRole("button", { name: "Uploading…" })).toBeDisabled();

		// INFO: the browser reports progress while the request is still open.
		const report = uploadMod.mock.calls[0][2] as (value: unknown) => void;
		report({ loaded: 1, total: 2, percent: 50 });
		await waitFor(() => expect(screen.getByText(/50%/)).toBeInTheDocument());

		resolveUpload({ ok: true, data: MOD });
		await waitFor(() =>
			expect(screen.queryByRole("button", { name: "Uploading…" })).not.toBeInTheDocument()
		);
	});

	it("shows the server error code and its detail", async () => {
		uploadMod.mockResolvedValueOnce({
			ok: false,
			code: "invalid_bundle",
			detail: "file path escapes the root",
			status: 422
		});
		render(WorkshopBundleForm, { ondone: vi.fn() });
		await choose(fileOf());

		await fireEvent.click(screen.getByRole("button", { name: "Upload" }));

		expect(await screen.findByText("The server rejected the bundle.")).toBeInTheDocument();
		expect(screen.getByText(/file path escapes the root/)).toBeInTheDocument();
	});

	it("sends a new version through PUT when it has a mod id", async () => {
		uploadVersion.mockResolvedValueOnce({ ok: true, data: MOD });
		render(WorkshopBundleForm, { modId: "eldyn:cards", ondone: vi.fn() });
		const file = fileOf();
		await choose(file);

		await fireEvent.click(screen.getByRole("button", { name: "Upload" }));

		expect(uploadVersion).toHaveBeenCalledTimes(1);
		expect(uploadVersion.mock.calls[0][0]).toBe("eldyn:cards");
		expect(uploadVersion.mock.calls[0][1]).toBe(file);
		expect(uploadVersion.mock.calls[0][2]).toBe("req-attempt-1");
	});
});
