shader_type sky;

// Clouds that break up after rain and low hills behind the haze. Nothing moves, so the light from the sky is
// computed once.
uniform sampler2D soil_noise : filter_linear_mipmap, repeat_enable;
uniform vec3 zenith : source_color = vec3(0.27, 0.40, 0.58);
uniform vec3 haze : source_color = vec3(0.74, 0.76, 0.76);
uniform vec3 glow : source_color = vec3(1.0, 0.80, 0.58);
uniform vec3 hill : source_color = vec3(0.20, 0.25, 0.24);

float ridge(float around, float waves, float row) {
	return textureLod(soil_noise, vec2(around * waves, row), 0.0).b;
}

void sky() {
	vec3 to_sun = LIGHT0_DIRECTION;
	float near_sun = max(dot(EYEDIR, to_sun), 0.0);
	float height = max(EYEDIR.y, 0.0);
	vec3 low = mix(haze, glow * 1.15, 0.75 * pow(near_sun, 5.0));
	vec3 color = mix(low, zenith, 1.0 - exp(-4.5 * height));

	vec2 at = EYEDIR.xz / (height + 0.16);
	float shape = textureLod(soil_noise, at * 0.10 + vec2(0.13, 0.41), 0.0).b;
	float torn = textureLod(soil_noise, at * 0.31 + shape * 0.08, 0.0).a;
	float thick = shape * 0.72 + torn * 0.34;
	float cover = smoothstep(0.44, 0.66, thick) * smoothstep(0.0, 0.10, height);
	vec3 dark = mix(vec3(0.30, 0.33, 0.37), low, 0.35);
	vec3 lit = mix(vec3(0.86, 0.87, 0.87), glow * 1.7, pow(near_sun, 3.0));
	color = mix(color, mix(lit, dark, smoothstep(0.50, 0.80, thick)), 0.9 * cover);
	color += glow * (0.35 * pow(near_sun, 24.0) + 1.2 * pow(near_sun, 400.0)) * (1.0 - 0.7 * cover);
	if (!AT_CUBEMAP_PASS) {
		color += LIGHT0_COLOR * 14.0 * smoothstep(0.99994, 0.99997, near_sun) * (1.0 - 0.8 * cover);
	}

	if (EYEDIR.y < 0.13) {
		float around = atan(EYEDIR.x, EYEDIR.z) / TAU;
		float pixel = 0.0012;
		for (int i = 0; i < 3; i++) {
			float depth = float(i);
			float top = 0.085 - 0.026 * depth;
			float line = top * (0.15 + 1.1 * smoothstep(0.2, 0.8, ridge(around, 1.0 + depth, 0.17 + 0.29 * depth)));
			// Tops of trees, finer the farther away.
			line += 0.0016 * (1.0 + depth) * (ridge(around, 24.0 - 6.0 * depth, 0.61 + 0.1 * depth) - 0.5);
			float inside = smoothstep(line + pixel, line - pixel, EYEDIR.y);
			vec3 veiled = mix(low, hill, 0.16 + 0.17 * depth);
			// Fog lies at the foot of the hills.
			color = mix(color, mix(low, veiled, smoothstep(-0.004, 0.03, EYEDIR.y) * 0.6 + 0.4), inside);
		}
	}
	COLOR = mix(low * 0.62, color, smoothstep(-0.02, -0.001, EYEDIR.y));
}
