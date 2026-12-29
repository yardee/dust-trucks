shader_type spatial;
render_mode world_vertex_coords;

#include "ground.gdshaderinc"

uniform sampler2D far_heights : filter_nearest, repeat_disable;
uniform sampler2D far_surfaces : filter_linear_mipmap_anisotropic, repeat_disable;
// The same picture again, because the number of a material must not be blended.
uniform sampler2D far_materials : filter_nearest, repeat_disable;
uniform int tile_cells = 16;
uniform float tile_size = 12.8;
uniform float near_radius = 120.0;
uniform float skirt = 0.5;
uniform vec2 viewer;

varying vec3 at;
varying vec3 up;

float height_at(ivec2 cell) {
	return texelFetch(far_heights, clamp(cell - map_origin, ivec2(0), textureSize(far_heights, 0) - 1), 0).r;
}

void vertex() {
	float cell_size = tile_size / float(tile_cells);
	vec2 tile = floor(viewer / tile_size) + vec2(floor(UV2.x / 2.0), UV2.y);
	float lower = UV2.x - 2.0 * floor(UV2.x / 2.0);
	vec2 corner = tile * tile_size;
	vec2 outside = max(max(corner - viewer, viewer - corner - tile_size), 0.0);
	if (length(outside) < near_radius) {
		// The near tiles are drawn here. All vertices of a tile end in one point, so nothing is left of it.
		VERTEX = vec3(corner.x, -1000.0, corner.y);
	} else {
		ivec2 cell = ivec2(tile) * tile_cells + ivec2(UV + 0.5);
		VERTEX = vec3(vec2(cell) * cell_size, 0.0).xzy;
		VERTEX.y = height_at(cell) - lower * skirt;
		NORMAL = normalize(vec3(height_at(cell - ivec2(1, 0)) - height_at(cell + ivec2(1, 0)), 2.0 * cell_size,
				height_at(cell - ivec2(0, 1)) - height_at(cell + ivec2(0, 1))));
	}
	at = VERTEX;
	up = NORMAL;
}

void fragment() {
	vec2 cells = vec2(textureSize(far_surfaces, 0));
	// Samples lie on the corners of the cells, not in their middle.
	vec2 uv = (at.xz * float(tile_cells) / tile_size - vec2(map_origin) + 0.5) / cells;
	vec4 surface = texture(far_surfaces, uv);
	vec4 kind = soil_kind(texture(far_materials, uv).r * 255.0);
	vec4 usual = untouched_kind(at.xz);
	float strange = dot(usual, kind) > 0.0 ? 0.0 : 1.0;
	vec3 normal;
	ground_surface(at, normalize(up), mix(usual, kind, strange), strange, surface.gba, ALBEDO, ROUGHNESS, AO, normal);
	AO_LIGHT_AFFECT = 0.35;
	NORMAL = normalize((VIEW_MATRIX * vec4(normal, 0.0)).xyz);
}
