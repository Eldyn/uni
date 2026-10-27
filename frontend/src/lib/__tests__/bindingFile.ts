/**
 * @file bindingFile.ts
 * @brief Reads a v1 binding file on disk the way the client reads it on the
 * wire.
 *
 * A `presentations/<name>.json` binding is `{format_version, binding}` in the
 * file and in `defs.presentations[]`; the server publishes the file object
 * unchanged. Tests that load the file from disk use these readers so they see
 * exactly that object, with no compatibility projection.
 */

/** A parsed binding file: the v1 envelope plus its payload. */
export type BindingFile = Record<string, unknown>;

/** The `binding` body of a v1 file. */
export function bindingBody(file: BindingFile): Record<string, unknown> {
	const body = file["binding"];
	if (typeof body !== "object" || body === null || Array.isArray(body)) {
		throw new Error("not a v1 binding file: no 'binding' object");
	}
	return body as Record<string, unknown>;
}

/** The full binding id declared by a v1 file. */
export function bindingIdOf(file: BindingFile): string {
	const description = bindingBody(file)["description"];
	if (typeof description !== "object" || description === null) {
		throw new Error("not a v1 binding file: no 'description' object");
	}
	const identifier = (description as Record<string, unknown>)["identifier"];
	if (typeof identifier !== "string") {
		throw new Error("not a v1 binding file: no 'identifier'");
	}
	return identifier;
}
