// Particle looks. The vertex shader carries lifecycle alpha, the tint and the
// style; this carves the shape inside the quad. Output is premultiplied: the
// material blends One / OneMinusSrcAlpha, so a covering particle writes its
// alpha and an additive one writes zero alpha and only adds light.
//
// Like dust.frag.glsl, the tint is authored in output-space sRGB bytes, so
// there is deliberately no #include <colorspace_fragment> (it would encode a
// second time) and the material sets toneMapped:false.
precision mediump float;

varying vec3 vColor;
varying vec2 vUv;
varying float vAlpha;
varying vec2 vStyle;

void main() {
	float distanceFromCenter = length(vUv - vec2(0.5));
	float shape = vStyle.x;
	float strength;
	vec3 color = vColor;
	if (shape < 0.5) {
		strength = 1.0 - smoothstep(0.30, 0.5, distanceFromCenter);
	} else if (shape < 1.5) {
		float squared = distanceFromCenter * distanceFromCenter;
		float core = exp(-squared * 60.0);
		float halo = exp(-squared * 14.0) * 0.55;
		strength = min(core + halo, 1.0) * (1.0 - smoothstep(0.42, 0.5, distanceFromCenter));
		color = mix(vColor, vec3(1.0), core * 0.65);
	} else if (shape < 2.5) {
		float core = 1.0 - smoothstep(0.05, 0.5, distanceFromCenter);
		strength = core;
		color = mix(vColor, vec3(1.0), core * core * 0.5);
	} else {
		float inner = smoothstep(0.30, 0.42, distanceFromCenter);
		float outer = 1.0 - smoothstep(0.44, 0.5, distanceFromCenter);
		strength = inner * outer;
	}
	float alpha = vAlpha * strength;
	if (alpha <= 0.001) discard;
	float additive = vStyle.y;
	gl_FragColor = vec4(color * alpha, alpha * (1.0 - additive));
}
