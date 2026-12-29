// Paint of the placeholder truck under a clear coat. The livery and the panel gaps come from the place on the body.
shader_type spatial;

uniform vec3 main_color : source_color = vec3(0.86, 0.30, 0.04);
uniform vec3 dark_color : source_color = vec3(0.05, 0.10, 0.17);
uniform vec3 light_color : source_color = vec3(0.86, 0.84, 0.78);
uniform vec3 door;    // z of the front edge, z of the rear edge, height of the lower edge
uniform float number_at;  // z of the middle of the number

varying vec3 at;
varying vec3 facing;

void vertex() {
	at = VERTEX;
	facing = NORMAL;
}

float inside(float distance_, float pixel) {
	return smoothstep(pixel, -pixel, distance_);
}

float box(vec2 p, vec2 size) {
	vec2 d = abs(p) - size;
	return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0);
}

// Digits of seven bars; `bars` has one bit for each: top, upper right, lower right, bottom, lower left, upper left, middle.
float digit(vec2 p, int bars) {
	float d = 10.0;
	const float w = 0.034, h = 0.056, t = 0.0105;
	if ((bars & 1) != 0) d = min(d, box(p - vec2(0.0, 2.0 * h), vec2(w + t, t)));
	if ((bars & 2) != 0) d = min(d, box(p - vec2(w, h), vec2(t, h)));
	if ((bars & 4) != 0) d = min(d, box(p - vec2(w, -h), vec2(t, h)));
	if ((bars & 8) != 0) d = min(d, box(p + vec2(0.0, 2.0 * h), vec2(w + t, t)));
	if ((bars & 16) != 0) d = min(d, box(p - vec2(-w, -h), vec2(t, h)));
	if ((bars & 32) != 0) d = min(d, box(p - vec2(-w, h), vec2(t, h)));
	if ((bars & 64) != 0) d = min(d, box(p, vec2(w + t, t)));
	return d;
}

void fragment() {
	float pixel = max(length(fwidth(at)) * 0.5, 0.0005);
	float slope = at.y + 0.22 * at.z - 0.10 * sin(at.z * 1.3);
	vec3 color = mix(main_color, light_color, inside(slope - 0.225, pixel));
	color = mix(color, dark_color, inside(slope - 0.175, pixel));
	float top = smoothstep(0.55, 0.7, facing.y);
	float stripe = max(inside(abs(abs(at.x) - 0.19) - 0.065, pixel), inside(abs(abs(at.x) - 0.29) - 0.012, pixel));
	color = mix(color, light_color, stripe * top);

	float sideways = step(0.6, abs(facing.x));
	vec2 plate = vec2((number_at - at.z) * sign(at.x), at.y - 0.17);
	color = mix(color, light_color, sideways * inside(box(plate, vec2(0.17, 0.15)) - 0.03, pixel));
	plate.x -= plate.y * 0.14;
	color = mix(color, vec3(0.012), sideways * inside(min(digit(plate + vec2(0.066, 0.0), 91), digit(plate - vec2(0.066, 0.0), 7)), pixel));

	float gap = min(abs(at.z - door.x - 0.05 * at.y), abs(at.z - door.y + 0.08 * at.y));
	gap = max(gap, door.z - at.y);
	gap = min(gap, abs(at.y - door.z) + max(max(door.x - at.z, at.z - door.y), 0.0));
	gap = mix(1.0, gap, sideways);
	gap = min(gap, mix(1.0, abs(abs(at.x) - 0.62), top * step(at.z, door.x)));
	float dark = inside(gap - 0.003, max(pixel, 0.0015));

	ALBEDO = color * (1.0 - 0.92 * dark);
	METALLIC = 0.0;
	SPECULAR = 0.5;
	ROUGHNESS = mix(0.42, 0.9, dark);
	CLEARCOAT = 1.0 - dark;
	CLEARCOAT_ROUGHNESS = 0.05;
}
