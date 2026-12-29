// Grass, small stones and marker stakes beside the lane. They shrink with the distance until they are gone, and what
// the truck stands on lies flat.
shader_type spatial;
render_mode skip_vertex_transform, cull_disabled;

uniform int kind = 0;           // 0 grass, 1 stones, 2 stakes
uniform mat4 to_body;           // of the truck
uniform float drawn_to = 80.0;  // m
uniform sampler2D surfaces : filter_nearest, repeat_disable;  // the far map of the ground
uniform ivec2 map_origin;
uniform float map_cell = 0.8;   // m

varying vec3 color;
varying float rough;

// Angle of one pixel at the usual size of the picture. What is thinner flickers.
const float PIXEL = 0.0008;

float hash(vec3 p) {
	return fract(sin(dot(p, vec3(127.1, 311.7, 74.7))) * 43758.5453);
}

void vertex() {
	vec3 root = MODEL_MATRIX[3].xyz;
	float away = distance(root, CAMERA_POSITION_WORLD);
	float share = 1.0 - smoothstep(0.65 * drawn_to, drawn_to, away);
	vec3 place;
	vec3 normal = mat3(MODEL_MATRIX) * NORMAL;

	// Bends away from the truck and lies flat below it and where a wheel left a rut.
	vec3 local = (to_body * vec4(root, 1.0)).xyz;
	vec2 beside = vec2(abs(local.x) - 1.05, abs(local.z) - 2.4);
	float pressed = 1.0 - smoothstep(0.0, 0.5, max(beside.x, beside.y));
	vec3 aside = transpose(mat3(to_body))[0] * (local.x < 0.0 ? -1.0 : 1.0);

	if (kind == 0) {
		// VERTEX runs along the middle of a blade, NORMAL points to its side, UV holds the side and the height.
		float rut = texelFetch(surfaces, clamp(ivec2(floor(root.xz / map_cell + 0.5)) - map_origin, ivec2(0), textureSize(surfaces, 0) - 1), 0).a;
		pressed = max(pressed, smoothstep(0.05, 0.25, rut));
		float high = length(MODEL_MATRIX[1].xyz) * share;
		place = mat3(MODEL_MATRIX) * VERTEX * share;
		float sway = sin(TIME * 2.3 + root.x * 0.7 + root.z * 0.5) + 0.6 * sin(TIME * 5.1 + INSTANCE_CUSTOM.x * 6.3);
		place.xz += vec2(0.8, 0.4) * sway * 0.045 * high * UV.y * UV.y;
		float rest = 1.0 - 0.88 * pressed;
		place += aside * place.y * 0.8 * pressed;
		place.y *= rest;
		float wide = max(0.5 * UV2.x * high, 0.5 * PIXEL * away) * (1.0 - 0.85 * UV.y) * step(0.01, share);
		place += normalize(normal) * (UV.x * 2.0 - 1.0) * wide;
		// Lit like the ground it stands on, or every blade would glitter on its own.
		normal = normalize(vec3(0.0, 1.0, 0.0) + 0.35 * normalize(vec3(VERTEX.x, 0.0, VERTEX.z) + 0.001));
		vec3 straw = mix(vec3(0.46, 0.36, 0.19), vec3(0.26, 0.19, 0.095), INSTANCE_CUSTOM.y);
		color = mix(straw, vec3(0.145, 0.160, 0.055), INSTANCE_CUSTOM.z * (0.4 + 0.6 * INSTANCE_CUSTOM.x)) * mix(0.35, 1.15, UV.y);
		rough = 0.85;
	} else if (kind == 1) {
		float rough_form = 0.8 + 0.4 * hash(floor(VERTEX * 2.7 + 7.0 * INSTANCE_CUSTOM.xyz));
		place = mat3(MODEL_MATRIX) * VERTEX * rough_form * share;
		vec3 stone = mix(vec3(0.17, 0.155, 0.135), vec3(0.34, 0.32, 0.285), INSTANCE_CUSTOM.x);
		color = stone * mix(0.35, 1.0, smoothstep(-0.5, 0.5, VERTEX.y)) * (0.8 + 0.4 * rough_form - 0.2);
		rough = 0.8;
	} else {
		// A stake yields and comes back up.
		float thick = max(1.0, 0.7 * PIXEL * away / 0.018);
		place = mat3(MODEL_MATRIX) * vec3(VERTEX.x * thick, VERTEX.y, VERTEX.z * thick);
		place += aside * place.y * 1.2 * pressed;
		place.y *= 1.0 - 0.85 * pressed;
		color = COLOR.rgb;
		rough = 0.55;
	}
	VERTEX = (VIEW_MATRIX * vec4(root + place, 1.0)).xyz;
	NORMAL = normalize(mat3(VIEW_MATRIX) * normal);
}

void fragment() {
	ALBEDO = color;
	ROUGHNESS = rough;
	SPECULAR = 0.25;
	if (kind == 0) {
		NORMAL = normalize(mat3(VIEW_MATRIX) * vec3(0.0, 1.0, 0.0) * 0.6 + NORMAL);
		// Dry blades let the low sun through.
		BACKLIGHT = color * 0.8;
	}
}
