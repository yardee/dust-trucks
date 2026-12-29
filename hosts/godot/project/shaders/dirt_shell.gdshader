// The mud on the body that is thick enough to have a shape of its own.
shader_type spatial;

#include "mud.gdshaderinc"

uniform sampler3D dirt_map : filter_linear, repeat_disable;
uniform vec3 box_position;
uniform vec3 box_size = vec3(1.0);
uniform float thickest = 0.05;  // m

varying vec3 at;
varying vec3 dirt;
varying float raised;
varying float up;

vec3 dirt_at(vec3 p, vec3 normal) {
	vec4 here = textureLod(dirt_map, (p + normal * 0.055 - box_position) / box_size, 0.0);
	return here.rgb / max(here.a, 0.05);
}

float lift(vec3 p, float amount) {
	vec4 wide = textureLod(noise_map, p * 1.3, 0.0);
	vec4 mid = textureLod(noise_map, p * 3.1 + 0.37, 0.0);
	float lumps = 0.45 * wide.r + 0.35 * mid.r + 0.45 * wide.a;
	return thickest * smoothstep(0.30, 1.0, amount + 0.55 * (lumps - 0.5)) * (0.35 + lumps) - 0.006;
}

void vertex() {
	dirt = dirt_at(VERTEX, NORMAL);
	raised = lift(VERTEX, dirt.r);
	if (raised > -0.004) {
		vec3 side = normalize(cross(NORMAL, abs(NORMAL.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)));
		vec3 other = cross(NORMAL, side);
		float step_ = 0.03;
		vec3 a = VERTEX + side * step_, b = VERTEX + other * step_;
		float ha = lift(a, dirt_at(a, NORMAL).r), hb = lift(b, dirt_at(b, NORMAL).r);
		vec3 bent = normalize(NORMAL - (side * (ha - raised) + other * (hb - raised)) / step_);
		VERTEX += NORMAL * raised;
		NORMAL = bent;
	}
	at = VERTEX;
	up = max(NORMAL.y, 0.0);
}

void fragment() {
	if (raised < 0.0005) {
		discard;
	}
	Mud mud = mud_on(at, 1.0, dirt.g, dirt.b, up);
	ALBEDO = mud.albedo;
	ROUGHNESS = mud.roughness;
	vec4 mid = texture(noise_map, at * 4.3);
	NORMAL = bumped(normalize(NORMAL), VERTEX, mud.height * 0.006 + mid.a * 0.004);
}
