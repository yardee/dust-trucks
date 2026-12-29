// Mud in the air: single drops, and cards with a torn piece of the fan behind a wheel, see tools/make_spray_texture.py.
shader_type spatial;
render_mode skip_vertex_transform, blend_mix, depth_draw_never, cull_disabled, unshaded, fog_disabled;

#include "flight.gdshaderinc"

uniform sampler2D torn_mud : filter_linear_mipmap, repeat_disable;
uniform float pixel = 0.000655;  // rad that one pixel covers
uniform sampler2D depth_map : hint_depth_texture, filter_nearest, repeat_disable;

varying flat vec4 tint;
varying flat vec3 along;
varying flat vec3 beside;
varying flat vec4 piece;  // 1 for a card, what lasts less is gone, share of the haze, opacity
varying flat vec3 sun;    // light, less in the shadow of the truck
varying flat vec2 cell;
varying float thickness;
varying flat float water;

void vertex() {
	Flight f = fall_of(MODEL_MATRIX);
	float size = MODEL_MATRIX[1].z;
	float seed = MODEL_MATRIX[2].y;
	// See DtSpray.Kind.
	water = MODEL_MATRIX[2].z > 3.5 ? 1.0 : 0.0;
	float card = MODEL_MATRIX[2].z - 4.0 * water > 0.5 ? 1.0 : 0.0;
	vec3 center = (VIEW_MATRIX * vec4(f.position, 1.0)).xyz;
	vec3 moving = mat3(VIEW_MATRIX) * (f.velocity - carrier);
	float speed = length(moving.xy);
	// Seen from the front or behind, a flight has no direction in the picture: what is left of it would turn all pieces
	// the same way.
	float sideways = smoothstep(0.25, 0.7, speed / max(length(moving), 0.01));
	float turn = seed * 40.0 + (seed - 0.5) * mix(14.0, 2.0, card) * f.age;
	vec2 flat_way = speed > 0.01 ? moving.xy / speed : vec2(0.0, 1.0);
	vec2 way = mix(vec2(cos(turn), sin(turn)), flat_way, sideways);
	along = vec3(way / max(length(way), 0.001), 0.0);
	beside = vec3(-along.y, along.x, 0.0);

	float away = -center.z;
	// The drops of a card move apart, which makes the picture larger and what is in it smaller.
	float grown = size * mix(1.0, 0.6 + 1.7 * f.share, card);
	float width = grown;
	float opacity = 1.0;
	float haze = 0.0;
	float gone = 0.0;
	float length_;
	if (card > 0.5) {
		length_ = width * mix(1.15, mix(2.0, 1.7, water), sideways) + speed * 0.003;
		float covers = length_ / max(away, 0.01);
		opacity = smoothstep(0.0, 0.04, f.share) * smoothstep(1.0, 0.45, f.share) * smoothstep(0.75, 0.30, covers) * smoothstep(1.0, 2.6, away);
		// Haze is what makes a cloud look like dust.
		haze = mix(1.05, 0.10, water) * (1.0 - f.share) * (1.0 - f.share);
		gone = 0.10 + 0.55 * f.share;
	} else {
		// A drop thinner than a pixel is a pixel that is partly covered.
		width = max(width, 0.9 * pixel * away);
		opacity = min(grown * grown / (width * width) * 1.4, 1.0) * smoothstep(1.6, 3.8, away);
		length_ = width * 1.15 + min(speed * mix(0.0016, 0.0012, water), grown * mix(2.2, 1.6, water));
	}
	VERTEX = f.alive && opacity > 0.02 ? center + along * (UV.x * 2.0 - 1.0) * length_ + beside * (UV.y * 2.0 - 1.0) * width : vec3(0.0, 0.0, 10.0);
	tint = COLOR;
	piece = vec4(card, gone, haze, opacity);
	sun = sun_light * sun_past_truck(f.position);
	float number = floor(seed * 16.0);
	cell = vec2(mod(number, 4.0), floor(number / 4.0));
	thickness = mix(0.02, 0.35 * size, card);
}

void fragment() {
	vec2 p = UV * 2.0 - 1.0;
	float solid;  // coverage by drops that can be seen
	float haze = 0.0;
	vec2 bulge;
	if (piece.x > 0.5) {
		vec4 mud = texture(torn_mud, (cell + vec2(UV.x, 1.0 - UV.y)) / 4.0);
		solid = smoothstep(piece.y, piece.y + 0.16, mud.r);
		haze = mud.a * piece.z;
		bulge = (mud.gb * 2.0 - 1.0) * solid;
	} else {
		float reach = p.x * p.x + p.y * p.y * (1.0 - 0.6 * min(p.x, 0.0));
		solid = smoothstep(1.0, 0.55, reach);
		bulge = p;
	}
	float alpha = (1.0 - (1.0 - solid) * (1.0 - haze)) * piece.w;
	if (alpha < 0.004) {
		discard;
	}
	vec3 normal = along * bulge.x + beside * bulge.y;
	normal.z = sqrt(max(1.0 - dot(normal.xy, normal.xy), 0.05));
	vec3 to_light = mat3(VIEW_MATRIX) * to_sun;
	vec3 to_top = VIEW_MATRIX[1].xyz;
	vec3 view = normalize(-VERTEX);
	// Wet mud in thin drops sends a part of the light on.
	float through = (0.12 + 1.8 * pow(max(dot(-view, to_light), 0.0), 4.0)) * mix(1.0, 0.45, solid);
	float shine = pow(max(dot(normal, normalize(to_light + view)), 0.0), 40.0) * solid * tint.a;
	vec3 light = sun * (0.06 + 0.62 * max(0.8 * dot(normal, to_light) + 0.2, 0.0) + through) + sky_light * (0.85 + 0.45 * dot(normal, to_top));
	// A drop is as dark as wet mud, the finest ones scatter more.
	ALBEDO = tint.rgb * light * mix(1.15, 0.80, solid) + shine * 0.16 * sun;
	if (water > 0.5) {
		// Muddy water lets the ground shine through and mirrors the sky at its edges.
		float edge = pow(1.0 - normal.z, 2.0);
		ALBEDO = mix(tint.rgb * light * 0.8, sky_light * 1.1, 0.25 + 0.6 * edge) + shine * 0.9 * sun;
		alpha *= mix(0.42, 0.85, max(edge, min(shine, 1.0)));
	}
	if (piece.x > 0.5) {
		float behind = textureLod(depth_map, SCREEN_UV, 0.0).r;
		vec4 there = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, behind, 1.0);
		alpha *= smoothstep(0.0, thickness, VERTEX.z - there.z / there.w);
	}
	ALPHA = alpha;
}
