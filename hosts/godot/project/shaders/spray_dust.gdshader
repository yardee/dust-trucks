// Dust that hangs in the air and the dark haze close behind a wheel in mud.
shader_type spatial;
// Lit per corner by hand: many layers lie over each other and the lights of the engine would cost too much here.
render_mode skip_vertex_transform, blend_mix, depth_draw_never, cull_disabled, unshaded;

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
	float size = MODEL_MATRIX[1].z * (1.0 + mix(2.6, 1.4, haze) * (1.0 - exp(-1.6 * f.age)));
	float turn = MODEL_MATRIX[2].y * 40.0 + (MODEL_MATRIX[2].y - 0.5) * f.age;
	vec2 corner = mat2(vec2(cos(turn), sin(turn)), vec2(-sin(turn), cos(turn))) * (UV * 2.0 - 1.0);
	// Nothing to see is not worth a quad.
	VERTEX = f.alive && -center.z > 1.2 ? center + vec3(corner, 0.0) * size : vec3(0.0, 0.0, 10.0);
	tint = COLOR;
	tint.a *= smoothstep(0.0, 0.08, f.share) * pow(1.0 - f.share, 1.3) * smoothstep(1.2, 4.5, -center.z);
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
	vec4 wide = texture(noise_map, vec3(p * 0.21, piece.x * 9.0 + piece.z * 0.12));
	float body = smoothstep(0.25, 0.95, 0.6 * wide.r + 0.4 * wide.b + 0.55 * round_ - 0.15 - 0.25 * piece.z);
	float behind = textureLod(depth_map, SCREEN_UV, 0.0).r;
	vec4 there = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, behind, 1.0);
	float room = VERTEX.z - there.z / there.w;
	ALBEDO = tint.rgb * light_here;
	ALPHA = tint.a * body * smoothstep(0.0, 1.0, round_ * 1.6) * smoothstep(0.0, 0.6 * thickness, room);
}
