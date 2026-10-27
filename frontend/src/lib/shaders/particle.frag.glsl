// Soft round spark. The vertex shader already carries lifecycle alpha and the
// authored tint; this only carves a radial falloff inside the quad so the
// edges never read as hard squares.
//
// Like dust.frag.glsl, the tint is authored in output-space sRGB bytes, so
// there is deliberately no #include <colorspace_fragment> (it would encode a
// second time) and the material sets toneMapped:false.
precision mediump float;

varying vec3 vColor;
varying vec2 vUv;
varying float vAlpha;

void main() {
	float distanceFromCenter = length(vUv - vec2(0.5));
	float edge = 1.0 - smoothstep(0.30, 0.5, distanceFromCenter);
	float alpha = vAlpha * edge;
	if (alpha <= 0.001) discard;
	gl_FragColor = vec4(vColor, alpha);
}
