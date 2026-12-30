extends SceneTree
## Deterministic GPU LUT Baker for Pixel-War World Map Shader:
## 1) data/world_map/relief_extra_baked.png (2880x1440 RGBA8, lossless, mipmapped):
##    - R: exact 8-step NW cast_shadow at step_px=2.2 (far zoom)
##    - G: exact 8-step NW cast_shadow at step_px=2.8 (close zoom)
##    - B: precomputed shoreline proximity c1*0.34 + c2*0.16 from 5760x2880 terrain.png alpha
##    - A: 255 (opaque)
## 2) data/world_map/sea_noise_tile.png (256x256 RGBA8, seamless 32x32 smoothstep value noise):
##    - R/G/B: three independent periodic 32x32 smooth value noise channels (8px/cell, 0 seam on wrap!)
##    - A: 255
## Run: Godot_v4.5.1-stable_win64_console.exe --headless --path . --script res://tools/bake_map_gpu_luts.gd

func _init() -> void:
	var t0 := Time.get_ticks_msec()
	_bake_sea_noise("res://data/world_map/sea_noise_tile.png")
	_bake_relief_extra(
		"res://data/world_map/relief_baked.png",
		"res://data/world_map/terrain.png",
		"res://data/world_map/relief_extra_baked.png"
	)
	print("BAKE_GPU_LUTS_DONE_MS=%d" % (Time.get_ticks_msec() - t0))
	quit(0)


static func _hash2_periodic(ix: int, iy: int, period: int, seed_off: float) -> float:
	var px := float(posmod(ix, period))
	var py := float(posmod(iy, period))
	var s := sin(px * 127.1 + py * 311.7 + seed_off) * 43758.5453123
	return s - floor(s)


func _bake_sea_noise(out_path: String) -> void:
	const SZ := 256
	const PERIOD := 32
	const CELL := 8.0
	var bytes := PackedByteArray()
	bytes.resize(SZ * SZ * 4)

	# Precompute 32x32 periodic hash grids for R, G, B
	var g_r := PackedFloat32Array()
	var g_g := PackedFloat32Array()
	var g_b := PackedFloat32Array()
	g_r.resize(PERIOD * PERIOD)
	g_g.resize(PERIOD * PERIOD)
	g_b.resize(PERIOD * PERIOD)
	for cy in range(PERIOD):
		for cx in range(PERIOD):
			var idx := cy * PERIOD + cx
			g_r[idx] = _hash2_periodic(cx, cy, PERIOD, 0.0)
			g_g[idx] = _hash2_periodic(cx, cy, PERIOD, 19.37)
			g_b[idx] = _hash2_periodic(cx, cy, PERIOD, 73.91)

	var o := 0
	for y in range(SZ):
		var fy := (float(y) + 0.5) / CELL
		var iy0 := int(floor(fy))
		var ty := fy - float(iy0)
		var uy := ty * ty * (3.0 - 2.0 * ty)
		var cy0 := posmod(iy0, PERIOD) * PERIOD
		var cy1 := posmod(iy0 + 1, PERIOD) * PERIOD
		for x in range(SZ):
			var fx := (float(x) + 0.5) / CELL
			var ix0 := int(floor(fx))
			var tx := fx - float(ix0)
			var ux := tx * tx * (3.0 - 2.0 * tx)
			var cx0 := posmod(ix0, PERIOD)
			var cx1 := posmod(ix0 + 1, PERIOD)

			var i00 := cy0 + cx0
			var i10 := cy0 + cx1
			var i01 := cy1 + cx0
			var i11 := cy1 + cx1

			var vr := lerpf(lerpf(g_r[i00], g_r[i10], ux), lerpf(g_r[i01], g_r[i11], ux), uy)
			var vg := lerpf(lerpf(g_g[i00], g_g[i10], ux), lerpf(g_g[i01], g_g[i11], ux), uy)
			var vb := lerpf(lerpf(g_b[i00], g_b[i10], ux), lerpf(g_b[i01], g_b[i11], ux), uy)

			bytes[o + 0] = clampi(int(round(vr * 255.0)), 0, 255)
			bytes[o + 1] = clampi(int(round(vg * 255.0)), 0, 255)
			bytes[o + 2] = clampi(int(round(vb * 255.0)), 0, 255)
			bytes[o + 3] = 255
			o += 4

	var img := Image.create_from_data(SZ, SZ, false, Image.FORMAT_RGBA8, bytes)
	var err := img.save_png(ProjectSettings.globalize_path(out_path))
	print("SEA_NOISE_SAVED=%s err=%d" % [out_path, err])


func _bake_relief_extra(relief_path: String, terrain_path: String, out_path: String) -> void:
	var r_img := Image.new()
	var rf := FileAccess.open(relief_path, FileAccess.READ)
	if rf == null:
		push_error("Cannot open " + relief_path)
		return
	r_img.load_png_from_buffer(rf.get_buffer(rf.get_length()))
	rf.close()
	if r_img.get_format() != Image.FORMAT_RGBA8:
		r_img.convert(Image.FORMAT_RGBA8)

	var t_img := Image.new()
	var tf := FileAccess.open(terrain_path, FileAccess.READ)
	if tf == null:
		push_error("Cannot open " + terrain_path)
		return
	t_img.load_png_from_buffer(tf.get_buffer(tf.get_length()))
	tf.close()
	if t_img.get_format() != Image.FORMAT_RGBA8:
		t_img.convert(Image.FORMAT_RGBA8)

	var rw := r_img.get_width()
	var rh := r_img.get_height()
	var tw := t_img.get_width()
	var th := t_img.get_height()
	print("BAKE_INPUT relief=%dx%d terrain=%dx%d" % [rw, rh, tw, th])

	# Extract flat elevation float array (0..1) from relief_baked B channel
	var r_bytes := r_img.get_data()
	var elev := PackedFloat32Array()
	elev.resize(rw * rh)
	var inv255 := 1.0 / 255.0
	for i in range(rw * rh):
		elev[i] = float(r_bytes[i * 4 + 2]) * inv255

	# Extract binary land mask (alpha > 0.002 -> alpha >= 1) from terrain.png
	var t_bytes := t_img.get_data()
	var t_land := PackedByteArray()
	t_land.resize(tw * th)
	for i in range(tw * th):
		t_land[i] = 1 if t_bytes[i * 4 + 3] >= 1 else 0

	# Precompute exact raymarch step offsets in texel units for step_px=2.2 (R) and 2.8 (G)
	var rdir := Vector2(-0.68, -0.52).normalized()
	var dx_far := PackedFloat32Array()
	var dy_far := PackedFloat32Array()
	var dx_near := PackedFloat32Array()
	var dy_near := PackedFloat32Array()
	var add_h := PackedFloat32Array()
	var mul_k := PackedFloat32Array()
	dx_far.resize(8)
	dy_far.resize(8)
	dx_near.resize(8)
	dy_near.resize(8)
	add_h.resize(8)
	mul_k.resize(8)
	for si in range(1, 9):
		var fi := float(si)
		dx_far[si - 1] = rdir.x * fi * 2.2
		dy_far[si - 1] = rdir.y * fi * 2.2
		dx_near[si - 1] = rdir.x * fi * 2.8
		dy_near[si - 1] = rdir.y * fi * 2.8
		add_h[si - 1] = fi * 0.044
		mul_k[si - 1] = 4.8 / (0.65 + 0.14 * fi)

	var out_bytes := PackedByteArray()
	out_bytes.resize(rw * rh * 4)
	var rwf := float(rw)
	var rh_max := float(rh - 1)
	var scale_x := tw / rw
	var scale_y := th / rh
	var o := 0

	for y in range(rh):
		var row_off := y * rw
		var yf := float(y)
		var ty_base := y * scale_y
		for x in range(rw):
			var e0 := elev[row_off + x]
			var xf := float(x)

			# Exact 8-step NW cast_shadow (far step=2.2 & near step=2.8) with bilinear wrap-X sampling
			var sh_far := 0.0
			var sh_near := 0.0
			for si in range(8):
				var rh_i := e0 + add_h[si]
				var mk := mul_k[si]

				# Far (step=2.2)
				var sx0 := xf + dx_far[si]
				if sx0 < 0.0:
					sx0 += rwf
				elif sx0 >= rwf:
					sx0 -= rwf
				var sy0 := clampf(yf + dy_far[si], 0.0, rh_max)
				var ix0 := int(sx0)
				var iy0 := int(sy0)
				var ix1 := ix0 + 1
				if ix1 >= rw:
					ix1 = 0
				var iy1 := mini(iy0 + 1, rh - 1)
				var fx0 := sx0 - float(ix0)
				var fy0 := sy0 - float(iy0)
				var r0 := iy0 * rw
				var r1 := iy1 * rw
				var h_far := lerpf(lerpf(elev[r0 + ix0], elev[r0 + ix1], fx0), lerpf(elev[r1 + ix0], elev[r1 + ix1], fx0), fy0)
				var occ_f := (h_far - rh_i) * mk
				if occ_f > sh_far:
					sh_far = occ_f

				# Near (step=2.8)
				var sx1 := xf + dx_near[si]
				if sx1 < 0.0:
					sx1 += rwf
				elif sx1 >= rwf:
					sx1 -= rwf
				var sy1 := clampf(yf + dy_near[si], 0.0, rh_max)
				var jx0 := int(sx1)
				var jy0 := int(sy1)
				var jx1 := jx0 + 1
				if jx1 >= rw:
					jx1 = 0
				var jy1 := mini(jy0 + 1, rh - 1)
				var gx0 := sx1 - float(jx0)
				var gy0 := sy1 - float(jy0)
				var q0 := jy0 * rw
				var q1 := jy1 * rw
				var h_near := lerpf(lerpf(elev[q0 + jx0], elev[q0 + jx1], gx0), lerpf(elev[q1 + jx0], elev[q1 + jx1], gx0), gy0)
				var occ_n := (h_near - rh_i) * mk
				if occ_n > sh_near:
					sh_near = occ_n

			# Precomputed shoreline proximity (exact average over 2x2 terrain.png sub-pixels!)
			var cp_sum := 0.0
			var tx_base := x * scale_x
			for dy_s in range(scale_y):
				var ty := mini(th - 1, ty_base + dy_s)
				var ty_p2 := mini(th - 1, ty + 2)
				var ty_m2 := maxi(0, ty - 2)
				var ty_p5 := mini(th - 1, ty + 5)
				var ty_m4 := maxi(0, ty - 4)
				var row_t := ty * tw
				var row_p2 := ty_p2 * tw
				var row_m2 := ty_m2 * tw
				var row_p5 := ty_p5 * tw
				var row_m4 := ty_m4 * tw
				for dx_s in range(scale_x):
					var tx := tx_base + dx_s
					if tx >= tw:
						tx -= tw
					var tx_p2 := tx + 2
					if tx_p2 >= tw: tx_p2 -= tw
					var tx_m2 := tx - 2
					if tx_m2 < 0: tx_m2 += tw
					var tx_p5 := tx + 5
					if tx_p5 >= tw: tx_p5 -= tw
					var tx_m4 := tx - 4
					if tx_m4 < 0: tx_m4 += tw

					var c1 := float(
						t_land[row_t + tx_p2] + t_land[row_t + tx_m2] +
						t_land[row_p2 + tx] + t_land[row_m2 + tx]
					)
					var c2 := float(
						t_land[row_p5 + tx_p5] + t_land[row_p5 + tx_m4] +
						t_land[row_m4 + tx_p5] + t_land[row_m4 + tx_m4]
					)
					cp_sum += clampf(c1 * 0.34 + c2 * 0.16, 0.0, 1.0)
			var coast_prox := cp_sum / float(scale_x * scale_y)

			out_bytes[o + 0] = clampi(int(round(clampf(sh_far, 0.0, 1.0) * 255.0)), 0, 255)
			out_bytes[o + 1] = clampi(int(round(clampf(sh_near, 0.0, 1.0) * 255.0)), 0, 255)
			out_bytes[o + 2] = clampi(int(round(coast_prox * 255.0)), 0, 255)
			out_bytes[o + 3] = 255
			o += 4

	var out_img := Image.create_from_data(rw, rh, false, Image.FORMAT_RGBA8, out_bytes)
	var err := out_img.save_png(ProjectSettings.globalize_path(out_path))
	print("RELIEF_EXTRA_SAVED=%s err=%d" % [out_path, err])
