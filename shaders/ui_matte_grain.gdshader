shader_type canvas_item;
// Matte warm graphite surface with subtle static procedural film grain (2-3%)
// and crisp 1 px tactical border edge for persistent HUD bars (TopBar / BottomBar / LeftSidebar).

uniform vec4 base_color : source_color = vec4(0.082353, 0.086275, 0.078431, 0.94);
uniform vec4 border_color : source_color = vec4(0.188235, 0.203922, 0.176471, 1.0);
uniform vec4 highlight_color : source_color = vec4(0.901961, 0.886275, 0.847059, 0.055);
uniform vec2 panel_size = vec2(1600.0, 42.0);
uniform vec4 edge_mask = vec4(0.0, 0.0, 0.0, 1.0); // left, top, right, bottom border flags
uniform float grain_strength : hint_range(0.0, 0.06) = 0.024;

float ign(vec2 p) {
	return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

void fragment() {
	vec2 px = UV * max(panel_size, vec2(1.0));
	float n = (ign(floor(FRAGCOORD.xy)) - 0.5) * grain_strength;

	// Subtle top-to-bottom matte instrument depth gradient (anti-banded via IGN)
	float grad = mix(0.012, -0.010, UV.y);
	vec3 col = base_color.rgb + vec3(grad + n);
	float a = base_color.a;

	// Subtle 1 px top metallic sheen if top edge is exposed
	if (edge_mask.y > 0.5 && px.y >= 1.0 && px.y < 2.1) {
		col = mix(col, highlight_color.rgb, highlight_color.a);
	}
	if (edge_mask.w > 0.5 && px.y <= panel_size.y - 1.0 && px.y > panel_size.y - 2.1) {
		col = mix(col, highlight_color.rgb, highlight_color.a * 0.7);
	}

	// Crisp 1 px directional structural border
	bool on_border =
		(edge_mask.x > 0.5 && px.x < 1.1) ||
		(edge_mask.y > 0.5 && px.y < 1.1) ||
		(edge_mask.z > 0.5 && px.x > panel_size.x - 1.1) ||
		(edge_mask.w > 0.5 && px.y > panel_size.y - 1.1);

	if (on_border) {
		col = border_color.rgb;
		a = max(a, 0.98);
	}

	COLOR = vec4(clamp(col, 0.0, 1.0), a);
}
