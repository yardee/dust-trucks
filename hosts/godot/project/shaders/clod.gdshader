shader_type spatial;
render_mode skip_vertex_transform;

#include "soil.gdshaderinc"

uniform bool flying = true;  // or lying on the ground

varying flat vec4 lump;
varying vec3 at;   // m, in the axes of the lump
varying vec3 up;   // in the same axes
varying flat float slick;  // 1 for wet mud

// m; a lump closer to the camera would fill the picture and look like a boulder.
const float GONE = 1.6;
const float WHOLE = 4.8;
const vec3 SKY = vec3(0.42, 0.47, 0.52);

vec3 any_direction(float seed) {
	return normalize(fract(sin(seed * vec3(127.1, 311.7, 74.7)) * 43758.5453) - 0.5 + 1e-4);
}

// Distance from the middle to the surface of a few balls pressed into each other and torn at the edges.
vec3 lump_point(vec3 to, float seed) {
	float far = 0.62;
	for (int i = 0; i < 4; i++) {
		vec3 middle = any_direction(seed + float(i) * 0.37) * 0.52;
		float size = 0.30 + 0.32 * fract(seed * 17.0 + float(i) * 0.618);
		float along = dot(to, middle);
		float inside = along * along - dot(middle, middle) + size * size;
		if (inside > 0.0) {
			far = max(far, along + sqrt(inside));
		}
	}
	vec3 bend = sin(to.yzx * 5.0 + seed * 60.0) + 0.5 * sin(to.zxy * 11.0 + seed * 90.0);
	far *= 1.0 + 0.10 * (bend.x + bend.y * bend.z);
	// Soil that tears away leaves a tail.
	far *= 1.0 + 0.9 * pow(max(dot(to, any_direction(seed * 3.1 + 0.2)), 0.0), 9.0) * step(0.45, fract(seed * 11.0));
	// Some are flat flakes, some are strings.
	float form = fract(seed * 5.3);
	vec3 stretch = form < 0.4 ? vec3(1.12, 0.72, 1.05) : (form < 0.55 ? vec3(0.75, 0.80, 1.4) : vec3(1.0, 0.92, 1.05));
	return to * far * stretch;
}

void vertex() {
	lump = INSTANCE_CUSTOM;
	if (length(MODEL_MATRIX[0].xyz) == 0.0) {
		// An empty place or the first picture of a lump. The motion of the next one starts here.
		VERTEX = (VIEW_MATRIX * vec4(MODEL_MATRIX[3].xyz, 1.0)).xyz;
		NORMAL = vec3(0.0, 0.0, 1.0);
	} else {
		vec3 to = normalize(VERTEX);
		vec3 side = normalize(cross(to, abs(to.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)));
		vec3 other = cross(side, to);
		const float STEP = 0.12;
		VERTEX = lump_point(to, lump.z);
		vec3 along = lump_point(normalize(to + STEP * side), lump.z) - lump_point(normalize(to - STEP * side), lump.z);
		vec3 across = lump_point(normalize(to + STEP * other), lump.z) - lump_point(normalize(to - STEP * other), lump.z);
		NORMAL = normalize(cross(across, along));
		NORMAL *= sign(dot(NORMAL, to));
		up = NORMAL;
		slick = lump.x > 0.5 && lump.x < 2.5 ? smoothstep(0.3, 0.8, lump.y) : 0.0;
		at = VERTEX * length(MODEL_MATRIX[0].xyz) + lump.z * vec3(3.1, 7.7, 5.3);

		// Wet mud is drawn out along its way through the picture; a lump that gets longer gets thinner.
		mat3 turn = mat3(MODEL_MATRIX);
		float radius = length(turn[0]);
		float speed = length(COLOR.rgb);
		vec3 way = speed > 0.1 ? COLOR.rgb / speed : vec3(0.0, 1.0, 0.0);
		float longer = 1.0 + min(speed * 0.003 / radius, 0.25 + 0.9 * fract(lump.z * 23.0)) * slick;
		float thinner = 1.0 / sqrt(longer);
		vec3 place = turn * VERTEX;
		float ahead = dot(place, way);
		// Blunt in front and pointed behind.
		float taper = mix(1.0, clamp(1.0 + 0.35 * ahead / radius, 0.45, 1.3), smoothstep(1.0, 3.0, longer));
		place = way * ahead * longer + (place - way * ahead) * thinner * taper;
		vec3 bent = turn * NORMAL / radius;
		float along_way = dot(bent, way);
		bent = way * along_way / longer + (bent - way * along_way) / thinner;
		float away = distance(MODEL_MATRIX[3].xyz, CAMERA_POSITION_WORLD);
		place *= flying ? smoothstep(GONE, WHOLE, away) : smoothstep(24.0, 16.0, away);
		VERTEX = (VIEW_MATRIX * vec4(place + MODEL_MATRIX[3].xyz, 1.0)).xyz;
		NORMAL = normalize(mat3(VIEW_MATRIX) * bent);
	}
}

void fragment() {
	// Gravel flies as crumbs of the earth between its stones.
	int layer = min(int(lump.x + 0.5), 2);
	float wet = smoothstep(0.28, 0.92, lump.y);
	vec3 normal = normalize(up);
	vec3 slope;
	vec2 shape;
	soil_relief(1, at * 2.4, normal, dFdx(at) * 2.4, dFdy(at) * 2.4, 0.0, slope, shape);
	vec3 fine_slope;
	vec2 fine;
	soil_relief(1, at * 7.0, normal, dFdx(at) * 7.0, dFdy(at) * 7.0, 0.0, fine_slope, fine);
	// Wet mud is a smooth lump and not a stone with grain.
	slope = (0.8 * slope + 0.6 * fine_slope) * mix(1.0, 0.45, slick);
	shape = mix(0.5 * (shape + fine), vec2(0.5), 0.6 * slick);
	ALBEDO = soil_dry_color(layer, mix(vec2(0.5), shape, 0.5)) * mix(0.7, 1.05, shape.x);
	soil_wet(wet, shape, ALBEDO, ROUGHNESS);
	// The lowest reflection of water; a lump in the air mirrors the whole bright sky.
	SPECULAR = 0.3;
	ROUGHNESS = max(ROUGHNESS, 0.36);
	AO = mix(0.45, 1.0, shape.x);
	// The sky lights it from every side and the bright ground from below.
	EMISSION = flying ? ALBEDO * SKY * AO : vec3(0.0);
	vec3 turned = mat3(VIEW_MATRIX) * mat3(MODEL_MATRIX) * slope / length(MODEL_MATRIX[0].xyz);
	NORMAL = soil_bend(normalize(NORMAL), turned);
}
