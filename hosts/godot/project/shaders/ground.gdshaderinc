// The surface of the ground, shared by the near tiles and the far mesh so that they meet without an edge.

#include "soil.gdshaderinc"

// The far map as it was before anybody drove. Borders of materials follow the lines of the map only in the
// simulation; the picture bends and frays them, which it can do only where it knows both sides.
uniform sampler2D untouched : filter_linear, repeat_disable;
uniform ivec2 map_origin;
uniform float map_cell = 0.8;
// Wetness that the materials have in the world file. Only the difference from it comes from driving.
uniform vec4 usual_wetness = vec4(0.23, 1.0, 0.51, 0.17);

// How far the ground passes the camera in one exposure, in metres. Zero switches the smear off.
uniform vec3 smear = vec3(0.0);

// Place in the map in cells, measured from the middle of the first sample.
vec2 map_place(vec2 at) {
	return clamp(at / map_cell - vec2(map_origin), vec2(0.0), vec2(textureSize(untouched, 0) - 1) - 0.001);
}

vec4 untouched_kind(vec2 at) {
	vec2 place = map_place(at);
	ivec2 cell = ivec2(place);
	vec2 f = place - vec2(cell);
	vec4 found = vec4(texelFetch(untouched, cell, 0).r, texelFetch(untouched, cell + ivec2(1, 0), 0).r,
			texelFetch(untouched, cell + ivec2(0, 1), 0).r, texelFetch(untouched, cell + ivec2(1, 1), 0).r) * 255.0;
	if (all(lessThan(abs(found - found.x), vec4(0.5)))) {
		return soil_kind(found.x);
	}
	return soil_kind(found.x) * (1.0 - f.x) * (1.0 - f.y) + soil_kind(found.y) * f.x * (1.0 - f.y)
			+ soil_kind(found.z) * (1.0 - f.x) * f.y + soil_kind(found.w) * f.x * f.y;
}

// Mud that a tyre pressed aside: soft bulges, and streaks along the way it went. Seen from the side of the wall.
void wall_relief(vec3 at, vec3 face, vec3 dx, vec3 dy, out vec3 slope, out vec2 shape) {
	bool across = abs(face.x) > abs(face.z);
	vec2 spot = across ? at.zy : at.xy;
	vec2 sx = across ? dx.zy : dx.xy;
	vec2 sy = across ? dy.zy : dy.xy;
	const vec2 BULGES = vec2(0.45, 0.8);
	const vec2 STREAKS = vec2(0.5, 3.6);
	vec4 bulge = textureGrad(soil_noise, spot * BULGES, sx * BULGES, sy * BULGES);
	vec4 streak = textureGrad(soil_noise, spot * STREAKS + 0.37, sx * STREAKS, sy * STREAKS);
	vec2 bent = 2.6 * (bulge.rg - 0.5) + vec2(0.4, 1.5) * (streak.rg - 0.5);
	slope = across ? vec3(0.0, bent.y, bent.x) : vec3(bent.x, bent.y, 0.0);
	shape = vec2(0.15 + 0.7 * mix(bulge.b, streak.b, 0.5), mix(bulge.a, streak.a, 0.6));
}

// `amounts` holds wetness, compaction and depth of the rut. `strange` is the share of soil that was brought here
// from another material, whose shares are `kind`.
void ground_surface(vec3 at, vec3 normal, vec4 kind, float strange, vec3 amounts,
		out vec3 albedo, out float roughness, out float occlusion, out vec3 bent) {
	vec3 dx = dFdx(at);
	vec3 dy = dFdy(at);
	float pixel = min(length(dx), length(dy));
	// On the crest of a wall the normal of the corners points up although both sides fall steeply.
	vec3 face = cross(dx, dy);
	float flat_top = abs(face.y) / max(length(face), 1e-9);
	face = normalize(normal + 1.8 * face * sign(dot(face, normal)) / max(length(face), 1e-9));
	// A pixel sees everything that passes it. Making its footprint longer lets the filter of the textures blur the ground
	// along the way and leaves the shapes and the truck sharp.
	vec2 along = vec2(dot(dx, smear), dot(dy, smear));
	float moving = length(along);
	if (moving > 1e-9) {
		dx += smear * along.x / moving;
		dy += smear * along.y / moving;
	}
	vec4 patches = texture(soil_noise, at.xz / 11.0);
	vec4 regions = texture(soil_noise, TURNED * at.xz / 83.0);

	vec2 frayed = at.xz + 2.6 * (patches.ba - 0.5) + 2.0 * (regions.ba - 0.5);
	vec4 shares = mix(untouched_kind(frayed), kind, strange);
	float firm = texture(untouched, (map_place(frayed) + 0.5) / vec2(textureSize(untouched, 0))).b;
	float lane = smoothstep(0.3, 0.6, firm) * (1.0 - smoothstep(0.78, 0.95, firm));
	float wild = 1.0 - lane;

	float level = smoothstep(0.90, 0.985, min(normal.y, face.y));
	// The upper edge breaks off here and there, although the corners of the mesh stand in a row.
	float broken = texture(soil_noise, at.xz / 1.3).b - 0.5;
	float cut = 1.0 - smoothstep(0.72, 0.95, face.y + 0.5 * broken * (1.0 - smoothstep(0.95, 0.995, face.y)));
	// The row of the mesh between the wall and the level ground would shine as one straight line.
	float lip = max(smoothstep(0.0, 0.5, cut) * smoothstep(0.15, 0.6, face.y),
			smoothstep(0.985, 0.90, normal.y + 0.1 * broken) * smoothstep(0.6, 0.9, flat_top));
	float rut = amounts.z;
	float packed = amounts.y;

	float shift = 9.0 * patches.a;

	// Relief of every material here, then the one that stands highest wins, so stones stick out of the mud.
	vec3 slopes[4];
	vec2 shapes[4];
	vec4 rank = vec4(-1.0);
	for (int i = 0; i < 4; i++) {
		if (shares[i] < 0.01) {
			continue;
		}
		soil_relief(i, at, face, dx, dy, shift, slopes[i], shapes[i]);
		rank[i] = shares[i] + 0.6 * shapes[i].x * smoothstep(0.0, 0.2, shares[i]);
	}
	vec4 won = max(rank - max(max(rank.x, rank.y), max(rank.z, rank.w)) + 0.12, 0.0) * step(0.01, shares);
	won /= won.x + won.y + won.z + won.w;

	vec3 slope = vec3(0.0);
	vec2 shape = vec2(0.0);
	albedo = vec3(0.0);
	for (int i = 0; i < 4; i++) {
		if (won[i] <= 0.0) {
			continue;
		}
		slope += won[i] * slopes[i];
		shape += won[i] * shapes[i];
		albedo += won[i] * soil_dry_color(i, shapes[i]);
	}
	float mud = won.y + won.z;

	// Moss and earth cover the stones where nobody drives.
	float weeds = won.w * wild * smoothstep(0.53, 0.64, 0.5 * regions.b + 0.4 * patches.b + 0.2 * shape.x)
			* (1.0 - smoothstep(0.05, 0.3, amounts.z));
	if (weeds > 0.01) {
		vec3 moss_slope;
		vec2 moss;
		soil_relief(1, at * 1.7, face, dx * 1.7, dy * 1.7, shift, moss_slope, moss);
		slope = mix(slope, moss_slope * 0.8, weeds);
		shape = mix(shape, moss, weeds);
		vec3 green = mix(vec3(0.085, 0.066, 0.038), vec3(0.080, 0.084, 0.036), smoothstep(0.3, 0.65, patches.a + 0.3 * (moss.x - 0.5)));
		albedo = mix(albedo, green * (0.4 + 1.2 * moss.y), weeds);
	}

	// Wheels press the lumps flat. A wall is smeared by the tyre; the wrinkles of level mud would make it look like foil.
	float strength = mix(1.0, 0.35, smoothstep(0.3, 1.0, packed) * (1.0 - won.w)) * mix(1.0, 0.22, cut * mud);
	strength *= mix(1.0, 0.45, won.w * lane);
	slope *= strength;
	if (cut * mud > 0.02) {
		vec3 smeared_slope;
		vec2 smeared;
		wall_relief(at, face, dx, dy, smeared_slope, smeared);
		slope += cut * mud * smeared_slope;
		shape = mix(shape, smeared, 0.75 * cut * mud);
	}

	// The same shapes again, five times larger: they carry the picture where the small ones are finer than a pixel.
	vec2 wide = TURNED * at.xz / 5.3 / DETAIL_TILE;
	vec4 lumps = texture(soil_detail, vec3(wide, 1.0));
	vec2 wide_slope = (lumps.rg - 0.5) * DETAIL_SLOPE * TURNED;
	slope += vec3(wide_slope.x, 0.0, wide_slope.y) * level * dot(won, vec4(0.12, 0.45, 0.4, 0.16));
	vec2 patch_slope = (patches.rg - 0.5) * dot(won, vec4(0.9, 0.7, 0.7, 0.35));
	slope += vec3(patch_slope.x, 0.0, patch_slope.y) * level;

	albedo *= mix(0.55, 1.12, smoothstep(0.0, 0.7, shape.x));
	albedo *= (0.72 + 0.56 * lumps.b) * (0.7 + 0.6 * patches.a) * (0.72 + 0.56 * regions.a);
	albedo *= mix(1.0, 0.72, max(0.6 * rut, cut) * mud) * mix(1.0, 0.55, lip * mud);

	// Fine earth is packed between the stones of the lane; those that wheels threw out lie bare along its edge.
	float stones = won.w;
	float edge = smoothstep(0.24, 0.32, firm) * (1.0 - smoothstep(0.36, 0.52, firm));
	albedo = mix(albedo, vec3(0.080, 0.060, 0.042) * (0.6 + 0.8 * lumps.b), 0.55 * stones * lane);
	albedo *= 1.0 + stones * (0.15 * wild + 0.5 * edge);

	// It has rained: gravel is damp in patches although the simulation counts it as dry.
	float damp = stones * (0.55 + 0.25 * lane) * smoothstep(0.62, 0.38, patches.b);
	float filling = dot(won, PUDDLES) * mix(1.0, lane, stones);
	float hollow = 0.45 * patches.b + 0.25 * regions.b + 0.2 * lumps.b + 0.1 * shape.x;
	damp = max(damp, 0.9 * stones * smoothstep(-0.07, -0.01, filling - hollow));
	float usual = dot(won, usual_wetness);
	float wetness = clamp(usual + amounts.x - dot(kind, usual_wetness), 0.0, 1.0);
	float wet = max(smoothstep(0.28, 0.92, wetness), damp);
	soil_wet(wet, shape, albedo, roughness);
	// A tyre leaves a smooth skin that shines in one piece.
	roughness = mix(roughness, 0.22 + 0.12 * lumps.b, mud * wet * smoothstep(0.15, 0.6, max(packed, rut)) * level);
	roughness = mix(roughness, mix(0.62, 0.36, smoothstep(0.35, 0.65, shape.x)), cut * mud * wet);
	roughness = mix(roughness, 0.9, 0.9 * lip * mud);
	roughness = mix(roughness, 0.95, weeds);

	// Standing water, in the hollows of the picture. The simulation gives none.
	filling += 0.13 * mud * smoothstep(0.25, 0.8, rut) * wet;
	float water = smoothstep(0.0, 0.035, filling - hollow) * level * smoothstep(0.3, 0.8, max(wetness, stones));

	// What is finer than a pixel no longer bends the light in the picture, so it has to blur it.
	float lost = smoothstep(0.004, 0.05, pixel);
	roughness = mix(roughness, max(roughness, mix(0.5, 0.8, stones)), lost);
	albedo = mix(albedo, mix(albedo * 0.45, vec3(0.062, 0.047, 0.033), 0.6), water);
	roughness = mix(roughness, mix(0.045, 0.16, lost), water);
	slope *= 1.0 - 0.97 * water;

	occlusion = mix(mix(0.45, 1.0, smoothstep(0.0, 0.55, shape.x)), 1.0, max(water, 0.5 * lost)) * (1.0 - 0.35 * rut);
	bent = soil_bend(normalize(mix(normal, vec3(0.0, 1.0, 0.0), 0.9 * water)), slope);
}
