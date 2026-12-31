shader_type canvas_item;

// Lightweight single-pass screen-space Precipitation Overlay (Slanted Rain, Wind-Blown Snow, Desert Dust Ribbons)
// - 1 draw call total, zero Node2D particle spam, immediate early-out over dry cells & far zoom!
// - 100% wrap-safe at x = 0 / 5760, compatible with Vulkan (Forward+) and OpenGL 3 (Compatibility).

uniform sampler2D weather_tex : filter_linear, repeat_enable;
uniform sampler2D weather_climate_tex : filter_linear, repeat_enable;

uniform vec2 cam_pos = vec2(2880.0, 1440.0);
uniform float cam_zoom = 1.0;
uniform vec2 vp_size = vec2(1600.0, 900.0);
uniform vec2 full_map_size = vec2(5760.0, 2880.0);
uniform float map_scale = 1.0;

global uniform int pw_weather_quality;

float hash21(vec2 p) {
	p = fract(p * vec2(123.34, 456.21));
	p += dot(p, p + 45.32);
	return fract(p.x * p.y);
}

void fragment() {
	if (pw_weather_quality < 2 || cam_zoom < 0.42) {
		COLOR = vec4(0.0);
	} else {
		// Exact viewport -> world pixel mapping (mirrors Camera2D transform)
		vec2 screen_px = UV * vp_size;
		vec2 world_px = cam_pos + (screen_px - vp_size * 0.5) / max(0.20, cam_zoom);
		vec2 cell_px = world_px / max(0.001, map_scale);

		if (cell_px.y < 0.0 || cell_px.y > full_map_size.y) {
			COLOR = vec4(0.0);
		} else {
			vec2 wuv = vec2(
				fract(cell_px.x / full_map_size.x),
				clamp(cell_px.y / full_map_size.y, 0.5 / 48.0, 47.5 / 48.0)
			);
			vec4 wdata = textureLod(weather_tex, wuv, 0.0);
			float precip = wdata.g;
			vec4 wclim = textureLod(weather_climate_tex, wuv, 0.0);
			float temp_c = wclim.b * 105.0 - 50.0;
			float is_dust = smoothstep(0.84, 0.94, wclim.a) * smoothstep(18.0, 28.0, temp_c);

			// Early out for dry clear/cloudy regions -> near-zero GPU cost!
			if (precip < 0.10 && is_dust < 0.15) {
				COLOR = vec4(0.0);
			} else {
				vec2 wind_ms = (wdata.ba - vec2(128.0 / 255.0)) * 64.0;
				float wind_spd = length(wind_ms);
				float zoom_fade = smoothstep(0.42, 1.05, cam_zoom);

				// Fall vector combines gravity (+Y down) with REAL local wind vector (wind_x, wind_y):
				// Stronger wind = steeper slant angle & faster streak motion!
				vec2 fall_vec = vec2(wind_ms.x * 1.45, 11.5 + wind_ms.y * 0.65);
				if (is_dust > 0.35) {
					fall_vec = vec2(wind_ms.x * 1.8 + 4.0, wind_ms.y * 0.9 + 1.5);
				}
				float fall_len = max(2.0, length(fall_vec));
				vec2 dir = fall_vec / fall_len;
				vec2 perp = vec2(-dir.y, dir.x);

				// Rotate screen coordinates strictly along the wind-tilted streak axis
				// World-anchored offset via screen_px keeps streaks smooth & crisp at all zooms without swimming
				vec2 p = screen_px;
				float u_axis = dot(p, perp);
				float v_axis = dot(p, dir);

				float is_snow = smoothstep(1.5, -2.0, temp_c) * (1.0 - is_dust);
				vec4 acc = vec4(0.0);

				if (is_dust > 0.35) {
					// Wind-driven desert sand/dust ribbons
					float speed = (140.0 + wind_spd * 18.0);
					vec2 g1 = vec2(u_axis * 0.045, (v_axis - TIME * speed) * 0.008);
					float band = sin(g1.x * 4.5 + sin(g1.y * 2.2) * 1.8) * 0.5 + 0.5;
					float streak = smoothstep(0.55, 0.95, band) * smoothstep(0.35, 0.90, hash21(floor(g1 * vec2(1.0, 4.0))));
					float alpha = (0.14 + 0.16 * streak) * is_dust * zoom_fade;
					acc = vec4(0.84, 0.72, 0.50, clamp(alpha, 0.0, 0.34));
				} else if (is_snow > 0.5) {
					// Delicate wind-drifted snowflakes (2 depth layers, smooth feathered envelope)
					float precip_env = smoothstep(0.14, 0.62, precip);
					float speed = 56.0 + wind_spd * 9.5;
					float fl = 0.0;
					for (int li = 0; li < 2; ++li) {
						float sc = (li == 0) ? 28.0 : 44.0;
						float sp = speed * ((li == 0) ? 1.0 : 0.66);
						vec2 sp_uv = vec2(u_axis + sin(TIME * 1.8 + v_axis * 0.02 + float(li) * 3.1) * 5.0, v_axis - TIME * sp) / sc;
						vec2 cid = floor(sp_uv);
						vec2 cf = fract(sp_uv) - 0.5;
						float rnd = hash21(cid + float(li) * 19.7);
						vec2 jitter = (vec2(rnd, fract(rnd * 17.3)) - 0.5) * 0.62;
						float d = length(cf - jitter);
						float sz = mix(0.055, 0.105, fract(rnd * 9.1));
						fl += smoothstep(sz, sz * 0.25, d) * step(1.0 - clamp(precip * 0.90, 0.14, 0.88), rnd);
					}
					float snow_a = clamp(fl * 0.54 * precip_env * zoom_fade, 0.0, 0.48);
					acc = vec4(0.92, 0.96, 1.0, snow_a);
				} else {
					// Fine slanted rain / storm streaks aligned strictly to local wind vector (2 crisp depth layers)
					float precip_env = smoothstep(0.14, 0.58, precip);
					float speed = 360.0 + wind_spd * 22.0;
					float rain_sum = 0.0;
					for (int li = 0; li < 2; ++li) {
						float col_w = (li == 0) ? 11.5 : 18.5;
						float seg_h = (li == 0) ? 54.0 : 80.0;
						float sp = speed * ((li == 0) ? 1.0 : 0.70);
						vec2 grid = vec2(u_axis / col_w, (v_axis - TIME * sp) / seg_h);
						vec2 cid = floor(grid);
						vec2 cf = fract(grid);
						float rnd = hash21(cid + float(li) * 31.3);
						float active = step(1.0 - clamp(precip * 0.88, 0.10, 0.88), rnd);
						float cx = 0.18 + fract(rnd * 13.7) * 0.64;
						float dx = abs(cf.x - cx);
						float streak_len = mix(0.24, 0.54, clamp(precip * 0.65 + wind_spd * 0.022, 0.0, 1.0));
						float head = smoothstep(0.0, 0.14, cf.y) * smoothstep(streak_len, streak_len - 0.16, cf.y);
						float line_w = (li == 0) ? 0.058 : 0.042;
						rain_sum += smoothstep(line_w, 0.010, dx) * head * active * ((li == 0) ? 0.68 : 0.42);
					}
					float rain_a = clamp(rain_sum * (0.28 + 0.34 * precip) * precip_env * zoom_fade, 0.0, 0.38);
					vec3 rain_col = mix(vec3(0.76, 0.85, 0.94), vec3(0.88, 0.94, 1.0), clamp(precip, 0.0, 1.0));
					acc = vec4(rain_col, rain_a);
				}

				COLOR = acc;
			}
		}
	}
}
