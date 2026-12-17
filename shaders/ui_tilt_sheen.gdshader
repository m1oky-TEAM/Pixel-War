shader_type canvas_item;
// Physical directional matte lamp reflection + fine archival grain for 2.5D tilted cards
// (Dossier paper sheets, room browser cards, selected-country showcase card).

uniform vec2 tilt_xy = vec2(0.0, 0.0); // normalized -1..1 tilt vector
uniform vec4 sheen_color : source_color = vec4(1.0, 0.97, 0.90, 0.11);
uniform float grain_strength : hint_range(0.0, 0.05) = 0.018;
uniform float hover_amt : hint_range(0.0, 1.0) = 0.0;

float ign(vec2 p) {
	return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

void fragment() {
	vec2 center = vec2(0.5, 0.5) + tilt_xy * 0.34;
	float dist = length((UV - center) * vec2(1.0, 1.25));
	float highlight = exp(-dist * dist * 3.8) * (0.35 + 0.65 * hover_amt);

	// Subtle directional shading opposite the raised edge to emphasize 2.5D plane angle
	float slope = dot(UV - vec2(0.5), tilt_xy) * 0.14;
	float g = (ign(floor(FRAGCOORD.xy)) - 0.5) * grain_strength;

	float alpha = clamp(highlight * sheen_color.a + max(slope, 0.0) * 0.25 + abs(g) * 0.35, 0.0, 0.22);
	vec3 col = sheen_color.rgb + vec3(g);
	if (slope < 0.0) {
		col = mix(col, vec3(0.06, 0.06, 0.05), clamp(-slope * 2.2, 0.0, 0.6));
		alpha = max(alpha, clamp(-slope * 0.28, 0.0, 0.12));
	}

	COLOR = vec4(clamp(col, 0.0, 1.0), alpha);
}
