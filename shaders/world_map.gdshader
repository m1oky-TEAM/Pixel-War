shader_type canvas_item;

uniform sampler2D ownership_tex : filter_nearest, repeat_disable;
uniform sampler2D regions_tex : filter_nearest, repeat_disable;
uniform sampler2D terrain_tex : filter_nearest, repeat_disable;
uniform sampler2D palette_tex : filter_nearest, repeat_disable;
uniform sampler2D relief_tex : filter_linear_mipmap, repeat_enable;
uniform sampler2D map_flag_atlas_tex : filter_linear, repeat_disable;
uniform sampler2D flag_bounds_tex : filter_nearest, repeat_disable;
uniform sampler2D flag_uv_tex : filter_nearest, repeat_disable;

uniform vec2 chunk_size_px = vec2(480.0, 480.0);
uniform vec2 chunk_origin_px = vec2(0.0, 0.0);
uniform vec2 full_map_size = vec2(5760.0, 2880.0);
uniform int hovered_country = 0;
uniform int selected_country = 0;
uniform int selected_region = 0;
uniform int map_mode = 0; // 0=Political+Relief, 1=Diplomatic, 2=Terrain, 3=Supply/Bunkers
uniform int relief_quality = 2; // 0=Off (flat), 1=Normal (normal+AO), 2=High (+wrap-safe raymarch shadows)
uniform int sea_quality = 2; // 0=Off, 1=Normal (waves+coastal foam), 2=High (+capillary shimmer & sun glints)
uniform int global_flag_fill = 0; // 0=Per-country flag toggle only, 1=All countries flag background
uniform float camera_zoom = 1.0;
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

// Wrap-by-X periodic smooth value noise (zero polka-dot lattice & zero 180 deg meridian seam!)
float sea_hash(vec2 p, float period_x) {
	p.x = mod(p.x, period_x);
	return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453123);
}

float sea_noise(vec2 p, float period_x) {
	vec2 i = floor(p);
	vec2 f = fract(p);
	vec2 u = f * f * (3.0 - 2.0 * f);
	float a = sea_hash(i, period_x);
	float b = sea_hash(i + vec2(1.0, 0.0), period_x);
	float c = sea_hash(i + vec2(0.0, 1.0), period_x);
	float d = sea_hash(i + vec2(1.0, 1.0), period_x);
	return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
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
		// Ocean bathymetry + wrap-safe procedural waves, coastal surf foam & subtle sun shimmer
		vec3 water = ter_c.rgb;
		bool near_coast = (cid_l > 0 || cid_r > 0 || cid_u > 0 || cid_d > 0);
		if (near_coast) {
			water = mix(water, vec3(0.24, 0.45, 0.64), 0.50);
		}
		if (sea_quality > 0) {
			float zoom_w = smoothstep(0.35, 1.55, camera_zoom);
			float t = TIME;

			if (zoom_w > 0.01) {
				// Elongated organic ocean swells using wrap-safe periodic value noise (ZERO regular dot grid!)
				vec2 uv_sw1 = vec2(terrain_uv.x * 160.0 + t * 0.18, terrain_uv.y * 190.0 - t * 0.11);
				vec2 uv_sw2 = vec2(terrain_uv.x * 260.0 - t * 0.24, terrain_uv.y * 320.0 + t * 0.16);
				float n1 = sea_noise(uv_sw1, 160.0);
				float n2 = sea_noise(uv_sw2 + vec2(n1 * 1.4, -n1 * 1.1), 260.0);
				// Soft elongated wave bands (horizontal/diagonal maritime swell crests)
				float band = sin((terrain_uv.x * 6.28318530718 * 84.0) + (terrain_uv.y * 6.28318530718 * 52.0) + n1 * 4.8 - t * 1.15);
				float swell = clamp((n1 * 0.45 + n2 * 0.35 + (0.5 + 0.5 * band) * 0.20), 0.0, 1.0);
				float crest_soft = smoothstep(0.38, 0.88, swell);

				// Subtle undulating maritime swell preserving dark ocean readability
				water += vec3(0.016, 0.040, 0.062) * crest_soft * zoom_w;

				if (sea_quality >= 2) {
					vec2 uv_cap = vec2(terrain_uv.x * 480.0 + t * 0.38 + n2 * 1.8, terrain_uv.y * 540.0 - t * 0.28 - n1 * 1.6);
					float n3 = sea_noise(uv_cap, 480.0);
					float wave_ridge = smoothstep(0.62, 0.92, n3 * 0.65 + n2 * 0.35);
					float shimmer_fade = smoothstep(0.80, 2.35, camera_zoom);
					// Soft elongated sunlit wave glints (organic, non-repeating, zero harsh sparkle)
					water += vec3(0.055, 0.105, 0.135) * wave_ridge * shimmer_fade;
				}
			}

			// Seamless cross-chunk wrap-safe shoreline surf & animated coastal foam
			vec2 inv_map = 1.0 / full_map_size;
			float r1 = 2.0;
			float c1 = 0.0;
			c1 += step(0.002, textureLod(terrain_tex, vec2(fract(terrain_uv.x + r1 * inv_map.x), terrain_uv.y), 0.0).a);
			c1 += step(0.002, textureLod(terrain_tex, vec2(fract(terrain_uv.x - r1 * inv_map.x), terrain_uv.y), 0.0).a);
			c1 += step(0.002, textureLod(terrain_tex, vec2(terrain_uv.x, clamp(terrain_uv.y + r1 * inv_map.y, 0.0, 1.0)), 0.0).a);
			c1 += step(0.002, textureLod(terrain_tex, vec2(terrain_uv.x, clamp(terrain_uv.y - r1 * inv_map.y, 0.0, 1.0)), 0.0).a);

			float c2 = 0.0;
			if (sea_quality >= 2 || c1 > 0.0) {
				float r2 = 4.5;
				c2 += step(0.002, textureLod(terrain_tex, vec2(fract(terrain_uv.x + r2 * inv_map.x), clamp(terrain_uv.y + r2 * inv_map.y, 0.0, 1.0)), 0.0).a);
				c2 += step(0.002, textureLod(terrain_tex, vec2(fract(terrain_uv.x - r2 * inv_map.x), clamp(terrain_uv.y + r2 * inv_map.y, 0.0, 1.0)), 0.0).a);
				c2 += step(0.002, textureLod(terrain_tex, vec2(fract(terrain_uv.x + r2 * inv_map.x), clamp(terrain_uv.y - r2 * inv_map.y, 0.0, 1.0)), 0.0).a);
				c2 += step(0.002, textureLod(terrain_tex, vec2(fract(terrain_uv.x - r2 * inv_map.x), clamp(terrain_uv.y - r2 * inv_map.y, 0.0, 1.0)), 0.0).a);
			}
			float coast_prox = clamp(c1 * 0.34 + c2 * 0.16 + (near_coast ? 0.45 : 0.0), 0.0, 1.0);
			if (coast_prox > 0.05) {
				float cn = sea_noise(vec2(terrain_uv.x * 320.0, terrain_uv.y * 160.0), 320.0);
				float surf_wave = 0.5 + 0.5 * sin(t * 2.15 - coast_prox * 7.2 + cn * 6.28318);
				float foam_line = smoothstep(0.28, 0.86, coast_prox) * (0.45 + 0.55 * surf_wave);
				float foam_zoom = smoothstep(0.22, 1.10, camera_zoom);
				vec3 shallow_tint = vec3(0.18, 0.42, 0.58);
				water = mix(water, shallow_tint, coast_prox * 0.28 * foam_zoom);
				water = mix(water, vec3(0.76, 0.90, 0.96), foam_line * 0.34 * foam_zoom);
			}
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
		vec2 cid_uv = vec2((float(cid % 256) + 0.5) / 256.0, (float(cid / 256) + 0.5) / 2.0);
		vec4 pal = textureLod(palette_tex, cid_uv, 0.0);
		vec3 nat_col = pal.rgb;
		int rel_code = int(round(pal.a * 255.0)); // 230=player, 200=ally, 128=enemy_war, 255=neutral

		bool flag_fill_active = false;
		if (map_mode == 0) {
			vec4 fuv = textureLod(flag_uv_tex, cid_uv, 0.0);
			bool has_tile = (abs(fuv.a) > 0.0001 && fuv.b > 0.0001);
			bool want_flag = (global_flag_fill > 0) || (fuv.a > 0.0);
			if (has_tile && want_flag) {
				vec4 fb = textureLod(flag_bounds_tex, cid_uv, 0.0);
				float bw = max(0.001, fb.b);
				float bh = max(0.001, fb.a);
				float cx = fract(fb.r + bw * 0.5);
				float cy = fb.g + bh * 0.5;
				float dx_c = terrain_uv.x - cx;
				dx_c -= floor(dx_c + 0.5); // Wrap-by-X shortest arc across 180 deg meridian!
				float loc_u = clamp(dx_c / bw + 0.5, 0.0, 1.0);
				float loc_v = clamp((terrain_uv.y - cy) / bh + 0.5, 0.0, 1.0);
				vec2 atlas_uv = vec2(fuv.r + loc_u * fuv.b, fuv.g + loc_v * abs(fuv.a));
				vec3 flag_rgb = textureLod(map_flag_atlas_tex, atlas_uv, 0.0).rgb;
				// Moderate saturation & highlight control so country names, borders and units stay razor-sharp
				float fluma = dot(flag_rgb, vec3(0.299, 0.587, 0.114));
				flag_rgb = mix(vec3(fluma), flag_rgb, 0.84);
				flag_rgb *= mix(1.0, 0.84, smoothstep(0.66, 0.98, fluma));
				nat_col = mix(nat_col, flag_rgb, 0.90);
				flag_fill_active = true;
			}
		}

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
			base_col = mix(ter_c.rgb, nat_col, 0.64);
		}

		// Volumetric 3D Terrain Relief (wrap-safe normal map + cavity AO + slope/elevation zones + raymarch shadows)
		if (relief_quality > 0) {
			vec2 relief_uv = vec2(
				fract((global_px.x + 0.5) / full_map_size.x),
				clamp((global_px.y + 0.5) / full_map_size.y, 0.5 / 1440.0, 1.0 - 0.5 / 1440.0)
			);
			// Explicit LOD for OpenGL 3 Compatibility & Vulkan uniformity inside branch
			float mip_lod = clamp(log2(max(1.0, 0.5 / max(0.20, camera_zoom))), 0.0, 3.0);
			vec4 rel = textureLod(relief_tex, relief_uv, mip_lod);
			float nx = (rel.r - 0.5) * 2.0;
			float ny = (rel.g - 0.5) * 2.0;
			float elev = rel.b;
			float ao = rel.a;
			float slope = clamp(length(vec2(nx, ny)), 0.0, 1.0);
			float zoom_detail = smoothstep(0.24, 1.45, camera_zoom);

			float slope_boost = mix(1.05, 1.55, zoom_detail);
			float nz = sqrt(max(0.05, 1.0 - clamp(nx * nx + ny * ny, 0.0, 0.95)));
			vec3 N = normalize(vec3(nx * slope_boost, ny * slope_boost, nz));

			// Expressive NW tactical HQ sun (gives instant positive 3D ridge perception, zero shimmer)
			vec3 L = normalize(vec3(-0.68, -0.52, 0.515));
			float lambert_delta = dot(N, L) - L.z;
			float lit = max(0.0, lambert_delta);
			float shade = max(0.0, -lambert_delta);

			// Blinn-Phong micro-sheen on sunlit mountain ridges
			vec3 H = normalize(L + vec3(0.0, 0.0, 1.0));
			float spec = pow(max(0.0, dot(N, H)), 18.0) * smoothstep(0.18, 0.58, elev) * (0.11 + 0.14 * zoom_detail);

			// Wrap-safe directional ridge cast shadows (8-step height raymarch toward NW sun, High preset)
			float cast_shadow = 0.0;
			if (relief_quality >= 2) {
				vec2 ray_dir = normalize(vec2(-0.68, -0.52));
				vec2 texel_uv = vec2(1.0 / 2880.0, 1.0 / 1440.0);
				float step_px = mix(2.2, 2.8, zoom_detail);
				for (int si = 1; si <= 8; si++) {
					float fi = float(si);
					vec2 suv = vec2(
						fract(relief_uv.x + ray_dir.x * texel_uv.x * fi * step_px),
						clamp(relief_uv.y + ray_dir.y * texel_uv.y * fi * step_px, 0.5 / 1440.0, 1.0 - 0.5 / 1440.0)
					);
					float sh = textureLod(relief_tex, suv, 0.0).b;
					float ray_h = elev + fi * 0.044;
					float occ = clamp((sh - ray_h) * (4.8 / (0.65 + 0.14 * fi)), 0.0, 1.0);
					cast_shadow = max(cast_shadow, occ);
				}
			}

			// Smooth hypsometric zones (plains -> uplands -> steep rock -> muted snow peaks)
			if (map_mode == 0) {
				// Clean political base preserving vibrant country color (or map flag background) under 3D relief
				float fl_damp = flag_fill_active ? 0.52 : 1.0;
				vec3 upland_tint = mix(vec3(0.95, 0.97, 0.93), vec3(1.04, 1.01, 0.95), smoothstep(0.08, 0.50, elev));
				base_col = nat_col * mix(vec3(1.0), upland_tint, fl_damp);
				float rock_mask = smoothstep(0.14, 0.54, slope) * smoothstep(0.12, 0.42, elev) * (0.24 + 0.22 * zoom_detail) * fl_damp;
				vec3 rock_col = mix(vec3(0.36, 0.35, 0.33), nat_col * 0.58, 0.46);
				base_col = mix(base_col, rock_col, rock_mask);
				float snow_mask = smoothstep(0.58, 0.86, elev) * (1.0 - smoothstep(0.45, 0.82, slope) * 0.42) * (0.40 + 0.26 * zoom_detail) * fl_damp;
				vec3 snow_col = mix(vec3(0.87, 0.89, 0.93), nat_col * 0.30 + vec3(0.64, 0.66, 0.70), 0.28);
				base_col = mix(base_col, snow_col, snow_mask);
			} else if (map_mode == 2) {
				// Physical Terrain Mode: full natural hypsometric relief
				vec3 lowland = vec3(0.28, 0.40, 0.25);
				vec3 upland = vec3(0.48, 0.46, 0.32);
				vec3 highland = vec3(0.44, 0.41, 0.37);
				vec3 phys = mix(lowland, upland, smoothstep(0.06, 0.34, elev));
				phys = mix(phys, highland, smoothstep(0.32, 0.64, elev));
				float rock_m = smoothstep(0.14, 0.52, slope) * smoothstep(0.10, 0.38, elev);
				phys = mix(phys, vec3(0.33, 0.32, 0.30), rock_m * 0.55);
				float snow_m = smoothstep(0.54, 0.82, elev) * (1.0 - smoothstep(0.48, 0.85, slope) * 0.38);
				phys = mix(phys, vec3(0.88, 0.90, 0.94), snow_m * 0.82);
				base_col = mix(phys, nat_col, 0.18);
			}

			float mode_scale = (map_mode == 1 || map_mode == 3) ? 0.52 : (map_mode == 2 ? 1.18 : 1.0);
			float rel_str = mix(0.60, 1.08, zoom_detail) * mode_scale;
			float direct_lit = lit * (1.0 - cast_shadow * 0.85);
			vec3 warm_sun = vec3(1.06, 1.01, 0.91);
			vec3 cool_shadow = vec3(0.76, 0.82, 0.92);

			float ao_factor = mix(1.0, ao, 0.58 * rel_str);
			float shade_mul = clamp(1.0 - shade * 0.52 * rel_str - cast_shadow * 0.36 * rel_str, 0.40, 1.0);
			vec3 shadow_tint = mix(vec3(1.0), cool_shadow, clamp((shade * 0.65 + cast_shadow * 0.78) * rel_str, 0.0, 0.68));
			base_col *= ao_factor * shadow_tint * shade_mul;
			base_col += base_col * warm_sun * (direct_lit * 0.46 * rel_str) + warm_sun * (direct_lit * 0.072 * rel_str + spec * (1.0 - cast_shadow * 0.85));
			base_col = clamp(base_col, vec3(0.0), vec3(1.0));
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
			} else if (flag_fill_active) {
				// Crisp dark outline around flag-filled countries so neighboring flags never bleed visually
				base_col = mix(vec3(0.04, 0.05, 0.08), base_col * 0.35, 0.22);
			} else {
				base_col = mix(vec3(0.05, 0.07, 0.10), nat_col * 0.40, 0.34);
			}
		}

		COLOR = vec4(base_col, 1.0);
	}
}
