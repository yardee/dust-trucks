shader_type spatial;

#include "soil.gdshaderinc"

varying vec3 at;
varying vec3 up;
varying float above;

void vertex() {
	at = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	up = normalize(MODEL_NORMAL_MATRIX * NORMAL);
	above = at.y;
}

void fragment() {
	vec3 normal = normalize(up);
	vec3 dx = dFdx(at);
	vec3 dy = dFdy(at);
	vec3 slope;
	vec3 wide_slope;
	vec2 shape;
	vec2 wide;
	soil_relief(2, at, normal, dx, dy, 0.0, slope, shape);
	soil_relief(2, at.zyx * 0.31, normal.zyx, dx.zyx * 0.31, dy.zyx * 0.31, 0.0, wide_slope, wide);
	vec4 patches = texture(soil_noise, at.xz / 1.7);
	ALBEDO = mix(vec3(0.17, 0.165, 0.155), vec3(0.31, 0.30, 0.28), shape.y) * (0.6 + 0.8 * wide.x) * (0.6 + 0.8 * patches.a);
	// Splashed earth up to a hand above the ground.
	float dirt = smoothstep(0.16, 0.0, above + 0.12 * (patches.b - 0.5));
	ALBEDO = mix(ALBEDO, soil_dry_color(1, shape) * 0.8, 0.85 * dirt);
	ROUGHNESS = mix(0.55, 0.85, shape.x);
	AO = mix(0.5, 1.0, wide.x) * smoothstep(-0.05, 0.12, above + 0.05);
	NORMAL = normalize((VIEW_MATRIX * vec4(soil_bend(normal, slope * 0.8 + wide_slope.zyx * 0.9), 0.0)).xyz);
}
