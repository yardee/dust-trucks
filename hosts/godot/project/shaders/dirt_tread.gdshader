// Mud between the lugs. The mesh is a ring on the bottom of the grooves, NORMAL points out of the tyre.
shader_type spatial;

#include "mud.gdshaderinc"

uniform vec4 dirt;      // coat, wetness, dust, share of the tread that is full
uniform float groove = 0.026;  // m
uniform float turned = 0.0;    // rad in one exposure

varying vec3 at;
varying float raised;

float lift(vec3 p) {
	p = smeared(p, turned);
	vec4 wide = textureLod(noise_map, p * 1.9, 0.0);
	vec4 mid = textureLod(noise_map, p * 4.7 + 0.2, 0.0);
	float lumps = 0.5 * wide.r + 0.3 * mid.r + 0.35 * wide.a;
	// A tread that is a tenth full already looks dirty, because the mud stays in the corners.
	float full = sqrt(clamp(dirt.w, 0.0, 1.0));
	return groove * (1.35 * full * (0.45 + lumps) + 0.45 * dirt.x * (lumps - 0.45)) - 0.004;
}

void vertex() {
	raised = lift(VERTEX);
	vec3 side = normalize(cross(NORMAL, vec3(1.0, 0.0, 0.0)));
	vec3 other = cross(NORMAL, side);
	float step_ = 0.018;
	vec3 slope = side * (lift(VERTEX + side * step_) - raised) + other * (lift(VERTEX + other * step_) - raised);
	VERTEX += NORMAL * raised;
	NORMAL = normalize(NORMAL - slope / step_);
	at = VERTEX;
}

void fragment() {
	if (raised < 0.0) {
		discard;
	}
	Mud mud = mud_on(smeared(at, turned), 1.0, dirt.y, dirt.z * 0.6, 0.75);
	ALBEDO = mud.albedo;
	ROUGHNESS = mud.roughness;
	NORMAL = bumped(normalize(NORMAL), VERTEX, mud.height * 0.006);
}
