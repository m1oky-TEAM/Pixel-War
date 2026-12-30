shader_type canvas_item;

// Lightweight GPU cloth-wave shader for Country & Union flags in UI dialogs.
// Fully compatible with both Vulkan (Forward+) and OpenGL 3 (Compatibility).

uniform float wave_speed = 3.0;
uniform float wave_amp = 0.055;
uniform float shade_strength = 0.26;
uniform float show_hoist_pole = 1.0;

void fragment() {
	// Vertical margin inside rect so top & bottom fabric edges visibly undulate
	float pad_y = 0.085;
	float base_y = (UV.y - pad_y) / (1.0 - 2.0 * pad_y);

	// Hoist edge (left) is fixed to the flagpole; amplitude grows smoothly toward the fly (right)
	float pin = smoothstep(0.0, 0.14, UV.x);
	float env = pow(pin, 1.15);

	float t = TIME * wave_speed;
	float ph1 = UV.x * 7.4 - t + base_y * 1.15;
	float ph2 = UV.x * 13.8 - t * 1.52 - base_y * 1.95;

	float w1 = sin(ph1);
	float w2 = sin(ph2) * 0.30;
	float disp = (w1 + w2) * wave_amp * env;

	// Analytic horizontal derivative for smooth directional cloth fold shading
	float dw_dx = (cos(ph1) * 7.4 + cos(ph2) * 13.8 * 0.30) * wave_amp * env;
	float dw_dy = (cos(ph1) * 1.15 - cos(ph2) * 1.95 * 0.30) * wave_amp * env;

	vec2 cloth_uv = vec2(
		clamp(UV.x - abs(disp) * 0.22 * pin, 0.0, 1.0),
		base_y + disp
	);

	// Soft anti-aliased edge mask for top/bottom waving cloth edges
	float edge_y = smoothstep(-0.012, 0.012, cloth_uv.y) * smoothstep(1.012, 0.988, cloth_uv.y);
	float edge_x = smoothstep(-0.004, 0.006, cloth_uv.x) * smoothstep(1.004, 0.994, cloth_uv.x);
	float cloth_mask = edge_y * edge_x;

	// Normal-derived fold lighting + satin sheen
	vec3 N = normalize(vec3(-dw_dx * 2.2, -dw_dy * 1.6, 1.0));
	vec3 L = normalize(vec3(-0.55, -0.45, 0.70));
	float ndl = dot(N, L) - L.z;
	float fold_light = 1.0 + clamp(ndl * 2.4, -0.85, 0.85) * shade_strength;
	vec3 H = normalize(L + vec3(0.0, 0.0, 1.0));
	float sheen = pow(max(0.0, dot(N, H)), 14.0) * 0.10 * env;

	// Subtle hoist seam shadow along the pole attachment edge
	float hoist_ao = mix(0.84, 1.0, smoothstep(0.0, 0.075, UV.x));

	vec4 tex_col = texture(TEXTURE, clamp(cloth_uv, vec2(0.001), vec2(0.999)));
	vec3 rgb = clamp(tex_col.rgb * fold_light * hoist_ao + vec3(sheen), vec3(0.0), vec3(1.0));
	float alpha = tex_col.a * cloth_mask;

	// Crisp subtle metallic flagpole edge on far left when enabled
	if (show_hoist_pole > 0.5 && UV.x < 0.016) {
		float pole_y = smoothstep(0.01, 0.03, UV.y) * smoothstep(0.99, 0.97, UV.y);
		if (pole_y > 0.1) {
			float cyl = sin((UV.x / 0.016) * 3.14159265);
			vec3 pole_col = mix(vec3(0.22, 0.24, 0.27), vec3(0.74, 0.70, 0.56), cyl * 0.82);
			rgb = mix(rgb, pole_col, pole_y);
			alpha = max(alpha, pole_y);
		}
	}

	COLOR = vec4(rgb, alpha);
}
