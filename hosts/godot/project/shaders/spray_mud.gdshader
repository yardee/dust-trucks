// Drops and swarms of drops of mud. Opaque with ragged edges, because see-through mud looks like smoke.
shader_type spatial;
render_mode skip_vertex_transform, cull_disabled;

#include "flight.gdshaderinc"

uniform sampler3D noise_map : filter_linear, repeat_enable;

varying flat vec4 tint;
varying flat vec3 along;
varying flat vec3 beside;
varying flat vec4 piece;  // number, 1 for a sheet, share of its life, length over width

void vertex() {
	Flight f = flight_of(MODEL_MATRIX, 9.81, vec3(0.0));
	float size = MODEL_MATRIX[1].z;
	float sheet = MODEL_MATRIX[2].z > 0.5 ? 1.0 : 0.0;
	vec3 center = (VIEW_MATRIX * vec4(f.position, 1.0)).xyz;
	vec3 moving = mat3(VIEW_MATRIX) * (f.velocity - carrier);
	float speed = length(moving.xy);
	// Seen from the front or behind, a flight has no direction in the picture: what is left of it would turn all pieces
	// the same way.
	float turn = MODEL_MATRIX[2].y * 40.0 + (MODEL_MATRIX[2].y - 0.5) * 14.0 * f.age;
	vec2 flat_way = speed > 0.01 ? moving.xy / speed : vec2(0.0, 1.0);
	vec2 way = mix(vec2(cos(turn), sin(turn)), flat_way, smoothstep(0.35, 0.8, speed / max(length(moving), 0.01)));
	along = vec3(way / max(length(way), 0.001), 0.0);
	beside = vec3(-along.y, along.x, 0.0);
	float width = size * mix(1.0, 0.7 + 0.6 * f.share, sheet);
	// Thinner than a pixel it would flicker.
	width = max(width, -center.z * 0.0005) * smoothstep(mix(0.25, 0.5, sheet), mix(2.2, 3.2, sheet), -center.z);
	float length_ = width * mix(1.1, 1.25, sheet) + min(speed * mix(0.0022, 0.006, sheet), size * mix(2.5, 1.0, sheet)) * step(0.0001, width);
	VERTEX = f.alive ? center + along * (UV.x * 2.0 - 1.0) * length_ + beside * (UV.y * 2.0 - 1.0) * width : vec3(0.0, 0.0, 10.0);
	tint = COLOR;
	piece = vec4(MODEL_MATRIX[2].y, sheet, f.share, length_ / max(width, 0.0001));
}

// Drops that are dense in the middle and thin out as they fly.
float swarm(vec2 p) {
	vec3 at = vec3(p * vec2(1.5 * piece.w, 1.6), piece.x * 13.0 + piece.z * 0.05);
	vec4 bend = texture(noise_map, at * vec3(0.23, 0.31, 1.0) + 0.4);
	at.xy += (bend.rb - 0.5) * 0.55;
	vec4 wide = texture(noise_map, vec3(at.xy * vec2(0.15, 0.21), at.z));
	vec4 mid = texture(noise_map, vec3(at.xy * vec2(0.36, 0.47), at.z + 0.37));
	float drops = max(wide.g * 1.15, max(mid.g * 0.95, mid.a * 0.62));
	return drops + 0.25 * (mid.r - 0.5) - mix(0.0, 0.62, dot(p, p)) - 0.30 * piece.z - 20.0 * max(dot(p, p) - 1.0, 0.0);
}

// One torn lump, blunt in front and drawn out behind.
float lump(vec2 p) {
	vec4 bend = texture(noise_map, vec3(p * 0.17, piece.x * 11.0 + piece.z * 0.1));
	p += (bend.rb - 0.5) * vec2(0.8, 1.0);
	float reach = p.y * p.y / mix(0.22, 0.9, smoothstep(-0.9, 0.5, p.x)) + p.x * p.x;
	return 0.85 - reach + (bend.g - 0.25) * 0.5;
}

float height_at(vec2 p) {
	return piece.y > 0.5 ? swarm(p) : lump(p);
}

void fragment() {
	vec2 p = UV * 2.0 - 1.0;
	float height = height_at(p);
	if (height < 0.0) {
		discard;
	}
	// Slopes from neighbouring pixels would be the same for four of them and show as steps.
	const float STEP = 0.05;
	vec2 slope = vec2(height_at(p + vec2(STEP, 0.0)) - height_at(p - vec2(STEP, 0.0)),
			height_at(p + vec2(0.0, STEP)) - height_at(p - vec2(0.0, STEP))) / (2.0 * STEP) * mix(0.65, 0.30, piece.y);
	NORMAL = normalize(vec3(0.0, 0.0, 0.8) - along * slope.x - beside * slope.y);
	ALBEDO = tint.rgb * (0.75 + 0.5 * clamp(height, 0.0, 1.0));
	ROUGHNESS = mix(0.95, 0.22, tint.a);
	SPECULAR = 0.5;
}
