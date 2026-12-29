// What the four kinds of soil look like. Shared by the ground, the clods and the rocks.
// `kind` holds the shares of sand, wet mud, firm mud and gravel. The textures come from tools/make_soil_textures.py:
// red and green are slopes, blue is height, alpha is a shade.

uniform sampler2DArray soil_detail : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D soil_noise : filter_linear_mipmap_anisotropic, repeat_enable;

const float DETAIL_TILE = 1.6;  // m
const float DETAIL_SLOPE = 3.0;
const vec4 PUDDLES = vec4(0.0, 0.42, 0.34, 0.33);
const mat2 TURNED = mat2(vec2(0.788, 0.616), vec2(-0.616, 0.788));

vec4 soil_kind(float material) {
	return vec4(material < 0.5 ? 1.0 : 0.0, material > 0.5 && material < 1.5 ? 1.0 : 0.0,
			material > 1.5 && material < 2.5 ? 1.0 : 0.0, material > 2.5 ? 1.0 : 0.0);
}

vec4 soil_sample(int layer, vec2 at, vec2 dx, vec2 dy, float shift) {
	float low = floor(shift);
	float share = smoothstep(0.35, 0.65, shift - low);
	vec4 t = vec4(0.0);
	if (share < 1.0) {
		t += (1.0 - share) * textureGrad(soil_detail, vec3(at + low * vec2(0.37, 0.73), float(layer)), dx, dy);
	}
	if (share > 0.0) {
		t += share * textureGrad(soil_detail, vec3(at + (low + 1.0) * vec2(0.37, 0.73), float(layer)), dx, dy);
	}
	return t;
}

// Slope of the relief in the axes of the world, seen from above on level ground and from the side on walls, so that
// nothing is stretched. `shape` is its height and shade. A `shift` that wanders from place to place, by a few units,
// shows other parts of the texture and so hides that it repeats.
void soil_relief(int layer, vec3 at, vec3 normal, vec3 dx, vec3 dy, float shift, out vec3 slope, out vec2 shape) {
	at /= DETAIL_TILE;
	dx /= DETAIL_TILE;
	dy /= DETAIL_TILE;
	float top = smoothstep(0.62, 0.86, abs(normal.y));
	slope = vec3(0.0);
	shape = vec2(0.0);
	if (top > 0.01) {
		vec4 t = soil_sample(layer, at.xz, dx.xz, dy.xz, shift);
		slope += top * vec3(t.r - 0.5, 0.0, t.g - 0.5);
		shape += top * t.ba;
	}
	if (top < 0.99) {
		vec2 flat_normal = normal.xz * normal.xz;
		float across = smoothstep(0.3, 0.7, flat_normal.x / max(flat_normal.x + flat_normal.y, 1e-6));
		if (across > 0.01) {
			vec4 t = textureGrad(soil_detail, vec3(at.zy, float(layer)), dx.zy, dy.zy);
			slope += (1.0 - top) * across * vec3(0.0, t.g - 0.5, t.r - 0.5);
			shape += (1.0 - top) * across * t.ba;
		}
		if (across < 0.99) {
			vec4 t = textureGrad(soil_detail, vec3(at.xy, float(layer)), dx.xy, dy.xy);
			slope += (1.0 - top) * (1.0 - across) * vec3(t.r - 0.5, t.g - 0.5, 0.0);
			shape += (1.0 - top) * (1.0 - across) * t.ba;
		}
	}
	slope *= DETAIL_SLOPE;
}

vec3 soil_bend(vec3 normal, vec3 slope) {
	return normalize(normal - slope + dot(slope, normal) * normal);
}

vec3 soil_dry_color(int layer, vec2 shape) {
	switch (layer) {
		case 0:
			return vec3(0.44, 0.31, 0.17) * (0.62 + 0.76 * shape.y);
		case 1:
			return vec3(0.140, 0.097, 0.062) * (0.6 + 0.8 * shape.y);
		case 2:
			return vec3(0.200, 0.138, 0.086) * (0.6 + 0.8 * shape.y);
	}
	return mix(vec3(0.15, 0.118, 0.085), vec3(0.34, 0.325, 0.30), smoothstep(0.3, 1.0, shape.y));
}

// Water in the pores darkens soil, a film on top of it makes it shine. The film gathers in the hollows.
void soil_wet(float wet, vec2 shape, inout vec3 albedo, out float roughness) {
	albedo *= mix(vec3(1.0), vec3(0.50, 0.46, 0.42), wet);
	roughness = mix(0.96, mix(0.24, 0.50, shape.x), wet * wet);
}
