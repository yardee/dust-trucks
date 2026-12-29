shader_type spatial;

#include "soil.gdshaderinc"

varying flat vec4 lump;

void vertex() {
	lump = INSTANCE_CUSTOM;
	// Lumps of soil are not round.
	vec3 bump = sin(VERTEX.yzx * 5.0 + lump.z * 40.0) * 0.22;
	VERTEX *= 1.0 + bump.x + bump.y;
}

void fragment() {
	vec4 kind = soil_kind(lump.x);
	soil_look(vec2(lump.z * 300.0, lump.z * 70.0), 0.0, kind, lump.y, 0.0, 0.0, ALBEDO, ROUGHNESS);
}
