// What is left to see of the spokes or the lugs of a wheel that turns by a good part of their distance in one exposure.
// The axle is the x axis of the wheel.
shader_type spatial;
render_mode blend_mix, depth_draw_always, cull_disabled;

#include "mud.gdshaderinc"

uniform vec4 dirt;           // coat, wetness, dust, share of the tread that is full
uniform float count = 8.0;   // of equal parts around the axle
uniform float thick = 0.045; // m, of a part along the turn
uniform bool solid = false;  // whether there is something close behind the gaps
uniform vec3 color = vec3(0.03);
uniform float metallic = 0.0;
uniform float turned = 1.0;  // rad in one exposure
uniform float shown = 1.0;
uniform float inner = 0.0;   // m, radius from which the lugs fade in over the side of the tyre
uniform float ahead = 0.0;   // rad by which the wheel is ahead of the lugs that the eye believes to follow

varying vec3 at;

const float LEFT = 0.45;  // share of the pattern that is seen at any speed

void vertex() {
	at = VERTEX;
}

// Angle that the parts cover from 0 to `angle`.
float covered(float angle, float period, float half_part) {
	float whole = floor(angle / period + 0.5);
	return whole * 2.0 * half_part + clamp(angle - whole * period, -half_part, half_part);
}

void fragment() {
	float far = max(length(at.yz), 0.001);
	float angle = atan(at.z, at.y);
	float half_part = asin(clamp(0.5 * thick / far, 0.0, 1.0));
	float window = max(turned, 0.02);
	float period = TAU / count;
	float share = clamp((covered(angle + 0.5 * window, period, half_part) - covered(angle - 0.5 * window, period, half_part)) / window, 0.0, 1.0);
	if (solid) {
		// Without a trace of the lugs a fast tyre looks like a slick.
		float lug = abs(fract((angle + ahead) / period + 0.5) - 0.5) * period / half_part;
		share = mix(share, 1.0 - smoothstep(0.7, 1.5, lug), LEFT);
		// The groove in the middle and the one before the shoulders run around the tyre and stay visible.
		share *= smoothstep(0.004, 0.022, abs(at.x)) * (1.0 - 0.6 * smoothstep(0.010, 0.0, abs(abs(at.x) - 0.120)));
	}
	// The lugs carry little mud on top, the grooves between them are as dirty as they are full.
	float amount = solid ? 0.35 * dirt.x + 0.6 * sqrt(clamp(dirt.w, 0.0, 1.0)) : 0.6 * dirt.x;
	Mud mud = mud_on(smeared(at, turned), amount, dirt.y, dirt.z * WHEEL_DUST, 0.75);
	mud.albedo *= mix(DRY_WHEEL, 1.0, dirt.y);
	vec3 bare = solid ? color * mix(0.35, 1.2, share) : color;
	ALBEDO = mix(bare, mud.albedo * (solid ? mix(0.40, 1.10, share) : 1.0), mud.cover);
	METALLIC = metallic * (1.0 - mud.cover);
	ROUGHNESS = mix(solid ? 0.9 : 0.5, mix(mud.roughness, 0.6, 0.5), mud.cover);
	// Past the edge of the tyre one looks through the gaps between the lugs.
	float edge = smoothstep(0.0, 0.35, abs(dot(normalize(NORMAL), VIEW)));
	ALPHA = shown * (solid ? mix(0.25, 1.0, edge) * smoothstep(inner, inner + 0.03, far) : share);
}
