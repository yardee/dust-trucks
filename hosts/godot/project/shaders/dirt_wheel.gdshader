// Lies over any material of a wheel as its overlay. The axle is the x axis of the wheel.
shader_type spatial;
render_mode blend_mix, depth_draw_never;

#include "mud.gdshaderinc"

uniform mat4 to_wheel;
uniform vec4 dirt;      // coat, wetness, dust, share of the tread that is full
uniform float depth;    // m from the tread inwards that were in the mud
uniform float radius = 0.46;
uniform float turned = 0.0;  // rad in one exposure

varying vec3 at;

const float RINGS[4] = {0.070, 0.105, 0.116, 0.172};  // m from the tread inwards

void vertex() {
	at = (to_wheel * MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

void fragment() {
	float inside = radius - length(at.yz);
	vec3 from = smeared(at, turned);
	float ragged = (texture(noise_map, from * 1.7).r - 0.5) * 0.10;
	float dipped = 1.0 - smoothstep(depth - 0.02, depth + 0.05, inside + ragged);
	// The tread wipes its top clean on the ground, the rest gets what the wheel flings about.
	float worn = smoothstep(0.012, -0.002, inside) * 0.45;
	float amount = dirt.x * (mix(0.30, 0.95, dipped) - worn);
	// The rings that every tyre has on its side. They look the same however fast it turns.
	float ring = 0.0;
	for (int i = 0; i < 4; i++) {
		ring = max(ring, 1.0 - smoothstep(0.002, 0.006, abs(inside - RINGS[i])));
	}
	ring *= smoothstep(0.10, 0.13, abs(at.x)) * step(0.05, inside);
	Mud mud = mud_on(from, amount + 0.25 * ring * step(0.02, dirt.x), dirt.y, dirt.z * WHEEL_DUST * (1.0 - 0.7 * ring), 0.75);
	mud.albedo *= mix(DRY_WHEEL, 1.0, dirt.y) * (1.0 - 0.45 * ring);
	if (mud.cover < 0.01) {
		discard;
	}
	ALBEDO = mud.albedo;
	ROUGHNESS = mud.roughness;
	ALPHA = mud.cover;
	NORMAL = bumped(normalize(NORMAL), VERTEX, mud.height * 0.004);
}
