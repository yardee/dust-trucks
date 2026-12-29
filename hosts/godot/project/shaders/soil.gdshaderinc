// What the ground looks like, shared by the near tiles and the far mesh so that they meet without an edge.
// `kind` holds the shares of sand, wet mud, firm mud and gravel.

float soil_hash(vec2 p) {
	vec3 q = fract(vec3(p.xyx) * 0.1031);
	q += dot(q, q.yzx + 33.33);
	return fract((q.x + q.y) * q.z);
}

float soil_noise(vec2 p) {
	vec2 cell = floor(p);
	vec2 f = p - cell;
	f = f * f * (3.0 - 2.0 * f);
	return mix(mix(soil_hash(cell), soil_hash(cell + vec2(1.0, 0.0)), f.x),
			mix(soil_hash(cell + vec2(0.0, 1.0)), soil_hash(cell + vec2(1.0, 1.0)), f.x), f.y);
}

// Noise finer than two pixels would flicker, so it fades to its mean.
float soil_grain(vec2 p, float rate, float pixel) {
	return mix(soil_noise(p * rate), 0.5, smoothstep(0.25, 0.7, pixel * rate));
}

vec4 soil_kind(float material) {
	return vec4(material < 0.5 ? 1.0 : 0.0, material > 0.5 && material < 1.5 ? 1.0 : 0.0,
			material > 1.5 && material < 2.5 ? 1.0 : 0.0, material > 2.5 ? 1.0 : 0.0);
}

void soil_look(vec2 at, float pixel, vec4 kind, float wetness, float compaction, float rut,
		out vec3 albedo, out float roughness) {
	kind /= max(kind.x + kind.y + kind.z + kind.w, 0.001);
	vec3 dry = kind.x * vec3(0.52, 0.39, 0.23) + kind.y * vec3(0.20, 0.135, 0.085)
			+ kind.z * vec3(0.27, 0.185, 0.115) + kind.w * vec3(0.34, 0.30, 0.25);
	float grain = 0.45 * soil_grain(at, 28.0, pixel) + 0.3 * soil_grain(at, 7.0, pixel)
			+ 0.25 * soil_grain(at, 0.6, pixel);
	float wet = smoothstep(0.35, 0.95, wetness);
	albedo = dry * (0.55 + 0.9 * grain) * mix(1.0, 0.85, compaction * kind.w) * mix(1.0, 0.55, wet) * mix(1.0, 0.75, rut);
	roughness = mix(0.95, 0.28 + 0.25 * grain, wet);
}
