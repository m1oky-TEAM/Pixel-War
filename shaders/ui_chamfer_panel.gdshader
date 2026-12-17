shader_type canvas_item;
// Crisp 45-degree chamfered rectangle SDF shader for primary CTA buttons
// and headers of major modal windows. Razor-sharp at any HiDPI scale.

uniform vec4 fill_color : source_color = vec4(0.172549, 0.145098, 0.086275, 0.98);
uniform vec4 border_color : source_color = vec4(0.850980, 0.607843, 0.149020, 1.0);
uniform vec4 top_sheen : source_color = vec4(0.95, 0.85, 0.60, 0.12);
uniform vec2 panel_size = vec2(220.0, 44.0);
uniform float chamfer_tl : hint_range(0.0, 24.0) = 0.0;
uniform float chamfer_tr : hint_range(0.0, 24.0) = 0.0;
uniform float chamfer_br : hint_range(0.0, 24.0) = 9.0;
uniform float chamfer_bl : hint_range(0.0, 24.0) = 0.0;
uniform float border_width : hint_range(0.5, 3.0) = 1.25;
uniform float accent_bar_left : hint_range(0.0, 6.0) = 0.0;

void fragment() {
	vec2 sz = max(panel_size, vec2(2.0));
	vec2 px = UV * sz;

	// Signed distances to the 4 axis-aligned edges (negative inside)
	float d_left = -px.x;
	float d_top = -px.y;
	float d_right = px.x - sz.x;
	float d_bottom = px.y - sz.y;
	float d = max(max(d_left, d_right), max(d_top, d_bottom));

	// 45-degree chamfer half-planes (normalized by sqrt(0.5) = 0.70710678)
	const float INV_SQRT2 = 0.70710678;
	if (chamfer_tl > 0.01) {
		float c_tl = (chamfer_tl - (px.x + px.y)) * INV_SQRT2;
		d = max(d, c_tl);
	}
	if (chamfer_tr > 0.01) {
		float c_tr = (chamfer_tr - ((sz.x - px.x) + px.y)) * INV_SQRT2;
		d = max(d, c_tr);
	}
	if (chamfer_br > 0.01) {
		float c_br = (chamfer_br - ((sz.x - px.x) + (sz.y - px.y))) * INV_SQRT2;
		d = max(d, c_br);
	}
	if (chamfer_bl > 0.01) {
		float c_bl = (chamfer_bl - (px.x + (sz.y - px.y))) * INV_SQRT2;
		d = max(d, c_bl);
	}

	float aa = max(fwidth(d), 0.75);
	float alpha_mask = 1.0 - smoothstep(-aa * 0.5, aa * 0.5, d);
	if (alpha_mask <= 0.002) {
		discard;
	}

	float border_mask = smoothstep(-border_width - aa * 0.5, -border_width + aa * 0.5, d);

	vec3 col = fill_color.rgb;
	// Subtle top metallic edge highlight
	if (px.y > border_width && px.y < border_width + 1.5) {
		col = mix(col, top_sheen.rgb, top_sheen.a);
	}
	// Optional left tactical amber bar
	if (accent_bar_left > 0.5 && px.x < accent_bar_left) {
		col = border_color.rgb;
	}

	vec3 final_rgb = mix(col, border_color.rgb, border_mask);
	float final_a = mix(fill_color.a, border_color.a, border_mask) * alpha_mask;
	COLOR = vec4(final_rgb, final_a);
}
