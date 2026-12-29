// Mud and dust on a surface, shared by everything that carries dirt.

uniform sampler3D noise_map : filter_linear, repeat_enable;  // coarse, drops, fine, crumbs; repeats after 1

const float WHEEL_DUST = 0.5;  // a wheel shakes most of its dust off
const float DRY_WHEEL = 0.6;   // the black rubber shows through dry mud

struct Mud {
	vec3 albedo;
	float roughness;
	float cover;   // 0..1
	float height;  // for the bumps, about 0..1
};

vec3 mud_color(float wet, float grain) {
	return mix(vec3(0.33, 0.25, 0.165), vec3(0.082, 0.053, 0.031), wet) * (0.72 + 0.56 * grain);
}

// `amount` is the thickness of the mud 0..1, `up` how much the surface looks up, `at` in metres.
Mud mud_on(vec3 at, float amount, float wet, float dust, float up) {
	vec4 wide = texture(noise_map, at * 0.93);
	vec4 mid = texture(noise_map, at * 3.1 + 0.37);
	vec4 fine = texture(noise_map, at * 8.7 + 0.11);
	float grain = 0.5 * mid.b + 0.5 * fine.b;

	float level = amount * 1.7 + (wide.r - 0.5) * 0.75 + (mid.r - 0.5) * 0.45 + (fine.b - 0.5) * 0.2;
	float coat = smoothstep(0.52, 0.60, level) * smoothstep(0.02, 0.10, amount);
	// Single drops at first, which grow together.
	float missing = 1.0 - min(1.15 * sqrt(amount), 0.85);
	float drop = max(smoothstep(missing, missing + 0.10, mid.g), smoothstep(missing - 0.05, missing + 0.12, fine.g))
			* smoothstep(0.004, 0.02, amount);

	Mud mud;
	float body = max(coat, drop);
	// Thin mud dries first.
	float damp = clamp(wet * 1.25 - 0.35 * (1.0 - amount) + 0.5 * (wide.b - 0.5), 0.0, 1.0);
	float film = clamp(dust * (0.35 + 0.65 * up) * (0.55 + 0.9 * wide.r) * (0.8 + 0.4 * fine.b), 0.0, 1.0) * 0.8;
	vec3 powder = vec3(0.45, 0.38, 0.295);
	mud.albedo = mix(powder, mix(mud_color(damp, grain), powder, film * 0.6 * (1.0 - damp)), body);
	mud.roughness = mix(0.95, mix(0.92, 0.20 + 0.28 * fine.b, damp), body);
	// Between the drops the water leaves a thin veil.
	float veil = 0.42 * smoothstep(0.0, 0.30, amount) * clamp(0.3 + 0.9 * wide.b + 0.4 * (mid.r - 0.5), 0.0, 1.0);
	mud.albedo = mix(mix(mud.albedo, mud_color(0.45, grain), veil * (1.0 - body) * (1.0 - film)), mud.albedo, body);
	mud.cover = 1.0 - (1.0 - body * 0.985) * (1.0 - film) * (1.0 - veil);
	mud.height = body * (0.25 + 0.5 * mid.b + 0.35 * fine.b + 0.5 * mid.a * coat);
	return mud;
}

// Where to look into the noise for a point of a wheel that turns around x by `turned` radians in one exposure. Streaks
// along the turn at first, then rings, which look the same in every picture.
vec3 smeared(vec3 at, float turned) {
	if (turned < 0.05) {
		return at;
	}
	const float GRAIN = 0.17;
	float keep = GRAIN / (GRAIN + turned - 0.05) * (1.0 - smoothstep(0.35, 0.8, turned));
	// Without the sign the pattern meets itself on the far side.
	float angle = abs(atan(at.z, at.y)) * keep;
	return vec3(at.x, length(at.yz) * vec2(cos(angle), sin(angle)));
}

// Thickness of the mud on a wheel `inside` metres inwards from its tread, `depth` of which were in the mud.
float wheel_mud(vec3 from, float inside, float coat, float depth) {
	float ragged = (texture(noise_map, from * 1.7).r - 0.5) * 0.10;
	float dipped = 1.0 - smoothstep(depth - 0.02, depth + 0.05, inside + ragged);
	// The tread wipes its top clean on the ground, the rest gets what the wheel flings about.
	float worn = smoothstep(0.012, -0.002, inside) * 0.45;
	return coat * (mix(0.30, 0.95, dipped) - worn);
}

// A tyre bends all the time and a rim shakes, so that what has dried on them cracks and lets them show through. `bends`
// is 1 for rubber.
Mud on_wheel(Mud mud, float amount, float wet, float bends) {
	float hides = mix(mix(0.35, 0.72, smoothstep(0.40, 0.95, amount)), 1.0, smoothstep(0.30, 0.85, wet));
	mud.cover *= mix(1.0, hides, mix(0.5, 1.0, bends));
	return mud;
}

// Bends a normal by a height in metres that is only known per pixel.
vec3 bumped(vec3 normal, vec3 position, float height) {
	vec3 dx = dFdx(position), dy = dFdy(position);
	vec3 r1 = cross(dy, normal), r2 = cross(normal, dx);
	float det = dot(dx, r1);
	vec3 slope = sign(det) * (dFdx(height) * r1 + dFdy(height) * r2);
	return normalize(abs(det) * normal - slope);
}
