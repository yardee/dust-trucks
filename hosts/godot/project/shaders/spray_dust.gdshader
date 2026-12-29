// Dust that hangs in the air and the dark haze close behind a wheel in mud.
shader_type spatial;
// Lit per corner by hand: many layers lie over each other and the lights and the fog of the engine would cost too much here.
render_mode skip_vertex_transform, blend_mix, depth_draw_never, cull_disabled, unshaded, fog_disabled;

#include "flight.gdshaderinc"

uniform sampler3D noise_map : filter_linear, repeat_enable;
uniform sampler2D depth_map : hint_depth_texture, filter_nearest, repeat_disable;
uniform vec3 to_sun = vec3(0.0, 1.0, 0.0);  // in the world
uniform vec3 sun_light = vec3(1.0);
uniform vec3 sky_light = vec3(0.42, 0.47, 0.52);
uniform vec3 wind = vec3(0.7, 0.05, 0.35);

varying flat vec4 tint;
varying flat vec3 piece;  // number, 1 for haze of mud, share of its life
varying float thickness;
varying vec3 light_here;

void vertex() {
	float haze = MODEL_MATRIX[2].z > 2.5 ? 1.0 : 0.0;
	Flight f = flight_of(MODEL_MATRIX, mix(0.25, 7.0, haze), mix(wind, vec3(0.0), haze));
	vec3 center = (VIEW_MATRIX * vec4(f.position, 1.0)).xyz;
	float size = MODEL_MATRIX[1].z * mix(1.0 + 2.4 * (1.0 - exp(-5.0 * f.age)) + 0.7 * f.age, 1.0 + 1.4 * (1.0 - exp(-1.6 * f.age)), haze);
	float turn = MODEL_MATRIX[2].y * 40.0 + (MODEL_MATRIX[2].y - 0.5) * f.age;
	vec2 corner = mat2(vec2(cos(turn), sin(turn)), vec2(-sin(turn), cos(turn))) * (UV * 2.0 - 1.0);
	tint = COLOR;
	// A piece around the camera costs a layer over the whole picture and shows nothing but fog.
	float covers = size / max(-center.z, 0.01);
	tint.a *= smoothstep(0.0, 0.03, f.share) * pow(1.0 - f.share, 1.3) * smoothstep(0.80, 0.35, covers) * smoothstep(1.2, 2.8, -center.z);
	// Nothing to see is not worth a quad.
	VERTEX = f.alive && tint.a > 0.02 ? center + vec3(corner, 0.0) * size : vec3(0.0, 0.0, 10.0);
	// Grains send most of the light on, so dust glows against the sun.
	vec3 sun = mat3(VIEW_MATRIX) * to_sun;
	float towards = max(dot(sun, normalize(center)), 0.0);
	float glow = mix(0.30 + 1.0 * pow(towards, 5.0), 0.30, haze);
	float side = 0.6 + 0.4 * dot(normalize(vec3(corner, 0.9)), sun);
	light_here = sun_light * glow * side + sky_light;
	piece = vec3(MODEL_MATRIX[2].y, haze, f.share);
	thickness = size;
}

void fragment() {
	vec2 p = UV * 2.0 - 1.0;
	float round_ = 1.0 - dot(p, p);
	if (round_ <= 0.0 || tint.a < 0.002) {
		discard;
	}
	// Bent, or the cells of the noise would show as boxes.
	vec2 curl = p + 0.22 * sin(p.yx * 4.3 + piece.x * vec2(37.0, 53.0));
	vec4 wide = texture(noise_map, vec3(curl * 0.33 + piece.x * vec2(5.0, 3.0), piece.x * 9.0 + piece.z * 0.12));
	// Billows with an edge and shaded hollows, or the plume would be a flat fog.
	float dense = 0.95 * wide.r + 0.30 * wide.b + 0.85 * round_ - 0.35 - 0.25 * piece.z;
	float body = smoothstep(0.42, 0.88, dense);
	float behind = textureLod(depth_map, SCREEN_UV, 0.0).r;
	vec4 there = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, behind, 1.0);
	float room = VERTEX.z - there.z / there.w;
	ALBEDO = tint.rgb * light_here * mix(0.62, 1.22, smoothstep(0.35, 1.0, dense)) * (0.8 + 0.4 * wide.b);
	ALPHA = tint.a * body * smoothstep(0.0, 1.0, round_ * 2.2) * smoothstep(0.0, 0.6 * thickness, room);
}
