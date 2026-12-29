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
	Mud mud = mud_on(from, amount, dirt.y, dirt.z, 0.75);
	if (mud.cover < 0.01) {
		discard;
	}
	ALBEDO = mud.albedo;
	ROUGHNESS = mud.roughness;
	ALPHA = mud.cover;
	NORMAL = bumped(normalize(NORMAL), VERTEX, mud.height * 0.004);
}
