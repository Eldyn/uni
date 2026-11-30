// Flat, unlit gray motes — vAlpha (dust.vert.glsl) already carries both the
// per-instance base alpha and the lifecycle fade-in/out, so this just paints
// the one colour through it.

// uDustColor arrives as the raw output-space bytes of the theme's dust grey
// (#9aa0a6 dark, a darker #6b7076 light), so there is deliberately no
// #include <colorspace_fragment> here: adding it would apply linear->sRGB
// output encoding a second time and render the motes lighter than the
// intended colour. toneMapped:false on the material already disables
// tonemapping.
precision mediump float;

uniform vec3 uDustColor;

varying float vAlpha;

void main() {
	gl_FragColor = vec4(uDustColor, vAlpha);
}
