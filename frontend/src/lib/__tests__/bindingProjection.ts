/**
 * @file bindingProjection.ts
 * @brief The v1 binding envelope projected onto the `defs` shape the client
 * reads.
 *
 * A `presentations/<name>.json` file is now `{format_version, binding}`. The
 * client registry still reads the `uni:binding` body of a `defs.presentations[]`
 * entry until Task 9 moves the payload keys and the client together. Test
 * helpers that parse the files from disk use this projection so they see the
 * same entry the server publishes.
 */

/** A parsed binding file: the v1 envelope plus whatever the test reads. */
export type BindingFile = Record<string, unknown>;

/** The v1 file with its body under the legacy `uni:binding` key. */
export function projectBinding(file: BindingFile): BindingFile {
	return { ...file, "uni:binding": file["binding"] };
}

/** The binding body of a v1 file, read through the same projection. */
export function bindingBody(file: BindingFile): BindingFile {
	return projectBinding(file)["uni:binding"] as BindingFile;
}
