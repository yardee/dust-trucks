shader_type spatial;
render_mode world_vertex_coords;

#include "soil.gdshaderinc"

uniform sampler2DArray heights : filter_nearest, repeat_disable;
uniform sampler2DArray surfaces : filter_nearest, repeat_disable;
uniform float spacing = 0.05;
uniform float skirt = 0.5;

varying vec4 kind;
varying vec3 amounts;
varying vec2 at;

void vertex() {
	ivec2 cell = ivec2(UV + 0.5);
	ivec2 tile = ivec2(round(MODEL_MATRIX[3].xz / (32.0 * spacing)));
	int layer = (tile.x & 31) + (tile.y & 31) * 32;
	// The layer has one more sample on every side.
	ivec3 here = ivec3(cell + 1, layer);
	float left = texelFetch(heights, here - ivec3(1, 0, 0), 0).r;
	float right = texelFetch(heights, here + ivec3(1, 0, 0), 0).r;
	float back = texelFetch(heights, here - ivec3(0, 1, 0), 0).r;
	float front = texelFetch(heights, here + ivec3(0, 1, 0), 0).r;
	// From whole numbers, so that the common corners of two tiles fall on the same spot to the last bit.
	at = vec2(tile * 32 + cell) * spacing;
	VERTEX = vec3(at.x, texelFetch(heights, here, 0).r - UV2.x * skirt, at.y);
	NORMAL = normalize(vec3(left - right, 2.0 * spacing, back - front));

	vec4 surface = texelFetch(surfaces, ivec3(cell, layer), 0);
	kind = soil_kind(surface.r * 255.0);
	amounts = surface.gba;
}

void fragment() {
	soil_look(at, length(fwidth(at)), kind, amounts.x, amounts.y, amounts.z, ALBEDO, ROUGHNESS);
}
