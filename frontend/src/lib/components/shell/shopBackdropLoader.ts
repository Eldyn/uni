/**
 * @file shopBackdropLoader.ts
 * @brief Entry point for the shell's backdrop canvas, kept behind a dynamic
 * import so the WebGL shaders, card atlas and timing helpers stay out of the
 * boot chunk. Every screen that shows the backdrop (`BACKDROP_DIM` in
 * ShellFrame) and the idle prefetch go through here, and the module loader
 * caches the promise, so the canvas is built once.
 */

export function loadShopBackdrop() {
	return import("$components/shop/ShopBackdrop.svelte");
}
