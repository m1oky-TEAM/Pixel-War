shader_type canvas_item;
// Pass 1 of real 2-pass separable GPU Gaussian blur (9-tap equivalent via 5 bilinear taps).
// GL Compatibility (OpenGL 3.3) safe: zero mipmap reliance, zero per-frame allocations.

uniform sampler2D screen_tex : hint_screen_texture, repeat_disable, filter_linear;
uniform float blur_spread : hint_range(0.5, 5.0) = 1.85;

void fragment() {
	vec2 dx = vec2(SCREEN_PIXEL_SIZE.x * blur_spread, 0.0);
	vec2 uv = SCREEN_UV;

	vec3 acc = texture(screen_tex, uv).rgb * 0.227027;
	acc += texture(screen_tex, clamp(uv + dx * 1.384615, vec2(0.0005), vec2(0.9995))).rgb * 0.316216;
	acc += texture(screen_tex, clamp(uv - dx * 1.384615, vec2(0.0005), vec2(0.9995))).rgb * 0.316216;
	acc += texture(screen_tex, clamp(uv + dx * 3.230769, vec2(0.0005), vec2(0.9995))).rgb * 0.070270;
	acc += texture(screen_tex, clamp(uv - dx * 3.230769, vec2(0.0005), vec2(0.9995))).rgb * 0.070270;

	COLOR = vec4(acc, 1.0);
}
