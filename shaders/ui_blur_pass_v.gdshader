shader_type canvas_item;
// Pass 2 of real 2-pass separable GPU Gaussian blur (81-tap 2D equivalent)
// + matte warm graphite tint + subtle desaturation + Interleaved Gradient Noise dithering
// + crisp 1 px Fresnel/specular highlight bevel along top & left glass edges.

uniform sampler2D screen_tex : hint_screen_texture, repeat_disable, filter_linear;
uniform float blur_spread : hint_range(0.5, 5.0) = 1.85;
uniform vec4 glass_tint : source_color = vec4(0.082353, 0.086275, 0.078431, 0.80);
uniform vec4 border_color : source_color = vec4(0.188235, 0.203922, 0.176471, 0.96);
uniform vec4 fresnel_color : source_color = vec4(0.901961, 0.886275, 0.847059, 0.14);
uniform vec2 panel_size = vec2(420.0, 560.0);
uniform float desaturate_amt : hint_range(0.0, 1.0) = 0.42;
uniform float grain_strength : hint_range(0.0, 0.05) = 0.022;
uniform float draw_border : hint_range(0.0, 1.0) = 1.0;

float ign(vec2 p) {
	return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

void fragment() {
	vec2 dy = vec2(0.0, SCREEN_PIXEL_SIZE.y * blur_spread);
	vec2 uv = SCREEN_UV;

	vec3 blur_col = texture(screen_tex, uv).rgb * 0.227027;
	blur_col += texture(screen_tex, clamp(uv + dy * 1.384615, vec2(0.0005), vec2(0.9995))).rgb * 0.316216;
	blur_col += texture(screen_tex, clamp(uv - dy * 1.384615, vec2(0.0005), vec2(0.9995))).rgb * 0.316216;
	blur_col += texture(screen_tex, clamp(uv + dy * 3.230769, vec2(0.0005), vec2(0.9995))).rgb * 0.070270;
	blur_col += texture(screen_tex, clamp(uv - dy * 3.230769, vec2(0.0005), vec2(0.9995))).rgb * 0.070270;

	// Desaturate underlying vibrant map slightly so warm graphite UI text stays crisp
	float luma = dot(blur_col, vec3(0.299, 0.587, 0.114));
	blur_col = mix(blur_col, vec3(luma), desaturate_amt);

	// Blend smoked matte glass tint
	vec3 col = mix(blur_col, glass_tint.rgb, glass_tint.a);

	// Subtle diagonal optical depth gradient + IGN anti-banding dithering
	float sheen = (1.0 - clamp(UV.x * 0.45 + UV.y * 0.75, 0.0, 1.0)) * 0.024;
	float dither = (ign(floor(FRAGCOORD.xy)) - 0.5) * grain_strength;
	col += vec3(sheen + dither);

	// Crisp 1 px Fresnel/specular edge highlight along top & left inner glass bevel
	vec2 px = UV * max(panel_size, vec2(1.0));
	if (draw_border > 0.5) {
		bool is_outer = (px.x < 1.1 || px.y < 1.1 || px.x > panel_size.x - 1.1 || px.y > panel_size.y - 1.1);
		bool is_fresnel_top = (px.y >= 1.1 && px.y < 2.2 && px.x >= 1.1 && px.x <= panel_size.x - 1.1);
		bool is_fresnel_left = (px.x >= 1.1 && px.x < 2.2 && px.y >= 1.1 && px.y <= panel_size.y - 1.1);

		if (is_fresnel_top) {
			float fade = 1.0 - UV.x * 0.45;
			col = mix(col, fresnel_color.rgb, fresnel_color.a * fade);
		} else if (is_fresnel_left) {
			float fade = 1.0 - UV.y * 0.55;
			col = mix(col, fresnel_color.rgb, fresnel_color.a * 0.85 * fade);
		}
		if (is_outer) {
			col = border_color.rgb;
		}
	}

	COLOR = vec4(clamp(col, 0.0, 1.0), 1.0);
}
