// What is left to see of the lugs, the spokes or the bolts of a wheel that turns by a good part of their distance in one
// exposure. The axle is the x axis of the wheel.
shader_type spatial;
render_mode blend_mix, depth_draw_always, cull_disabled;

#include "mud.gdshaderinc"

uniform vec4 dirt;           // coat, wetness, dust, share of the tread that is full
uniform float depth;         // m from the tread inwards that were in the mud
uniform float radius = 0.46;
uniform sampler2D cover_map : filter_linear, repeat_disable;  // see TruckParts.cover
uniform vec2 span;           // what its columns reach over: x outwards of the lugs, else a radius
uniform float side = 1.0;    // of x that is outwards
uniform float count = 8.0;   // of equal parts around the axle
uniform bool solid = false;  // whether there is something close behind the gaps
uniform vec3 color = vec3(0.03);
uniform float metallic = 0.0;
uniform float turned = 1.0;  // rad in one exposure
uniform float shown = 1.0;
uniform float inner = 0.0;   // m, radius from which the lugs fade in over the side of the tyre
uniform float ahead = 0.0;   // rad by which the wheel is ahead of the lugs that the eye believes to follow

varying vec3 at;

const float LEFT = 0.20;  // share of the lugs that is seen at any speed

void vertex() {
	at = VERTEX;
}

// Sum of what the parts cover up to an angle, given in distances of two parts.
float covered(float place, float turn) {
	float rows = float(textureSize(cover_map, 0).y);
	float whole = floor(turn);
	float part = texture(cover_map, vec2(place, ((turn - whole) * (rows - 1.0) + 0.5) / rows)).r;
	return whole * texture(cover_map, vec2(place, 1.0)).r + part;
}

float share_between(float place, float turn, float window) {
	return clamp((covered(place, turn + 0.5 * window) - covered(place, turn - 0.5 * window)) / window, 0.0, 1.0);
}

void fragment() {
	float far = max(length(at.yz), 0.001);
	float turn = atan(at.z, at.y) / TAU * count;
	float place = ((solid ? side * at.x : far) - span.x) / (span.y - span.x);
	float share = share_between(place, turn, max(turned, 0.02) / TAU * count);
	if (solid) {
		// Without a trace of the lugs a fast tyre looks like a slick.
		share = mix(share, share_between(place, turn + ahead / TAU * count, 0.12), LEFT);
	}
	vec3 from = smeared(at, turned);
	float amount = wheel_mud(from, radius - far, dirt.x, depth);
	if (solid) {
		// The grooves are as dirty as they are full.
		amount = mix(max(amount, 0.6 * sqrt(clamp(dirt.w, 0.0, 1.0))), amount, share);
	}
	Mud mud = mud_on(from, amount, dirt.y, dirt.z * WHEEL_DUST, 0.75);
	mud = on_wheel(mud, amount, dirt.y, solid ? 1.0 : 0.0);
	mud.albedo *= mix(DRY_WHEEL, 1.0, dirt.y);
	float shade = solid ? mix(0.45, 1.10, share) : 1.0;
	ALBEDO = mix(color, mud.albedo, mud.cover) * shade;
	METALLIC = metallic * (1.0 - mud.cover);
	ROUGHNESS = mix(solid ? 0.9 : 0.5, mix(mud.roughness, 0.6, 0.5), mud.cover);
	// Past the edge of the tyre one looks through the gaps between the lugs.
	float edge = smoothstep(0.0, 0.35, abs(dot(normalize(NORMAL), VIEW)));
	ALPHA = shown * (solid ? mix(0.25, 1.0, edge) * smoothstep(inner, inner + 0.03, far) : share);
}
