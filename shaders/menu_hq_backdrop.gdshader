shader_type canvas_item;

uniform sampler2D menu_world_tex : filter_linear_mipmap, repeat_enable;
uniform sampler2D relief_tex : filter_linear_mipmap, repeat_enable;

uniform vec2 viewport_size = vec2(1920.0, 1080.0);
uniform vec2 cam_center_uv = vec2(0.535, 0.275);
uniform float cam_zoom = 2.65;
uniform vec2 parallax_uv = vec2(0.0, 0.0);
uniform float time_sec = 0.0;
uniform float scrim_strength = 0.0; // 0.0 on Start screen, 0.55 on sub-screens (Country Select / MP / Saves)
uniform int relief_quality = 2;

float hash21(vec2 p) {
	p = fract(p * vec2(234.34, 435.345));
	p += dot(p, p + 34.23);
	return fract(p.x * p.y);
}

float vnoise(vec2 p) {
	vec2 i = floor(p);
	vec2 f = fract(p);
	vec2 u = f * f * (3.0 - 2.0 * f);
	float a = hash21(i);
	float b = hash21(i + vec2(1.0, 0.0));
	float c = hash21(i + vec2(0.0, 1.0));
	float d = hash21(i + vec2(1.0, 1.0));
	return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

float fbm(vec2 p) {
	float v = 0.0;
	float amp = 0.5;
	for (int i = 0; i < 4; i++) {
		v += amp * vnoise(p);
		p = p * 2.03 + vec2(17.1, 31.7);
		amp *= 0.5;
	}
	return v;
}

void fragment() {
	// Strict aspect-preserving COVER projection (exact 1:1 square texels on 4:3, 16:9, 16:10, 21:9 — ZERO stretching!)
	float vp_aspect = max(0.5, viewport_size.x / max(1.0, viewport_size.y));
	float eff_zoom = max(1.08, cam_zoom);
	float v_span = 1.0 / eff_zoom;
	float u_span = v_span * vp_aspect * 0.5; // texture is 2:1 (2880x1440)

	vec2 centered = UV - vec2(0.5);
	float raw_v = cam_center_uv.y + parallax_uv.y + centered.y * v_span;
	float map_v = clamp(raw_v, 0.012, 0.988);
	float map_u = fract(cam_center_uv.x + parallax_uv.x + centered.x * u_span);
	vec2 muv = vec2(map_u, map_v);

	vec4 world_s = texture(menu_world_tex, muv);
	vec4 rel = texture(relief_tex, muv);
	bool is_land = world_s.a > 0.5;

	vec3 col;
	if (!is_land) {
		// Deep Digital HQ naval slate-blue bathymetry with subtle coastal shelf contour
		float shelf = clamp((world_s.a - 0.02) / 0.16, 0.0, 1.0);
		vec3 deep_sea = vec3(0.055, 0.088, 0.125);
		vec3 shelf_sea = vec3(0.098, 0.152, 0.205);
		col = mix(deep_sea, shelf_sea, shelf);

		// Subtle ocean bathymetry drift shimmer
		float wave_n = fbm(vec2(map_u * 42.0 + time_sec * 0.008, map_v * 21.0 - time_sec * 0.005));
		col += vec3(0.012, 0.022, 0.032) * (wave_n - 0.5);
	} else {
		// Muted tactical staff-table landmass with live volumetric 3D relief
		vec3 pol = world_s.rgb;
		float lum = dot(pol, vec3(0.299, 0.587, 0.114));
		// Desaturate slightly into warm cartographic staff-table palette so UI & amber accents pop
		vec3 base_land = mix(vec3(lum), pol, 0.58) * vec3(0.90, 0.89, 0.83);

		if (relief_quality > 0) {
			float nx = (rel.r - 0.5) * 2.0;
			float ny = (rel.g - 0.5) * 2.0;
			float elev = rel.b;
			float ao = rel.a;
			float slope = clamp(length(vec2(nx, ny)), 0.0, 1.0);
			float nz = sqrt(max(0.05, 1.0 - clamp(nx * nx + ny * ny, 0.0, 0.95)));
			vec3 N = normalize(vec3(nx * 1.65, ny * 1.65, nz));

			// Gently drifting warm HQ sun across mountain ranges (subtle alive motion, zero flicker)
			float sun_ang = -2.44 + sin(time_sec * 0.14) * 0.18;
			vec3 L = normalize(vec3(cos(sun_ang) * 0.84, sin(sun_ang) * 0.84, 0.48));
			float lambert_delta = dot(N, L) - L.z;
			float lit = max(0.0, lambert_delta);
			float shade = max(0.0, -lambert_delta);

			vec3 H = normalize(L + vec3(0.0, 0.0, 1.0));
			float spec = pow(max(0.0, dot(N, H)), 16.0) * smoothstep(0.18, 0.62, elev) * 0.22;

			// 6-step wrap-safe ridge cast shadows
			float cast_shadow = 0.0;
			if (relief_quality >= 2) {
				vec2 ray_dir = normalize(L.xy);
				vec2 texel_uv = vec2(1.0 / 2880.0, 1.0 / 1440.0);
				for (int si = 1; si <= 6; si++) {
					float fi = float(si);
					vec2 suv = vec2(
						fract(muv.x + ray_dir.x * texel_uv.x * fi * 3.0),
						clamp(muv.y + ray_dir.y * texel_uv.y * fi * 3.0, 0.5 / 1440.0, 1.0 - 0.5 / 1440.0)
					);
					float sh = textureLod(relief_tex, suv, 0.0).b;
					float ray_h = elev + fi * 0.048;
					float occ = clamp((sh - ray_h) * (4.8 / (0.65 + 0.15 * fi)), 0.0, 1.0);
					cast_shadow = max(cast_shadow, occ);
				}
			}

			// Rocky steep slopes + muted alpine snow peaks
			float rock_m = smoothstep(0.14, 0.52, slope) * smoothstep(0.12, 0.40, elev) * 0.42;
			base_land = mix(base_land, vec3(0.32, 0.31, 0.29), rock_m);
			float snow_m = smoothstep(0.56, 0.85, elev) * (1.0 - smoothstep(0.46, 0.84, slope) * 0.40) * 0.62;
			base_land = mix(base_land, vec3(0.84, 0.86, 0.89), snow_m);

			float direct_lit = lit * (1.0 - cast_shadow * 0.85);
			vec3 warm_sun = vec3(1.08, 0.99, 0.84);
			vec3 cool_shadow = vec3(0.70, 0.77, 0.89);

			float ao_f = mix(1.0, ao, 0.65);
			float shade_mul = clamp(1.0 - shade * 0.58 - cast_shadow * 0.42, 0.34, 1.0);
			col = base_land * ao_f * mix(vec3(1.0), cool_shadow, clamp(shade * 0.70 + cast_shadow * 0.82, 0.0, 0.75)) * shade_mul;
			col += col * warm_sun * (direct_lit * 0.52) + warm_sun * (direct_lit * 0.085 + spec * (1.0 - cast_shadow * 0.85));
		} else {
			col = base_land * 0.88;
		}
	}

	// Slow low-contrast procedural FBM drifting cloud shadows
	vec2 cloud_uv = vec2(map_u * 14.0 + time_sec * 0.012, map_v * 7.0 + time_sec * 0.004);
	float cloud = fbm(cloud_uv);
	float cloud_shadow = smoothstep(0.50, 0.82, cloud) * 0.20;
	col *= (1.0 - cloud_shadow);

	// Crisp subtle tactical coordinate graticule (15 deg major / 5 deg minor)
	float lon_cells = map_u * 24.0;
	float lat_cells = map_v * 10.0;
	vec2 g_major = abs(fract(vec2(lon_cells, lat_cells) + 0.5) - 0.5);
	float line_w_u = max(0.0018, 0.018 / eff_zoom);
	float line_w_v = max(0.0012, 0.010 / eff_zoom);
	float grid_x = 1.0 - smoothstep(0.0, line_w_u, g_major.x);
	float grid_y = 1.0 - smoothstep(0.0, line_w_v, g_major.y);
	float grid_line = max(grid_x, grid_y);
	col = mix(col, vec3(0.45, 0.42, 0.34), grid_line * (is_land ? 0.11 : 0.16));

	// Subtle warm HQ brass-amber atmospheric light wash on upper-right horizon
	float sun_glow = exp(-length((UV - vec2(0.84, 0.18)) * vec2(1.1, 1.6)) * 2.4) * 0.11;
	col += vec3(0.85, 0.60, 0.22) * sun_glow;

	// Deep asymmetric Digital HQ graphite vignette: clean left-rail legibility + cinematic edge framing
	float left_fade = 1.0 - smoothstep(0.08, 0.56, UV.x);
	float edge_dist = length((UV - vec2(0.56, 0.50)) * vec2(1.18, 1.35));
	float edge_vig = smoothstep(0.42, 1.18, edge_dist);
	vec3 hq_dark = vec3(0.055, 0.059, 0.052); // #0E0F0D warm graphite
	col = mix(col, hq_dark, clamp(left_fade * 0.72 + edge_vig * 0.46, 0.0, 0.88));

	// Extra calm scrim when user opens Country Select / MP / Saves / Settings screens
	if (scrim_strength > 0.001) {
		col = mix(col, hq_dark, clamp(scrim_strength, 0.0, 0.85));
	}

	COLOR = vec4(clamp(col, vec3(0.0), vec3(1.0)), 1.0);
}
