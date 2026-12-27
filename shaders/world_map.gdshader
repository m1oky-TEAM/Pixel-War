shader_type canvas_item;

uniform sampler2D ownership_tex : filter_nearest, repeat_disable;
uniform sampler2D regions_tex : filter_nearest, repeat_disable;
uniform sampler2D terrain_tex : filter_nearest, repeat_disable;
uniform sampler2D palette_tex : filter_nearest, repeat_disable;

uniform vec2 chunk_size_px = vec2(480.0, 480.0);
uniform vec2 chunk_origin_px = vec2(0.0, 0.0);
uniform vec2 full_map_size = vec2(3840.0, 1920.0);
uniform int hovered_country = 0;
uniform int selected_country = 0;
uniform int selected_region = 0;
uniform int map_mode = 0; // 0=Political+Relief, 1=Diplomatic, 2=Terrain, 3=Supply/Bunkers
uniform float time_sec = 0.0;

int decode_id(vec4 s) {
	return int(round(s.r * 255.0)) + int(round(s.g * 255.0)) * 256;
}

vec4 lookup_country_color(int cid) {
	if (cid <= 0 || cid >= 512) {
		return vec4(0.0);
	}
	float u = (float(cid % 256) + 0.5) / 256.0;
	float v = (float(cid / 256) + 0.5) / 2.0;
	return texture(palette_tex, vec2(u, v));
}

void fragment() {
	// Chunk texture includes a 1px neighbor apron on every side (tex_size = chunk_size_px + 2)
	// Sprite region_rect covers interior [1, 1 .. chunk_size_px], so UV maps strictly to interior texels!
	vec2 tex_size = chunk_size_px + vec2(2.0);
	vec2 local_px = clamp(floor(UV * tex_size), vec2(1.0), chunk_size_px);
	vec2 uv_c = (local_px + 0.5) / tex_size;
	vec2 step_uv = 1.0 / tex_size;

	vec2 global_px = chunk_origin_px + (local_px - vec2(1.0));
	vec2 terrain_uv = vec2(fract((global_px.x + 0.5) / full_map_size.x), clamp((global_px.y + 0.5) / full_map_size.y, 0.0, 1.0));

	vec4 own_c = texture(ownership_tex, uv_c);
	vec4 reg_c = texture(regions_tex, uv_c);
	vec4 ter_c = texture(terrain_tex, terrain_uv);

	int cid = decode_id(own_c);
	int rid = decode_id(reg_c);
	float cap_prog = own_c.b;
	int flags = int(round(own_c.a * 255.0));

	bool has_bunker = (flags & 1) != 0;
	bool has_aa = (flags & 2) != 0;
	bool has_fallout = (flags & 4) != 0;
	bool is_encircled = (flags & 8) != 0;
	float fallout_i = float((flags >> 4) & 15) / 15.0;
	if (has_fallout && fallout_i < 0.05) {
		fallout_i = 0.55;
	}

	int cid_l = decode_id(texture(ownership_tex, uv_c - vec2(step_uv.x, 0.0)));
	int cid_r = decode_id(texture(ownership_tex, uv_c + vec2(step_uv.x, 0.0)));
	int cid_u = decode_id(texture(ownership_tex, uv_c - vec2(0.0, step_uv.y)));
	int cid_d = decode_id(texture(ownership_tex, uv_c + vec2(0.0, step_uv.y)));

	int rid_r = decode_id(texture(regions_tex, uv_c + vec2(step_uv.x, 0.0)));
	int rid_d = decode_id(texture(regions_tex, uv_c + vec2(0.0, step_uv.y)));

	if (cid == 0) {
		// Fine high-res ocean bathymetry + subtle coastline halo + tactical grid
		vec3 water = ter_c.rgb;
		bool near_coast = (cid_l > 0 || cid_r > 0 || cid_u > 0 || cid_d > 0);
		if (near_coast) {
			water = mix(water, vec3(0.24, 0.45, 0.64), 0.50);
		}
		float grid_step = (full_map_size.x >= 2048.0) ? 128.0 : 64.0;
		float gx = step(0.992, fract(global_px.x / grid_step));
		float gy = step(0.992, fract(global_px.y / grid_step));
		water += vec3(0.035, 0.07, 0.11) * max(gx, gy);
		if (has_fallout) {
			float f_grain = fract(sin(dot(floor(global_px * 0.5), vec2(12.9898, 78.233))) * 43758.5453);
			float f_hatch = step(0.68, fract((global_px.x - global_px.y) * 0.18));
			vec3 f_col = mix(vec3(0.32, 0.35, 0.22), vec3(0.46, 0.42, 0.22), fallout_i);
			water = mix(water, f_col, clamp(fallout_i * (0.34 + 0.14 * f_hatch + 0.08 * f_grain), 0.08, 0.52));
		}
		COLOR = vec4(water, 1.0);
	} else {
		vec4 pal = lookup_country_color(cid);
		vec3 nat_col = pal.rgb;
		int rel_code = int(round(pal.a * 255.0)); // 230=player, 200=ally, 128=enemy_war, 255=neutral

		vec3 base_col;
		if (map_mode == 1) {
			if (rel_code == 230) base_col = vec3(0.16, 0.72, 0.42);
			else if (rel_code == 200) base_col = vec3(0.22, 0.55, 0.92);
			else if (rel_code == 128) base_col = vec3(0.86, 0.20, 0.24);
			else base_col = vec3(0.28, 0.32, 0.38);
			base_col = mix(ter_c.rgb * 0.72, base_col, 0.72);
		} else if (map_mode == 2) {
			base_col = mix(ter_c.rgb, nat_col, 0.22);
		} else if (map_mode == 3) {
			base_col = is_encircled ? vec3(0.85, 0.20, 0.18) : vec3(0.16, 0.52, 0.34);
			if (has_bunker) base_col = mix(base_col, vec3(0.55, 0.68, 0.85), 0.45);
			if (has_aa) base_col = mix(base_col, vec3(0.25, 0.82, 0.92), 0.35);
		} else {
			// Crisp high-res political + terrain relief blend
			base_col = mix(ter_c.rgb, nat_col, 0.64);
		}

		bool is_nat_border = (cid != cid_l || cid != cid_r || cid != cid_u || cid != cid_d);
		bool is_coast = (cid_l == 0 || cid_r == 0 || cid_u == 0 || cid_d == 0);
		bool is_reg_border = (rid != rid_r || rid != rid_d) && !is_nat_border;

		if (cid == selected_country) {
			base_col = mix(base_col, vec3(1.0, 0.96, 0.78), 0.15);
		}
		if (rid == selected_region && selected_region > 0) {
			base_col = mix(base_col, vec3(0.55, 0.88, 1.0), 0.22);
		}
		if (cid == hovered_country) {
			base_col = mix(base_col, vec3(1.0), 0.12);
		}

		// Clean subtle internal oblast/republic dashed border
		if (is_reg_border && mod(global_px.x + global_px.y, 3.0) < 1.5) {
			base_col = mix(base_col, vec3(0.06, 0.08, 0.12), 0.36);
		}

		// Real-time Lasso active capture animated diagonal stripes
		if (cap_prog > 0.02) {
			float stripe = step(0.5, fract((global_px.x + global_px.y - TIME * 18.0) * 0.14));
			vec3 cap_col = mix(vec3(0.95, 0.32, 0.18), vec3(1.0, 0.85, 0.25), cap_prog);
			base_col = mix(base_col, cap_col, 0.35 + stripe * 0.42 * cap_prog);
		}

		// Encircled pocket warning hatch
		if (is_encircled) {
			float pulse = 0.5 + 0.5 * sin(TIME * 6.0);
			float hatch = step(0.5, fract((global_px.x - global_px.y) * 0.20));
			base_col = mix(base_col, vec3(0.95, 0.18, 0.14), (0.16 + 0.18 * pulse) * hatch);
		}

		// Fortifications dot pattern
		if (has_bunker && mod(global_px.x, 6.0) < 1.0 && mod(global_px.y, 6.0) < 1.0) {
			base_col = mix(base_col, vec3(0.75, 0.85, 0.95), 0.52);
		}

		// Nuclear fallout contamination zone: restrained ashen-ochre / dusty olive-hazard haze with tactical hatch & grain (NO acid neon!)
		if (has_fallout) {
			float f_grain = fract(sin(dot(floor(global_px), vec2(12.9898, 78.233))) * 43758.5453);
			float f_hatch = step(0.66, fract((global_px.x - global_px.y) * 0.16));
			float f_breathe = 0.92 + 0.08 * sin(TIME * 1.8 + global_px.x * 0.05 + global_px.y * 0.04);
			vec3 outer_plume = vec3(0.36, 0.38, 0.23); // Dusty swamp-olive plume
			vec3 hot_core = vec3(0.56, 0.44, 0.20);    // Scorched ashen-ochre epicenter
			vec3 rad_col = mix(outer_plume, hot_core, smoothstep(0.45, 0.95, fallout_i));
			rad_col = mix(rad_col, vec3(0.22, 0.21, 0.18), (1.0 - f_grain) * 0.18 * fallout_i);
			float blend = clamp((0.20 + 0.44 * fallout_i + 0.12 * f_hatch * fallout_i) * f_breathe, 0.14, 0.68);
			base_col = mix(base_col, rad_col, blend);
		}

		if (is_nat_border) {
			if (rel_code == 128 && !is_coast) {
				// Animated crimson war frontline border (clean global war visibility without arrow clutter)
				float pulse = 0.65 + 0.35 * sin(TIME * 7.0);
				base_col = mix(vec3(0.10, 0.04, 0.06), vec3(0.98, 0.22, 0.22), pulse);
			} else if (cid == selected_country || cid == hovered_country) {
				base_col = mix(vec3(0.05, 0.07, 0.10), vec3(0.98, 0.86, 0.38), 0.72);
			} else {
				base_col = mix(vec3(0.05, 0.07, 0.10), nat_col * 0.40, 0.34);
			}
		}

		COLOR = vec4(base_col, 1.0);
	}
}
