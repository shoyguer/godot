extends Node3D
## Stress test for the races of the separate render thread found in the Hero Shooter crash hunt
## (.claude/render_thread_notes.md). Each test does on purpose what the game does by accident:
##   image    - refills one Image with Image.set_data() and uploads it with ImageTexture.update() many
##              times a frame (BloodPoolView, BloodPoolMerge, UdrakFloorFit, ReturnSigilFog).
##   param    - edits and resizes a PackedVector3Array in place and passes it to a ShaderMaterial every
##              time (BloodPoolView streams, TarLash points).
##   compile  - compiles sky, particles and fog shaders on worker threads at once (threaded loads of
##              ShaderMaterials compile there).
##   proxy    - creates texture proxies of a render target while the render thread resizes it.
##   notifier - creates and frees visibility notifiers while the render thread frees others.
## Pass: no "p_image->is_empty", no "SHADER ERROR", no crash, and the final MT_REPRO line printed.
##
## <godot> --path hero_tools/mt_repro --render-thread separate --audio-driver Dummy -- --seconds=30 --tests=all

const SIDE: int = 64
const SKY_CODE: String = """shader_type sky;
uniform vec3 tint = vec3(0.4, 0.5, 0.6);
float shade_%d(float a, float b) { return clamp(a * b + %d.0 * 0.0001, 0.0, 1.0); }
void sky() { COLOR = tint * shade_%d(EYEDIR.y, 0.5) + vec3(max(dot(EYEDIR, LIGHT0_DIRECTION), 0.0)); }
"""
const PARTICLES_CODE: String = """shader_type particles;
float drift_%d(float a, float b) { return a + b * %d.0 * 0.0001; }
void start() { TRANSFORM[3].xyz = vec3(drift_%d(1.0, 2.0), 0.0, 0.0); }
void process() { VELOCITY.y = drift_%d(-1.0, 0.1); }
"""
const FOG_CODE: String = """shader_type fog;
uniform float density = 0.5;
float thick_%d(float a, float b) { return a * b + %d.0 * 0.0001; }
void fog() { DENSITY = thick_%d(density, UVW.y); ALBEDO = vec3(1.0); }
"""
const PARAM_CODE: String = """shader_type spatial;
uniform vec3 path[64];
void vertex() { VERTEX += path[VERTEX_ID % 64] * 0.0001; }
"""

var _seconds: float = 30.0
var _reps: int = 16
var _tests: PackedStringArray = []
var _started_msec: int = 0
var _frames: int = 0

var _image: Image
var _image_tex: ImageTexture
var _bytes: Array[PackedByteArray] = []

var _param_mat: ShaderMaterial
var _points := PackedVector3Array()

var _compile_group: int = -1
var _compile_serial: int = 0
var _compiled: int = 0

var _stage: SubViewport
var _proxies: int = 0

var _notifiers: Array[RID] = []
var _notifier_count: int = 0


func _ready() -> void:
	for arg: String in OS.get_cmdline_user_args():
		if arg.begins_with("--seconds="): _seconds = float(arg.get_slice("=", 1))
		elif arg.begins_with("--reps="): _reps = int(arg.get_slice("=", 1))
		elif arg.begins_with("--tests="): _tests = arg.get_slice("=", 1).split(",")

	if _tests.is_empty() or _tests.has("all"):
		_tests = PackedStringArray(["image", "param", "compile", "proxy", "notifier"])

	var camera := Camera3D.new()
	camera.position = Vector3(0, 0, 3)
	add_child(camera)
	if _tests.has("image"): _setup_image()
	if _tests.has("param"): _setup_param()
	if _tests.has("proxy"): _setup_proxy()
	print("MT_REPRO start tests=%s reps=%d seconds=%.0f" % [",".join(_tests), _reps, _seconds])
	_started_msec = Time.get_ticks_msec()


func _process(_delta: float) -> void:
	_frames += 1
	if _tests.has("image"): _step_image()
	if _tests.has("param"): _step_param()
	if _tests.has("compile"): _step_compile()
	if _tests.has("proxy"): _step_proxy()
	if _tests.has("notifier"): _step_notifier()

	if Time.get_ticks_msec() - _started_msec < int(_seconds * 1000.0): return

	if _compile_group >= 0: WorkerThreadPool.wait_for_group_task_completion(_compile_group)
	for rid: RID in _notifiers:
		RenderingServer.free_rid(rid)

	_notifiers.clear()
	print("MT_REPRO done frames=%d shaders=%d proxies=%d notifiers=%d" % [_frames, _compiled, _proxies, _notifier_count])
	get_tree().quit()


func _quad(at: Vector3) -> MeshInstance3D:
	var quad := MeshInstance3D.new()
	var mesh := QuadMesh.new()
	mesh.size = Vector2(0.8, 0.8)
	quad.mesh = mesh
	quad.position = at
	add_child(quad)
	return quad


func _setup_image() -> void:
	_image = Image.create_empty(SIDE, SIDE, false, Image.FORMAT_RGBAF)
	_image_tex = ImageTexture.create_from_image(_image)
	for value: float in [0.25, 0.75]:
		var image := Image.create_empty(SIDE, SIDE, false, Image.FORMAT_RGBAF)
		image.fill(Color(value, 1.0 - value, 0.5, 1.0))
		_bytes.append(image.get_data())

	var material := StandardMaterial3D.new()
	material.albedo_texture = _image_tex
	_quad(Vector3(-1, 0, 0)).material_override = material


# Each set_data() takes a fresh buffer, so the buffer the render thread may still read is freed at once.
func _step_image() -> void:
	for rep: int in _reps:
		var fresh: PackedByteArray = _bytes[rep % 2].duplicate()
		fresh[0] = rep # The write copies the shared buffer, so the image owns its buffer alone.
		_image.set_data(SIDE, SIDE, false, Image.FORMAT_RGBAF, fresh)
		_image_tex.update(_image)


func _setup_param() -> void:
	var shader := Shader.new()
	shader.code = PARAM_CODE
	_param_mat = ShaderMaterial.new()
	_param_mat.shader = shader
	_points.resize(64)
	_quad(Vector3(0, 0, 0)).material_override = _param_mat


# In place edits and a resize that moves the buffer, like the game's paths, then the same array again.
func _step_param() -> void:
	for rep: int in _reps:
		if rep % 2 == 0:
			_points.resize(16)
			_points.resize(64)

		for index: int in _points.size():
			_points[index] = Vector3(randf(), randf(), randf())

		_param_mat.set_shader_parameter(&"path", _points)


func _step_compile() -> void:
	if _compile_group >= 0:
		if not WorkerThreadPool.is_group_task_completed(_compile_group): return

		WorkerThreadPool.wait_for_group_task_completion(_compile_group)
		_compiled += _reps

	_compile_serial += 1
	_compile_group = WorkerThreadPool.add_group_task(_compile_one, _reps, -1, false, "MT repro compile")


# A unique code per task, so no shader is shared, each compile parses on the shared compiler of its kind.
func _compile_one(index: int) -> void:
	var serial: int = _compile_serial * 1000 + index
	var code: String
	match index % 3:
		0: code = SKY_CODE % [serial, serial, serial]
		1: code = PARTICLES_CODE % [serial, serial, serial, serial]
		_: code = FOG_CODE % [serial, serial, serial]

	var shader := Shader.new()
	shader.code = code
	shader.get_rid()


func _setup_proxy() -> void:
	_stage = SubViewport.new()
	_stage.size = Vector2i(256, 256)
	_stage.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	_stage.own_world_3d = true
	add_child(_stage)
	var camera := Camera3D.new()
	camera.position = Vector3(0, 0, 3)
	_stage.add_child(camera)
	var box := MeshInstance3D.new()
	box.mesh = BoxMesh.new()
	_stage.add_child(box)
	var material := StandardMaterial3D.new()
	material.albedo_texture = _stage.get_texture()
	_quad(Vector3(1, 0, 0)).material_override = material


# The resize makes the render thread rebuild the render target and update its proxies.
func _step_proxy() -> void:
	_stage.size = Vector2i(256, 256) if _frames % 2 == 0 else Vector2i(300, 200)
	var base: RID = RenderingServer.viewport_get_texture(_stage.get_viewport_rid())
	for rep: int in _reps:
		var proxy: RID = RenderingServer.texture_proxy_create(base)
		RenderingServer.free_rid(proxy)
		_proxies += 1


# Grows past several allocator chunks, then frees everything, so allocation and freeing overlap.
func _step_notifier() -> void:
	for rep: int in _reps * 8:
		_notifiers.append(RenderingServer.visibility_notifier_create())
		_notifier_count += 1

	if _notifiers.size() > 4000:
		for rid: RID in _notifiers:
			RenderingServer.free_rid(rid)

		_notifiers.clear()
	elif _frames % 3 == 0:
		for rep: int in mini(_reps * 4, _notifiers.size()):
			RenderingServer.free_rid(_notifiers.pop_back())
