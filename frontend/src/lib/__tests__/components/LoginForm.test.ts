import { describe, it, expect, vi, beforeEach } from "vitest";
import { render, screen, fireEvent } from "@testing-library/svelte";
import LoginForm from "$lib/components/auth/LoginForm.svelte";
import { storeAuth } from "$stores/auth.svelte";

vi.mock("$stores/auth.svelte", () => ({
	storeAuth: {
		isLoading: false,
		openSignup: false,
		login: vi.fn()
	}
}));

vi.mock("$stores/i18n.svelte", () => ({
	storeI18n: {
		locale: "en"
	}
}));

vi.mock("$lib/paraglide/messages.js", () => ({
	auth_username_label: vi.fn(() => "Username:"),
	auth_username_placeholder: vi.fn(() => "Choose a username"),
	auth_email_label: vi.fn(() => "Email:"),
	auth_email_placeholder: vi.fn(() => "Enter your email"),
	auth_password_label: vi.fn(() => "Password:"),
	auth_password_placeholder: vi.fn(() => "Enter your password"),
	auth_submit_login: vi.fn(() => "Log in"),
	auth_logging_in: vi.fn(() => "Logging in..."),
	auth_forgot_password_link: vi.fn(() => "Forgot password?")
}));

describe("LoginForm", () => {
	beforeEach(() => {
		vi.clearAllMocks();
		storeAuth.openSignup = false;
		vi.mocked(storeAuth.login).mockResolvedValue({});
	});

	async function submit(identifier: string) {
		const identifierInput = screen.getByLabelText(/^(email|username):/i);
		await fireEvent.input(identifierInput, { target: { value: identifier } });
		await fireEvent.input(screen.getByLabelText(/^password:/i), {
			target: { value: "password123" }
		});
		await fireEvent.click(screen.getByRole("button", { name: /^log in$/i }));
	}

	it("asks for an email and submits it by default", async () => {
		const onLoginSuccess = vi.fn();
		render(LoginForm, { props: { onLoginSuccess } });
		expect(screen.getByLabelText(/^email:/i)).toBeInTheDocument();
		expect(screen.queryByLabelText(/^username:/i)).not.toBeInTheDocument();

		await submit("player@example.com");

		expect(storeAuth.login).toHaveBeenCalledWith("player@example.com", "password123");
		expect(onLoginSuccess).toHaveBeenCalledTimes(1);
	});

	it("asks for a username and submits it when sign-up is open", async () => {
		const onLoginSuccess = vi.fn();
		storeAuth.openSignup = true;
		render(LoginForm, { props: { onLoginSuccess } });
		expect(screen.getByLabelText(/^username:/i)).toBeInTheDocument();
		expect(screen.queryByLabelText(/^email:/i)).not.toBeInTheDocument();

		await submit("betauser");

		expect(storeAuth.login).toHaveBeenCalledWith("betauser", "password123");
		expect(onLoginSuccess).toHaveBeenCalledTimes(1);
	});
});
