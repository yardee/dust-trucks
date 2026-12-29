// Lies over any material of the body as its overlay.
shader_type spatial;
render_mode blend_mix, depth_draw_never;

#include "mud.gdshaderinc"

uniform sampler3D dirt_map : filter_linear, repeat_disable;
uniform vec3 box_position;
uniform vec3 box_size = vec3(1.0);
uniform mat4 to_body;

varying vec3 at;
varying vec3 facing;

void vertex() {
	at = (to_body * MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	facing = mat3(to_body) * MODEL_NORMAL_MATRIX * NORMAL;
}

void fragment() {
	vec3 out_ = normalize(facing);
	// The cells hold the dirt of the air in front of the surface.
	vec4 here = texture(dirt_map, (at + out_ * 0.055 - box_position) / box_size);
	here.rgb /= max(here.a, 0.05);
	Mud mud = mud_on(at, here.r, here.g, here.b, max(out_.y, 0.0));
	if (mud.cover < 0.01) {
		discard;
	}
	ALBEDO = mud.albedo;
	ROUGHNESS = mud.roughness;
	ALPHA = mud.cover;
	NORMAL = bumped(normalize(NORMAL), VERTEX, mud.height * 0.004);
}
