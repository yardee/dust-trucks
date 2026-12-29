// Every part of a truck model but its paint. Vertex color red is baked ambient occlusion, 1 without vertex colors.
shader_type spatial;

uniform vec3 color : source_color = vec3(0.03, 0.032, 0.036);
uniform float roughness = 0.45;
uniform float metallic = 0.0;
uniform float clearcoat = 0.0;
uniform float glow = 0.0;

void fragment() {
	ALBEDO = color;
	ROUGHNESS = roughness;
	METALLIC = metallic;
	CLEARCOAT = clearcoat;
	CLEARCOAT_ROUGHNESS = 0.1;
	EMISSION = color * glow;
	AO = COLOR.r;
}
