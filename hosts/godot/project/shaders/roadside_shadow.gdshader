// The shadow of a tuft of grass on level ground, a flat card that starts at its root and points away from the sun.
shader_type spatial;
render_mode skip_vertex_transform, unshaded, blend_mul, depth_draw_never, cull_disabled, shadows_disabled, fog_disabled;

uniform mat4 to_body;  // of the truck
uniform vec3 to_sun = vec3(0.0, 1.0, 0.0);  // in the world
uniform float drawn_to = 45.0;  // m

varying float dark;
varying flat float number;

void vertex() {
	vec3 root = MODEL_MATRIX[3].xyz;
	float high = length(MODEL_MATRIX[1].xyz);
	float away = distance(root, CAMERA_POSITION_WORLD);
	vec3 local = (to_body * vec4(root, 1.0)).xyz;
	vec2 beside = vec2(abs(local.x) - 1.05, abs(local.z) - 2.4);
	dark = 0.80 * (1.0 - smoothstep(0.6 * drawn_to, drawn_to, away)) * smoothstep(0.0, 0.5, max(beside.x, beside.y));
	vec2 way = -normalize(to_sun.xz);
	// Blades lean, so the shadow is wide, and only few of them reach the full height.
	float reach = 0.75 * high * length(to_sun.xz) / max(to_sun.y, 0.1);
	vec2 at = way * mix(-0.35 * high, reach, 1.0 - UV.y) + vec2(-way.y, way.x) * (UV.x - 0.5) * 1.5 * high;
	number = INSTANCE_CUSTOM.x;
	VERTEX = (VIEW_MATRIX * vec4(root + vec3(at.x, 0.01, at.y), 1.0)).xyz;
	// Towards the camera, over the small bumps of the ground.
	VERTEX *= dark > 0.01 ? 0.985 : 0.0;
}

void fragment() {
	float along = 1.0 - UV.y;
	float side = UV.x * 2.0 - 1.0;
	// The blades spread like a fan and thin out towards their tips.
	float fan = side / (0.35 + 0.65 * smoothstep(0.0, 0.7, along));
	float blades = 0.78 + 0.22 * sin(fan * 13.0 + number * 40.0) * smoothstep(0.1, 0.5, along);
	float shape = smoothstep(1.0, 0.6, abs(fan)) * smoothstep(0.0, 0.12, along) * (1.0 - smoothstep(0.45, 1.0, along));
	ALBEDO = vec3(1.0 - dark * shape * blades) + vec3(-0.02, 0.0, 0.03) * dark * shape;
}
