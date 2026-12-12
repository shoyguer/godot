#!/usr/bin/env python3
"""Convert a Godot 4.8 project's texture imports to the streamed texture importer.

Only textures whose every use is a 3D material sampled with the material's UV are
converted. Godot 4.8 streams a StreamedTexture2D up from a coarse mip only when a
3D material that uses UV and holds the texture as a uniform is drawn: the forward
renderers compute the needed mip from the screen-space derivatives of uv_interp
(see TEXTURE_STREAMING in scene_forward_clustered.glsl and material_feedback in
material_storage.cpp). Triplanar StandardMaterial3D and ORMMaterial3D count too, since
the engine writes STREAMING_LOD for them (scene/resources/material.cpp), and so does
any shader that writes STREAMING_LOD itself. Any other use (2D/UI, decals, sprites,
particles, sky, UV2 lookups, shaders sampling with other coordinates, unknown script
use) would keep the texture blurry, so those textures are left untouched.

Usage:
    py texture_streaming_convert.py --project DIR [--report FILE] [--apply] [--checked RES_PATH ...]

--checked names textures whose GDScript uses a person read and found safe: the script
only puts them on 3D materials that sample with UV. Every other reason still counts.

Without --apply nothing in DIR is written. With --apply only the .import files of
SAFE textures are rewritten; the editor reimports them on the next scan.
"""

import argparse
import collections
import hashlib
import json
import os
import re
import struct
import sys
import time
import zlib

try:
	from compression import zstd as _zstd  # Python 3.14+.
except ImportError:  # pragma: no cover
	_zstd = None

IMAGE_EXTS = {"png", "jpg", "jpeg", "webp", "svg", "tga", "bmp", "exr", "hdr", "dds", "ktx", "ktx2"}
HDR_EXTS = {"exr", "hdr"}
TEXT_RES_EXTS = {"tscn", "tres", "escn"}
BIN_RES_EXTS = {"scn", "res"}
MATERIAL_EXT = "material"  # Text or binary.
GLTF_EXTS = {"gltf", "glb"}
UNPARSED_MODEL_EXTS = {"fbx", "blend", "dae"}
GENERIC_TEXT_EXTS = {"godot", "cfg", "json", "csv", "txt", "translation", "ini", "xml", "yaml", "yml"}

STREAMED_IMPORTER = "streamed_texture_2d"
STREAMED_TYPE = "StreamedTexture2D"
STREAMED_EXT = "stex"

# Options of ResourceImporterStreamedTexture::get_import_options(), in order, with defaults.
STREAMED_OPTIONS = [
	("compress/high_quality", "false"),
	("compress/hdr_compression", "1"),
	("compress/normal_map", "0"),
	("compress/channel_pack", "0"),
	("roughness/mode", "0"),
	("roughness/src_normal", '""'),
	("streaming/min_lod_override", "0"),
	("streaming/max_lod_override", "0"),
]
CARRIED_OPTIONS = {
	"compress/high_quality",
	"compress/hdr_compression",
	"compress/normal_map",
	"compress/channel_pack",
	"roughness/mode",
	"roughness/src_normal",
}

# ResourceImporterTexture options the streamed importer lacks, with the value that
# matches what the streamed importer does. None means "any value is fine".
TEXTURE_PARAM_RULES = {
	"compress/mode": "2",
	"compress/high_quality_mode": "0",
	"compress/lossy_quality": None,
	"compress/uastc_level": None,
	"compress/rdo_quality_loss": None,
	"mipmaps/generate": "true",
	"mipmaps/limit": "-1",
	"mipmaps/preserve_alpha_test_coverage": "false",
	"mipmaps/alpha_test_threshold": None,
	"process/channel_remap/red": "0",
	"process/channel_remap/green": "1",
	"process/channel_remap/blue": "2",
	"process/channel_remap/alpha": "3",
	"process/fix_alpha_border": None,  # Checked against the image's alpha below.
	"process/premult_alpha": "false",
	"process/normal_map_invert_y": "false",
	"process/hdr_as_srgb": "false",
	"process/hdr_clamp_exposure": "false",
	"process/size_limit": "0",
	"detect_3d/compress_to": None,
	"svg/scale": "1.0",
	"editor/scale_with_editor_scale": "false",
	"editor/convert_colors_with_editor_theme": "false",
}

# BaseMaterial3D texture slots always sampled with base_uv (UV1).
MATERIAL_UV1_SLOTS = {
	"albedo_texture", "orm_texture", "metallic_texture", "roughness_texture", "normal_texture",
	"bent_normal_texture", "rim_texture", "clearcoat_texture", "anisotropy_flowmap", "heightmap_texture",
	"subsurf_scatter_texture", "subsurf_scatter_transmittance_texture", "backlight_texture",
	"refraction_texture", "detail_mask",
}
# Slots that may switch to UV2 through a material flag.
MATERIAL_UV2_CAPABLE_SLOTS = {"ao_texture", "emission_texture", "detail_albedo", "detail_normal"}
BASE_MATERIAL_TYPES = {"StandardMaterial3D", "ORMMaterial3D"}
SET_TEXTURE_CONSTS = {
	"ALBEDO", "METALLIC", "ROUGHNESS", "NORMAL", "BENT_NORMAL", "RIM", "CLEARCOAT", "FLOWMAP",
	"HEIGHTMAP", "SUBSURFACE_SCATTERING", "SUBSURFACE_TRANSMITTANCE", "BACKLIGHT", "REFRACTION",
	"DETAIL_MASK", "ORM",
}

SKY_ENV_TYPES = {
	"PanoramaSkyMaterial", "ProceduralSkyMaterial", "PhysicalSkyMaterial", "Sky", "Environment",
	"CameraAttributesPractical", "CameraAttributesPhysical", "Compositor", "CompositorEffect",
}
PARTICLE_TYPES = {"ParticleProcessMaterial"}
UI_2D_TYPES = {
	"Theme", "StyleBoxTexture", "StyleBoxFlat", "StyleBoxLine", "StyleBoxEmpty", "AtlasTexture",
	"AnimatedTexture", "SpriteFrames", "TileSet", "TileSetAtlasSource", "TileSetScenesCollectionSource",
	"CanvasItemMaterial", "LabelSettings", "FontFile", "FontVariation", "SystemFont", "ImageTexture",
	"MeshTexture", "ButtonGroup", "Gradient", "GradientTexture1D", "GradientTexture2D", "CurveTexture",
	"BitMap", "PlaceholderTexture2D", "CanvasTexture", "Texture2DArray", "Cubemap", "CubemapArray",
	"Texture3D", "ImageTexture3D", "NoiseTexture2D", "PortableCompressedTexture2D",
}
DECAL_TYPES = {"Decal"}
SPRITE3D_TYPES = {"Sprite3D", "AnimatedSprite3D", "SpriteBase3D", "Label3D"}
PARTICLE_NODE_TYPES = {"GPUParticles3D", "CPUParticles3D", "GPUParticles2D", "CPUParticles2D"}

SHADER_FEEDBACK_HINTS = ("hint_screen_texture", "hint_depth_texture", "hint_normal_roughness_texture")

RES_TEXTURE_RE = re.compile(
	r"res://[^\"'\n\r<>|*?]*?\.(?:png|jpe?g|webp|svg|tga|bmp|exr|hdr|dds|ktx2?)\b", re.IGNORECASE)
UID_RE = re.compile(r"uid://[a-y0-8]+")
REF_RE = re.compile(r'(ExtResource|SubResource)\(\s*("(?:[^"\\]|\\.)*"|[^)\s]+)\s*\)')

# Reason codes, ordered by priority for the primary reason of a texture.
REASON_TEXT = collections.OrderedDict([
	("import_params", "import options the streamed importer cannot reproduce"),
	("binary_parse_failed", "referenced from a binary file that could not be parsed"),
	("parser_unresolved", "ExtResource() found in the file but not attributed to a property"),
	("node_2d_ui", "used directly by a 2D/Control node property"),
	("decal", "Decal texture"),
	("sprite3d", "Sprite3D / AnimatedSprite3D / Label3D"),
	("particles_node", "particles node property"),
	("node_property_3d", "used directly by a 3D node property (not through a material)"),
	("node_property_unknown", "used by a property of an instanced or unknown node"),
	("ui_2d_resource", "used by a 2D/UI resource (Theme, StyleBox, AtlasTexture, ...)"),
	("particle_process", "ParticleProcessMaterial texture"),
	("environment_sky", "Environment / Sky / panorama"),
	("animation", "keyed in an Animation"),
	("script_resource", "held by a scripted resource (unknown use)"),
	("other_resource", "held by another resource type"),
	("uv2_slot", "material slot sampled with UV2"),
	("billboard_material", "billboard material"),
	("material_non_slot", "material property that is not a UV texture slot"),
	("shader_not_spatial", "ShaderMaterial whose shader is not spatial"),
	("shader_sampling", "shader samples it with something other than texture(NAME, UV) in fragment()"),
	("shader_unresolved", "shader code could not be resolved"),
	("visual_shader", "VisualShader material"),
	("model_uv2", "model material samples it with a secondary UV set"),
	("unparsed_model", "named inside an FBX/Blend/DAE file that is not parsed"),
	("gdscript_reference", "loaded or referenced from GDScript (unknown use)"),
	("gdscript_dynamic_path", "GDScript builds paths under a matching prefix"),
	("string_path_reference", "path stored as a string in a resource/scene"),
	("scene_import_option", "named in a model's import options"),
	("project_settings_reference", "named in project.godot"),
	("other_text_reference", "named in another project file"),
	("imported_path_reference", "a resource loads its imported .ctex file directly (load_path)"),
	("no_uses_found", "no use found (left alone)"),
])


# ----------------------------------------------------------------------------
# Generic helpers.


def read_text(path):
	with open(path, "r", encoding="utf-8", errors="replace", newline="") as f:
		return f.read()


def read_bytes(path):
	with open(path, "rb") as f:
		return f.read()


def godot_unescape(s):
	"""Decodes a Godot text-format string body (between the quotes)."""
	if "\\" not in s:
		return s
	out = []
	i = 0
	n = len(s)
	simple = {"n": "\n", "t": "\t", "r": "\r", "b": "\b", "f": "\f", "a": "\a", "v": "\v", '"': '"', "'": "'", "\\": "\\"}
	while i < n:
		c = s[i]
		if c == "\\" and i + 1 < n:
			e = s[i + 1]
			if e in simple:
				out.append(simple[e])
				i += 2
				continue
			if e == "u" and i + 6 <= n:
				try:
					out.append(chr(int(s[i + 2:i + 6], 16)))
					i += 6
					continue
				except ValueError:
					pass
			if e == "U" and i + 8 <= n:
				try:
					out.append(chr(int(s[i + 2:i + 8], 16)))
					i += 8
					continue
				except ValueError:
					pass
			out.append(e)
			i += 2
			continue
		out.append(c)
		i += 1
	return "".join(out)


def skip_string(text, i):
	"""text[i] is a double quote. Returns (decoded_body, index_after_closing_quote)."""
	j = i + 1
	n = len(text)
	while j < n:
		c = text[j]
		if c == "\\":
			j += 2
			continue
		if c == '"':
			return godot_unescape(text[i + 1:j]), j + 1
		j += 1
	return godot_unescape(text[i + 1:]), n


def scan_value_end(text, i):
	"""Returns the end of a property value starting at i (newline at bracket depth 0)."""
	depth = 0
	n = len(text)
	while i < n:
		c = text[i]
		if c == '"':
			_, i = skip_string(text, i)
			continue
		if c in "([{":
			depth += 1
		elif c in ")]}":
			depth -= 1
		elif c == "\n" and depth <= 0:
			return i
		i += 1
	return n


def parse_scalar(raw):
	r = raw.strip()
	if r == "true":
		return True
	if r == "false":
		return False
	if r == "null":
		return None
	if r.startswith('"') and r.endswith('"') and len(r) >= 2:
		return godot_unescape(r[1:-1])
	if r.startswith('&"') and r.endswith('"'):
		return godot_unescape(r[2:-1])
	if re.fullmatch(r"-?\d+", r):
		return int(r)
	if re.fullmatch(r"-?\d+\.\d*(e[-+]?\d+)?|-?\d+e[-+]?\d+|-?inf|nan", r, re.IGNORECASE):
		try:
			return float(r)
		except ValueError:
			return None
	return None


def parse_header_fields(body):
	"""Parses 'tag key=value key=value' of a section header."""
	i = 0
	n = len(body)
	while i < n and not body[i].isspace():
		i += 1
	tag = body[:i]
	fields = {}
	while i < n:
		while i < n and body[i].isspace():
			i += 1
		m = re.compile(r"([A-Za-z_][A-Za-z0-9_]*)\s*=\s*").match(body, i)
		if not m:
			break
		key = m.group(1)
		j = m.end()
		start = j
		depth = 0
		while j < n:
			c = body[j]
			if c == '"':
				_, j = skip_string(body, j)
				continue
			if c in "([{":
				depth += 1
			elif c in ")]}":
				depth -= 1
			elif c.isspace() and depth <= 0:
				break
			j += 1
		fields[key] = body[start:j]
		i = j
	return tag, fields


def tokenize_sections(text):
	"""Splits Godot text resources / ConfigFiles into sections.

	Returns a list of (tag, fields, props) where props is a list of (key, raw_value)."""
	sections = []
	current = None
	i = 0
	n = len(text)
	key_re = re.compile(r"([^=\n]*?)\s*=")
	while i < n:
		c = text[i]
		if c in " \t\r\n":
			i += 1
			continue
		if c == ";":
			j = text.find("\n", i)
			i = n if j < 0 else j + 1
			continue
		if c == "[":
			j = i + 1
			while j < n:
				d = text[j]
				if d == '"':
					_, j = skip_string(text, j)
					continue
				if d == "]":
					break
				j += 1
			tag, fields = parse_header_fields(text[i + 1:j])
			current = (tag, fields, [])
			sections.append(current)
			i = j + 1
			continue
		if c == '"':
			key, j = skip_string(text, i)
			m = re.compile(r"\s*=").match(text, j)
			if not m:
				i = j
				continue
			j = m.end()
		else:
			m = key_re.match(text, i)
			if not m:
				j = text.find("\n", i)
				i = n if j < 0 else j + 1
				continue
			key = m.group(1).strip()
			j = m.end()
		while j < n and text[j] in " \t":
			j += 1
		end = scan_value_end(text, j)
		if current is None:
			current = ("", {}, [])
			sections.append(current)
		current[2].append((key, text[j:end]))
		i = end + 1
	return sections


def uid_text_to_id(text):
	if not text.startswith("uid://"):
		return None
	v = 0
	for ch in text[6:]:
		if "a" <= ch <= "y":
			v = v * 34 + (ord(ch) - ord("a"))
		elif "0" <= ch <= "8":
			v = v * 34 + (ord(ch) - ord("0") + 25)
		else:
			return None
	return v & 0x7FFFFFFFFFFFFFFF


def uid_id_to_text(v):
	if v is None or v < 0:
		return None
	chars = "abcdefghijklmnopqrstuvwxy012345678"
	out = []
	while True:
		out.append(chars[v % 34])
		v //= 34
		if v == 0:
			break
	return "uid://" + "".join(reversed(out))


def simplify_res_path(path):
	if not path.startswith("res://"):
		return path
	parts = []
	for p in path[6:].split("/"):
		if p in ("", "."):
			continue
		if p == "..":
			if parts:
				parts.pop()
			continue
		parts.append(p)
	return "res://" + "/".join(parts)


def res_dir(res_path):
	return res_path.rsplit("/", 1)[0] if "/" in res_path[6:] else "res://"


def join_res(base_dir, rel):
	rel = rel.replace("\\", "/")
	if rel.startswith("res://"):
		return simplify_res_path(rel)
	if base_dir.endswith("/"):
		return simplify_res_path(base_dir + rel)
	return simplify_res_path(base_dir + "/" + rel)


# ----------------------------------------------------------------------------
# Data model.


class Ref:
	__slots__ = ("kind", "key")

	def __init__(self, kind, key):
		self.kind = kind  # "ext", "sub" or "extpath".
		self.key = key


class PropInfo:
	__slots__ = ("ext", "sub", "strings", "scalar")

	def __init__(self):
		self.ext = []
		self.sub = []
		self.strings = []
		self.scalar = None


def propinfo_from_raw(raw):
	pi = PropInfo()
	pi.scalar = parse_scalar(raw)
	i = 0
	n = len(raw)
	while i < n:
		a = raw.find("Resource(", i)
		b = raw.find('"', i)
		if a < 0 and b < 0:
			break
		if a >= 0 and (b < 0 or a - 3 < b):
			start = a - 3
			m = REF_RE.match(raw, start) if start >= 0 else None
			if m:
				key = m.group(2)
				if key.startswith('"'):
					key = godot_unescape(key[1:-1])
				(pi.ext if m.group(1) == "ExtResource" else pi.sub).append(key)
				i = m.end()
				continue
			if b < 0 or b > a:
				i = a + 9
				continue
		s, i = skip_string(raw, b)
		pi.strings.append(s)
	return pi


def propinfo_from_value(v):
	pi = PropInfo()
	if isinstance(v, (bool, int, float, str)) or v is None:
		pi.scalar = v
	stack = [v]
	while stack:
		x = stack.pop()
		if isinstance(x, Ref):
			if x.kind == "ext":
				pi.ext.append(x.key)
			elif x.kind == "sub":
				pi.sub.append(x.key)
			else:
				pi.strings.append(x.key)
		elif isinstance(x, str):
			pi.strings.append(x)
		elif isinstance(x, (list, tuple)):
			stack.extend(x)
		elif isinstance(x, dict):
			stack.extend(x.keys())
			stack.extend(x.values())
	return pi


class Res:
	__slots__ = ("key", "type", "props", "script_class")

	def __init__(self, key, rtype):
		self.key = key
		self.type = rtype
		self.props = collections.OrderedDict()
		self.script_class = ""


class Node:
	__slots__ = ("name", "type", "instanced", "props")

	def __init__(self, name, ntype, instanced):
		self.name = name
		self.type = ntype
		self.instanced = instanced
		self.props = collections.OrderedDict()


class Doc:
	def __init__(self, res_path, fmt):
		self.path = res_path
		self.format = fmt  # "text" or "binary".
		self.uid = None
		self.main_type = ""
		self.ext = collections.OrderedDict()  # key -> (type, path, uid_text)
		self.resources = collections.OrderedDict()  # key -> Res
		self.main_key = None
		self.nodes = []
		self.error = None


# ----------------------------------------------------------------------------
# Text resources.


def parse_text_doc(res_path, text):
	doc = Doc(res_path, "text")
	sections = tokenize_sections(text)
	for tag, fields, props in sections:
		if tag in ("gd_scene", "gd_resource"):
			doc.main_type = parse_scalar(fields.get("type", '""')) or ("PackedScene" if tag == "gd_scene" else "")
			u = parse_scalar(fields.get("uid", '""'))
			doc.uid = u or None
			script_class = parse_scalar(fields.get("script_class", '""')) or ""
			if tag == "gd_resource":
				main = Res("__main__", doc.main_type)
				main.script_class = script_class
				doc.resources["__main__"] = main
				doc.main_key = "__main__"
			continue
		if tag == "ext_resource":
			key = fields.get("id", "")
			key = parse_scalar(key) if key.startswith('"') else key
			rtype = parse_scalar(fields.get("type", '""')) or ""
			path = parse_scalar(fields.get("path", '""')) or ""
			if path and not path.startswith("res://") and "://" not in path:
				path = join_res(res_dir(res_path), path)
			uid = parse_scalar(fields.get("uid", '""')) or None
			doc.ext[str(key)] = (rtype, path, uid)
			continue
		if tag == "sub_resource":
			key = fields.get("id", "")
			key = parse_scalar(key) if key.startswith('"') else key
			r = Res(str(key), parse_scalar(fields.get("type", '""')) or "")
			for k, raw in props:
				r.props[k] = propinfo_from_raw(raw)
			doc.resources[str(key)] = r
			continue
		if tag == "resource":
			r = doc.resources.get("__main__")
			if r is None:
				r = Res("__main__", doc.main_type)
				doc.resources["__main__"] = r
				doc.main_key = "__main__"
			for k, raw in props:
				r.props[k] = propinfo_from_raw(raw)
			continue
		if tag == "node":
			ntype = parse_scalar(fields.get("type", '""')) or ""
			instanced = "instance" in fields or "instance_placeholder" in fields
			node = Node(parse_scalar(fields.get("name", '""')) or "", ntype, instanced or not ntype)
			for k, raw in props:
				node.props[k] = propinfo_from_raw(raw)
			if "instance" in fields:
				node.props["__instance__"] = propinfo_from_raw(fields["instance"])
			doc.nodes.append(node)
			continue
		# connection, editable and others carry no resources we care about.
	return doc


# ----------------------------------------------------------------------------
# Binary resources (.res/.scn and binary .material).


class BinError(Exception):
	pass


def decompress_rscc(data):
	"""Decodes a FileAccessCompressed stream that follows the 'RSCC' magic."""
	mode, block_size, total = struct.unpack_from("<III", data, 4)
	count = total // block_size + 1
	sizes = struct.unpack_from("<%dI" % count, data, 16)
	off = 16 + 4 * count
	out = bytearray()
	for s in sizes:
		blk = data[off:off + s]
		off += s
		if mode == 2:
			if _zstd is None:
				raise BinError("zstd not available in this Python")
			out += _zstd.decompress(blk)
		elif mode in (1, 3):
			out += zlib.decompress(blk, 47)
		else:
			raise BinError("unsupported compression mode %d" % mode)
	return bytes(out[:total])


class BinReader:
	def __init__(self, data, pos, big_endian, real_double):
		self.d = data
		self.p = pos
		self.e = ">" if big_endian else "<"
		self.real_double = real_double
		self.string_map = []
		self.internal_paths = []
		self.ver_format = 6

	def u16(self):
		v = struct.unpack_from(self.e + "H", self.d, self.p)[0]
		self.p += 2
		return v

	def u32(self):
		v = struct.unpack_from(self.e + "I", self.d, self.p)[0]
		self.p += 4
		return v

	def i32(self):
		v = struct.unpack_from(self.e + "i", self.d, self.p)[0]
		self.p += 4
		return v

	def u64(self):
		v = struct.unpack_from(self.e + "Q", self.d, self.p)[0]
		self.p += 8
		return v

	def i64(self):
		v = struct.unpack_from(self.e + "q", self.d, self.p)[0]
		self.p += 8
		return v

	def f32(self):
		v = struct.unpack_from(self.e + "f", self.d, self.p)[0]
		self.p += 4
		return v

	def f64(self):
		v = struct.unpack_from(self.e + "d", self.d, self.p)[0]
		self.p += 8
		return v

	def real(self):
		return self.f64() if self.real_double else self.f32()

	def skip(self, n):
		self.p += n
		if self.p > len(self.d):
			raise BinError("unexpected end of data")

	def ustr(self):
		n = self.u32()
		if n > len(self.d) - self.p:
			raise BinError("bad string length")
		s = self.d[self.p:self.p + n]
		self.p += n
		return s.split(b"\0", 1)[0].decode("utf-8", "replace")

	def sname(self):
		idx = self.u32()
		if idx & 0x80000000:
			n = idx & 0x7FFFFFFF
			s = self.d[self.p:self.p + n]
			self.p += n
			return s.split(b"\0", 1)[0].decode("utf-8", "replace")
		if idx >= len(self.string_map):
			raise BinError("bad string index")
		return self.string_map[idx]

	def variant(self):
		t = self.u32()
		rs = 8 if self.real_double else 4
		if t == 1:
			return None
		if t == 2:
			return bool(self.u32())
		if t == 3:
			return self.i32()
		if t == 40:
			return self.i64()
		if t == 4:
			return self.real()
		if t == 41:
			return self.f64()
		if t in (5, 44):
			return self.ustr()
		fixed_reals = {10: 2, 11: 4, 12: 3, 50: 4, 13: 4, 14: 4, 15: 6, 18: 6, 16: 9, 17: 12, 52: 16}
		if t in fixed_reals:
			self.skip(fixed_reals[t] * rs)
			return 0
		fixed_ints = {45: 2, 46: 4, 47: 3, 51: 4}
		if t in fixed_ints:
			self.skip(fixed_ints[t] * 4)
			return 0
		if t == 20:
			self.skip(16)
			return 0
		if t == 22:
			names = self.u16()
			subs = self.u16()
			subs &= 0x7FFF
			if self.ver_format < 3:
				subs += 1
			for _ in range(names + subs):
				self.sname()
			return 0
		if t == 23:
			self.skip(4)
			return 0
		if t == 24:
			ot = self.u32()
			if ot == 0:
				return None
			if ot == 2:
				idx = self.u32()
				if idx < len(self.internal_paths):
					return Ref("sub", self.internal_paths[idx])
				return Ref("sub", "#%d" % idx)
			if ot == 1:
				self.ustr()
				path = self.ustr()
				return Ref("extpath", path)
			if ot == 3:
				return Ref("ext", str(self.u32()))
			raise BinError("bad object type %d" % ot)
		if t in (42, 43):
			return None
		if t == 26:
			n = self.u32() & 0x7FFFFFFF
			d = {}
			for i in range(n):
				k = self.variant()
				v = self.variant()
				try:
					d[k] = v
				except TypeError:
					d[("#key", i)] = v
					d[("#k", i)] = k
			return d
		if t == 30:
			n = self.u32() & 0x7FFFFFFF
			return [self.variant() for _ in range(n)]
		if t == 31:
			n = self.u32()
			self.skip(n)
			pad = 4 - (n % 4)
			if pad < 4:
				self.skip(pad)
			return 0
		if t == 32:
			n = self.u32()
			v = list(struct.unpack_from(self.e + "%di" % n, self.d, self.p))
			self.p += 4 * n
			return v
		if t in (48, 49):
			n = self.u32()
			self.skip(8 * n)
			return 0
		if t == 33:
			n = self.u32()
			self.skip(4 * n)
			return 0
		if t == 34:
			n = self.u32()
			return [self.ustr() for _ in range(n)]
		if t == 37:
			n = self.u32()
			self.skip(2 * rs * n)
			return 0
		if t == 35:
			n = self.u32()
			self.skip(3 * rs * n)
			return 0
		if t == 36:
			n = self.u32()
			self.skip(16 * n)
			return 0
		if t == 53:
			n = self.u32()
			self.skip(4 * rs * n)
			return 0
		raise BinError("unknown variant type %d" % t)


def parse_binary_doc(res_path, raw):
	doc = Doc(res_path, "binary")
	if raw[:4] == b"RSCC":
		data = decompress_rscc(raw)
		pos = 0
	elif raw[:4] == b"RSRC":
		data = raw
		pos = 4
	else:
		raise BinError("not a binary resource")
	big_endian = struct.unpack_from("<I", data, pos)[0] != 0
	r = BinReader(data, pos + 4, big_endian, False)
	r.u32()  # use_real64
	r.u32()  # major
	r.u32()  # minor
	r.ver_format = r.u32()
	doc.main_type = r.ustr()
	r.u64()  # import md5 offset
	flags = r.u32()
	r.real_double = bool(flags & 4)
	uid = r.u64()
	if flags & 2:
		doc.uid = uid_id_to_text(uid & 0x7FFFFFFFFFFFFFFF)
	if flags & 8:
		r.ustr()
	r.skip(11 * 4)
	r.string_map = [r.ustr() for _ in range(r.u32())]
	for i in range(r.u32()):
		etype = r.ustr()
		epath = r.ustr()
		euid = None
		if flags & 2:
			u = r.i64()
			if u >= 0:
				euid = uid_id_to_text(u)
		if epath and "://" not in epath:
			epath = join_res(res_dir(res_path), epath)
		doc.ext[str(i)] = (etype, epath, euid)
	internal = []
	for _ in range(r.u32()):
		ipath = r.ustr()
		off = r.u64()
		internal.append((ipath, off))
	r.internal_paths = [p for p, _ in internal]
	for idx, (ipath, off) in enumerate(internal):
		r.p = off
		rtype = r.ustr()
		res = Res(ipath, rtype)
		for _ in range(r.u32()):
			name = r.sname()
			value = r.variant()
			if name == "_bundled" and isinstance(value, dict):
				res.props[name] = value  # Raw, decoded below.
			else:
				res.props[name] = propinfo_from_value(value)
		doc.resources[ipath] = res
		if idx == len(internal) - 1:
			doc.main_key = ipath
	main = doc.resources.get(doc.main_key)
	if main is not None and isinstance(main.props.get("_bundled"), dict):
		_decode_bundled(doc, main.props.pop("_bundled"))
	for res in doc.resources.values():
		for k, v in list(res.props.items()):
			if not isinstance(v, PropInfo):
				res.props[k] = propinfo_from_value(v)
	return doc


def _decode_bundled(doc, bundle):
	names = bundle.get("names") or []
	variants = bundle.get("variants") or []
	nodes = bundle.get("nodes") or []
	count = bundle.get("node_count") or 0
	if not isinstance(nodes, list):
		raise BinError("packed scene nodes not decoded")
	idx = 0
	for _ in range(count):
		idx += 2  # parent, owner
		ntype = nodes[idx]
		idx += 1
		name_index = nodes[idx] & ((1 << 18) - 1)
		idx += 1
		instance = nodes[idx]
		idx += 1
		pc = nodes[idx]
		idx += 1
		type_name = "" if ntype in (0x7FFFFFFF, -1) or ntype >= len(names) else names[ntype]
		node_name = names[name_index] if name_index < len(names) else ""
		instanced = ntype == 0x7FFFFFFF or instance not in (-1, 0x7FFFFFFF) and instance >= 0
		node = Node(node_name, type_name, instanced or not type_name)
		for _ in range(pc):
			pname = nodes[idx] & ((1 << 30) - 1)
			pval = nodes[idx + 1]
			idx += 2
			key = names[pname] if pname < len(names) else "?"
			value = variants[pval] if 0 <= pval < len(variants) else None
			node.props[key] = propinfo_from_value(value)
		gc = nodes[idx]
		idx += 1 + gc
		doc.nodes.append(node)
	# Variants not reached through node properties (e.g. connection binds) are still uses.
	reached = set()
	for node in doc.nodes:
		for pi in node.props.values():
			reached.update(pi.ext)
	leftover = Node("<scene variants>", "", True)
	leftover_pi = propinfo_from_value(variants)
	leftover_pi.ext = [e for e in leftover_pi.ext if e not in reached]
	leftover_pi.strings = []
	if leftover_pi.ext:
		leftover.props["<unassigned variants>"] = leftover_pi
		doc.nodes.append(leftover)


# ----------------------------------------------------------------------------
# Shaders.


def strip_shader_comments(code):
	out = []
	i = 0
	n = len(code)
	while i < n:
		if code.startswith("//", i):
			j = code.find("\n", i)
			i = n if j < 0 else j
			continue
		if code.startswith("/*", i):
			j = code.find("*/", i + 2)
			seg = code[i:n if j < 0 else j + 2]
			out.append("\n" * seg.count("\n"))
			i = n if j < 0 else j + 2
			continue
		out.append(code[i])
		i += 1
	return "".join(out)


class ShaderInfo:
	def __init__(self):
		self.error = None
		self.shader_type = ""
		self.uniforms = {}  # name -> (safe: True/False/None, reason, detail)


def shader_function_ranges(code):
	ranges = []
	depth = 0
	start = None
	fname = None
	for i, c in enumerate(code):
		if c == "{":
			if depth == 0:
				m = re.search(r"(\w+)\s*\(([^()]*)\)\s*$", code[max(0, i - 400):i])
				fname = m.group(1) if m else None
				start = i
			depth += 1
		elif c == "}":
			depth -= 1
			if depth == 0 and start is not None:
				ranges.append((start, i, fname))
				start = None
	return ranges


class ShaderResolver:
	def __init__(self, project):
		self.project = project
		self.cache = {}

	def expand(self, code, base_dir, seen):
		code = strip_shader_comments(code)
		out = []
		for line in code.split("\n"):
			m = re.match(r'\s*#include\s+"([^"]+)"', line)
			if m:
				inc = join_res(base_dir, m.group(1))
				if inc in seen:
					continue
				abs_path = self.project.abs_path(inc)
				if not os.path.isfile(abs_path):
					raise ValueError("missing include " + inc)
				seen.add(inc)
				out.append(self.expand(read_text(abs_path), res_dir(inc), seen))
				continue
			out.append(line)
		return "\n".join(out)

	def analyze(self, key, code, base_dir):
		if key in self.cache:
			return self.cache[key]
		info = ShaderInfo()
		self.cache[key] = info
		try:
			full = self.expand(code, base_dir, set())
		except (ValueError, OSError) as e:
			info.error = str(e)
			return info
		m = re.search(r"\bshader_type\s+(\w+)", full)
		info.shader_type = m.group(1) if m else ""
		defines_uv = any(re.search(r"\bUV\b", line) for line in full.split("\n") if line.strip().startswith("#define"))
		funcs = shader_function_ranges(full)
		# A shader that writes STREAMING_LOD tells the engine the detail it needs, whatever UV it samples with.
		writes_lod = any(f == "fragment" and re.search(r"\bSTREAMING_LOD\s*=", full[s:e]) for s, e, f in funcs)
		decl_re = re.compile(
			r"\b(?:global\s+|instance\s+)?uniform\s+(?:(?:highp|mediump|lowp)\s+)?(\w+)\s+(\w+)\s*(\[[^\]]*\])?\s*(?::\s*([^;=]*))?(?:=[^;]*)?;")
		for dm in decl_re.finditer(full):
			utype, name, array, hints = dm.group(1), dm.group(2), dm.group(3), dm.group(4) or ""
			if not utype.startswith(("sampler", "isampler", "usampler")):
				continue
			if info.shader_type != "spatial":
				info.uniforms[name] = (False, "shader_not_spatial", "shader_type " + (info.shader_type or "?"))
				continue
			if any(h in hints for h in SHADER_FEEDBACK_HINTS):
				info.uniforms[name] = (None, "", "screen/depth hint uniform")
				continue
			if utype != "sampler2D" or array:
				info.uniforms[name] = (False, "shader_sampling", "uniform is %s%s" % (utype, array or ""))
				continue
			if defines_uv or any(re.search(r"\b%s\b" % re.escape(name), line) for line in full.split("\n") if line.strip().startswith("#define")):
				info.uniforms[name] = (False, "shader_sampling", "#define touches UV or the sampler")
				continue
			if writes_lod:
				in_vertex = any(f == "vertex" and re.search(r"\b%s\b" % re.escape(name), full[s:e]) for s, e, f in funcs)
				info.uniforms[name] = (
					(False, "shader_sampling", "sampled in vertex()") if in_vertex
					else (True, "shader_streaming_lod", "the shader writes STREAMING_LOD"))
				continue
			bad = None
			uses = 0
			for um in re.finditer(r"\b%s\b" % re.escape(name), full):
				if dm.start() <= um.start() < dm.end():
					continue
				uses += 1
				fn = None
				for s, e, f in funcs:
					if s < um.start() < e:
						fn = f
						break
				before = full[max(0, um.start() - 64):um.start()]
				after = full[um.end():um.end() + 64]
				# A positive bias only asks for less detail than the feedback loads.
				ok_call = re.search(r"\btexture\s*\(\s*$", before) and re.match(r"\s*,\s*UV\s*(?:,\s*\d+(?:\.\d*)?\s*)?\)", after)
				# Reading the size samples nothing.
				ok_call = ok_call or re.search(r"\btextureSize\s*\(\s*$", before)
				if fn != "fragment" or not ok_call:
					line_start = full.rfind("\n", 0, um.start()) + 1
					line_end = full.find("\n", um.end())
					snippet = full[line_start:line_end if line_end >= 0 else len(full)].strip()
					bad = "in %s(): %s" % (fn or "global", snippet[:120])
					break
			if bad:
				info.uniforms[name] = (False, "shader_sampling", bad)
			elif uses == 0:
				info.uniforms[name] = (None, "", "uniform never sampled")
			else:
				info.uniforms[name] = (True, "shader_uv", "texture(%s, UV) in fragment()" % name)
		return info


# ----------------------------------------------------------------------------
# Project scan.


class Texture:
	def __init__(self, res_path, import_abs):
		self.res = res_path
		self.import_abs = import_abs
		self.importer = ""
		self.type = ""
		self.uid = None
		self.uid_line = None
		self.remap = collections.OrderedDict()
		self.params = collections.OrderedDict()
		self.deps = collections.OrderedDict()
		self.uses = []  # (safe: True/False/None, reason, where, detail)
		self.param_issues = []
		self.status = ""
		self.reasons = []


class Project:
	def __init__(self, root):
		self.root = os.path.abspath(root)
		self.files = []  # res paths
		self.textures = {}  # res path -> Texture
		self.uid_to_path = {}
		self.texture_uid = {}  # uid text -> texture res path
		self.texture_lower = {}  # lower-case res path -> texture res path
		self.docs = {}
		self.shaders = ShaderResolver(self)
		self.warnings = []
		self.type_deps = []
		self.compressed_ext_refs = []

	def abs_path(self, res_path):
		return os.path.join(self.root, res_path[6:].replace("/", os.sep))

	def res_path(self, abs_path):
		rel = os.path.relpath(abs_path, self.root).replace(os.sep, "/")
		return "res://" + rel

	# -- Walk.

	def walk(self):
		for dirpath, dirnames, filenames in os.walk(self.root):
			keep = []
			for d in sorted(dirnames):
				full = os.path.join(dirpath, d)
				if d.startswith("."):
					continue
				if os.path.exists(os.path.join(full, ".gdignore")) or os.path.exists(os.path.join(full, "project.godot")):
					continue
				keep.append(d)
			dirnames[:] = keep
			for f in sorted(filenames):
				if f.startswith("."):
					continue
				self.files.append(self.res_path(os.path.join(dirpath, f)))

	# -- Imports and UIDs.

	def load_imports(self):
		for res in self.files:
			if res.endswith(".uid"):
				try:
					u = read_text(self.abs_path(res)).strip()
					if u.startswith("uid://"):
						self.uid_to_path[u] = res[:-4]
				except OSError:
					pass
				continue
			if not res.endswith(".import"):
				continue
			src = res[:-7]
			ext = src.rsplit(".", 1)[-1].lower() if "." in src else ""
			try:
				text = read_text(self.abs_path(res))
			except OSError:
				continue
			sections = tokenize_sections(text)
			remap = collections.OrderedDict()
			params = collections.OrderedDict()
			deps = collections.OrderedDict()
			for tag, _, props in sections:
				target = {"remap": remap, "params": params, "deps": deps}.get(tag)
				if target is not None:
					for k, v in props:
						target[k] = v
			uid = parse_scalar(remap.get("uid", '""')) or None
			if uid:
				self.uid_to_path[uid] = src
			importer = parse_scalar(remap.get("importer", '""')) or ""
			if importer in ("texture", STREAMED_IMPORTER) and ext in IMAGE_EXTS:
				t = Texture(src, self.abs_path(res))
				t.importer = importer
				t.type = parse_scalar(remap.get("type", '""')) or ""
				t.uid = uid
				t.remap = remap
				t.params = params
				t.deps = deps
				for line in text.split("\n"):
					if line.startswith("uid="):
						t.uid_line = line.rstrip("\r")
						break
				self.textures[src] = t
				self.texture_lower[src.lower()] = src
				if uid:
					self.texture_uid[uid] = src

	def resolve_texture(self, path, uid):
		if uid and uid in self.texture_uid:
			return self.texture_uid[uid]
		if path:
			p = simplify_res_path(path)
			if p in self.textures:
				return p
			if p.startswith("uid://") and p in self.texture_uid:
				return self.texture_uid[p]
		return None

	def resolve_model_texture(self, path):
		"""Model files name images by relative path; Windows opens them case-insensitively."""
		return self.resolve_texture(path, None) or self.texture_lower.get(simplify_res_path(path).lower())

	def resolve_path(self, path, uid):
		if uid and uid in self.uid_to_path:
			return self.uid_to_path[uid]
		if path and path.startswith("uid://"):
			return self.uid_to_path.get(path, path)
		return path

	def add_use(self, tex_path, safe, reason, where, detail=""):
		t = self.textures.get(tex_path)
		if t is not None:
			t.uses.append((safe, reason, where, detail))

	def textures_in_string(self, s, base_dir=None):
		found = set()
		for m in RES_TEXTURE_RE.finditer(s):
			p = self.resolve_texture(m.group(0), None)
			if p:
				found.add(p)
		for m in UID_RE.finditer(s):
			p = self.texture_uid.get(m.group(0))
			if p:
				found.add(p)
		if base_dir and not found and "://" not in s and "." in s:
			ext = s.rsplit(".", 1)[-1].lower()
			if ext in IMAGE_EXTS and len(s) < 260 and "\n" not in s:
				p = self.resolve_texture(join_res(base_dir, s), None)
				if p:
					found.add(p)
		return found

	# -- Resource documents.

	def load_doc(self, res_path):
		if res_path in self.docs:
			return self.docs[res_path]
		doc = None
		abs_path = self.abs_path(res_path)
		try:
			raw = read_bytes(abs_path)
		except OSError:
			self.docs[res_path] = None
			return None
		try:
			if raw[:4] in (b"RSRC", b"RSCC"):
				doc = parse_binary_doc(res_path, raw)
			else:
				doc = parse_text_doc(res_path, raw.decode("utf-8", "replace").replace("\r\n", "\n"))
		except (BinError, struct.error, IndexError, ValueError, KeyError, TypeError) as e:
			doc = Doc(res_path, "binary" if raw[:4] in (b"RSRC", b"RSCC") else "text")
			doc.error = "%s: %s" % (type(e).__name__, e)
			doc.raw = raw
		self.docs[res_path] = doc
		return doc

	def shader_info_for(self, doc, prop):
		"""Resolves the shader of a ShaderMaterial property and returns (ShaderInfo or None, error_reason)."""
		if prop is None:
			return None, ("shader_unresolved", "ShaderMaterial without shader")
		for key in prop.ext:
			ent = doc.ext.get(key)
			if not ent:
				continue
			spath = self.resolve_path(ent[1], ent[2])
			if spath.endswith((".gdshader", ".shader")):
				abs_path = self.abs_path(spath)
				if not os.path.isfile(abs_path):
					return None, ("shader_unresolved", "missing " + spath)
				return self.shaders.analyze(spath, read_text(abs_path), res_dir(spath)), None
			sdoc = self.load_doc(spath)
			if sdoc is None or sdoc.error:
				return None, ("shader_unresolved", "cannot read " + spath)
			main = sdoc.resources.get(sdoc.main_key) if sdoc.main_key else None
			if main is None:
				return None, ("shader_unresolved", "no shader in " + spath)
			if main.type.startswith("VisualShader"):
				return None, ("visual_shader", spath)
			code = main.props.get("code")
			if code is None or not isinstance(code.scalar, str):
				return None, ("shader_unresolved", "no code in " + spath)
			return self.shaders.analyze(spath, code.scalar, res_dir(spath)), None
		for key in prop.sub:
			sub = doc.resources.get(key)
			if sub is None:
				continue
			if sub.type.startswith("VisualShader"):
				return None, ("visual_shader", "%s::%s" % (doc.path, key))
			code = sub.props.get("code")
			if code is None or not isinstance(code.scalar, str):
				return None, ("shader_unresolved", "embedded shader without code")
			return self.shaders.analyze("%s::%s" % (doc.path, key), code.scalar, res_dir(doc.path)), None
		return None, ("shader_unresolved", "shader reference not found")

	def classify_resource_use(self, doc, res, prop_name):
		"""Returns (safe, reason, detail) for a texture held by a resource property."""
		rtype = res.type
		if rtype in BASE_MATERIAL_TYPES:
			def flag(name):
				p = res.props.get(name)
				return p.scalar if p is not None else None
			if prop_name not in MATERIAL_UV1_SLOTS and prop_name not in MATERIAL_UV2_CAPABLE_SLOTS:
				return False, "material_non_slot", prop_name
			bb = flag("billboard_mode")
			if bb not in (None, 0):
				return False, "billboard_material", "billboard_mode=%s" % bb
			uv2 = False
			if prop_name == "ao_texture" and flag("ao_on_uv2") is True:
				uv2 = True
			if prop_name == "emission_texture" and flag("emission_on_uv2") is True:
				uv2 = True
			if prop_name in ("detail_albedo", "detail_normal") and flag("detail_uv_layer") not in (None, 0):
				uv2 = True
			if uv2:
				return False, "uv2_slot", prop_name
			# Triplanar materials write STREAMING_LOD from the triplanar position.
			return True, "material_slot", "%s.%s" % (rtype, prop_name)
		if rtype == "ShaderMaterial":
			if not prop_name.startswith(("shader_parameter/", "shader_param/")):
				return False, "material_non_slot", prop_name
			uname = prop_name.split("/", 1)[1]
			info, err = self.shader_info_for(doc, res.props.get("shader"))
			if err:
				return False, err[0], err[1]
			if info.error:
				return False, "shader_unresolved", info.error
			if info.shader_type != "spatial":
				return False, "shader_not_spatial", "shader_type " + (info.shader_type or "?")
			if uname not in info.uniforms:
				return None, "", "stale shader parameter " + uname
			safe, reason, detail = info.uniforms[uname]
			return safe, reason, detail
		if rtype in PARTICLE_TYPES:
			return False, "particle_process", prop_name
		if rtype in SKY_ENV_TYPES:
			return False, "environment_sky", "%s.%s" % (rtype, prop_name)
		if rtype == "Animation" or rtype.startswith("AnimationLibrary"):
			return False, "animation", rtype
		if rtype in UI_2D_TYPES or rtype.startswith(("StyleBox", "Font", "Theme")):
			return False, "ui_2d_resource", "%s.%s" % (rtype, prop_name)
		if rtype == "Resource" or "script" in res.props or res.script_class:
			return False, "script_resource", "%s.%s" % (res.script_class or rtype, prop_name)
		return False, "other_resource", "%s.%s" % (rtype, prop_name)

	@staticmethod
	def classify_node_use(node, prop_name):
		ntype = node.type
		if node.instanced or not ntype:
			return False, "node_property_unknown", "%s.%s" % (node.name, prop_name)
		if ntype in DECAL_TYPES:
			return False, "decal", "%s.%s" % (node.name, prop_name)
		if ntype in SPRITE3D_TYPES:
			return False, "sprite3d", "%s(%s).%s" % (node.name, ntype, prop_name)
		if ntype in PARTICLE_NODE_TYPES:
			return False, "particles_node", "%s(%s).%s" % (node.name, ntype, prop_name)
		if ntype.endswith("3D") or ntype in ("WorldEnvironment", "GridMap", "CSGMesh3D"):
			return False, "node_property_3d", "%s(%s).%s" % (node.name, ntype, prop_name)
		return False, "node_2d_ui", "%s(%s).%s" % (node.name, ntype, prop_name)

	def scan_doc(self, res_path):
		doc = self.load_doc(res_path)
		if doc is None:
			return
		if doc.error:
			raw = getattr(doc, "raw", b"")
			text = raw.decode("latin-1")
			if raw[:4] == b"RSCC":
				try:
					text = decompress_rscc(raw).decode("latin-1")
				except (BinError, zlib.error, struct.error, ValueError) as e:
					self.warnings.append("%s: cannot decompress (%s)" % (res_path, e))
			for p in self.textures_in_string(text):
				self.add_use(p, False, "binary_parse_failed", res_path, doc.error)
			self.warnings.append("%s: %s" % (res_path, doc.error))
			return
		tex_ext = {}
		for key, (etype, epath, euid) in doc.ext.items():
			p = self.resolve_texture(epath, euid)
			if p:
				tex_ext[key] = p
				if etype == "CompressedTexture2D":
					self.compressed_ext_refs.append((res_path, p))
		used_keys = set()

		def handle(pi, classify, where_prefix):
			for key in pi.ext:
				if key in tex_ext:
					used_keys.add(key)
					safe, reason, detail = classify()
					self.add_use(tex_ext[key], safe, reason, where_prefix, detail)
			for s in pi.strings:
				for p in self.textures_in_string(s):
					self.add_use(p, False, "string_path_reference", where_prefix, s[:120] if len(s) < 200 else "(long string)")

		for res in doc.resources.values():
			for pname, pi in res.props.items():
				if res.type in ("Shader", "ShaderInclude") and pname == "code":
					continue
				where = "%s [%s %s].%s" % (res_path, res.type, res.key, pname)
				handle(pi, lambda res=res, pname=pname: self.classify_resource_use(doc, res, pname), where)
		for node in doc.nodes:
			for pname, pi in node.props.items():
				where = "%s [node %s].%s" % (res_path, node.name, pname)
				handle(pi, lambda node=node, pname=pname: self.classify_node_use(node, pname), where)
		raw_text = None
		for key, p in tex_ext.items():
			if key in used_keys:
				continue
			if doc.format == "text":
				if raw_text is None:
					raw_text = read_text(self.abs_path(res_path))
				# The id is written somewhere besides its declaration: the parser missed a use.
				if re.search(r'ExtResource\(\s*"?%s"?\s*\)' % re.escape(key), raw_text):
					self.add_use(p, False, "parser_unresolved", res_path, "ExtResource(%s) not attributed to a property" % key)
					continue
			self.add_use(p, None, "declared_unused", res_path, "ext_resource id %s is never used" % key)

	# -- GDScript.

	def scan_scripts(self):
		scripts = [f for f in self.files if f.endswith(".gd")]
		masked = {}
		strings = {}
		for res in scripts:
			try:
				text = read_text(self.abs_path(res)).replace("\r\n", "\n")
			except OSError:
				continue
			m, lits = gd_mask(text)
			masked[res] = m
			strings[res] = (text, lits)
		all_masked = "\n".join(masked.values())
		safe_texture_refs = collections.defaultdict(set)
		for res in scripts:
			if res not in strings:
				continue
			text, lits = strings[res]
			code = masked[res]
			lines = text.split("\n")
			code_lines = code.split("\n")
			base = res_dir(res)
			for start, end, value, line_no in lits:
				# Dynamic paths: "res://dir/" + x, "res://a/%s.png" % x, "res://a".path_join(x).
				after = code[end:end + 24]
				dynamic = re.match(r"\s*(\+|%|\.path_join\()", after) or re.search(r"%[sd]|\{\w*\}", value)
				if value.startswith("res://") and dynamic:
					prefix = re.split(r"%[sd]|\{\w*\}", value, maxsplit=1)[0]
					if len(prefix.rstrip("/")) <= len("res:/"):
						self.warnings.append("%s:%d: dynamic path with no folder prefix: %s" % (res, line_no, value[:120]))
					else:
						for tp in self.textures:
							if tp.startswith(prefix) and tp != prefix:
								self.add_use(tp, False, "gdscript_dynamic_path", "%s:%d" % (res, line_no), value[:120])
				found = self.textures_in_string(value, base)
				if not found:
					continue
				line = lines[line_no - 1] if line_no - 1 < len(lines) else ""
				code_line = code_lines[line_no - 1] if line_no - 1 < len(code_lines) else ""
				for tp in found:
					safe, reason, detail = self.classify_script_ref(res, code_line, line, lines, code, all_masked)
					self.add_use(tp, safe, reason, "%s:%d" % (res, line_no), detail)
					safe_texture_refs[res].add(tp)
		# Scripts that depend on the concrete texture class.
		dep_re = re.compile(r"\bCompressedTexture2D\b|\bload_path\b|\bget_load_path\s*\(")
		for res in scripts:
			if res not in masked:
				continue
			text, lits = strings[res]
			code_lines = masked[res].split("\n")
			lines = text.split("\n")
			for i, cl in enumerate(code_lines):
				if dep_re.search(cl):
					self.type_deps.append((res, i + 1, lines[i].strip()[:160], "code"))
			for start, end, value, line_no in lits:
				if value == "CompressedTexture2D":
					self.type_deps.append((res, line_no, lines[line_no - 1].strip()[:160], "string"))
		self.script_texture_refs = safe_texture_refs

	def classify_script_ref(self, res, code_line, line, lines, code, all_masked):
		slot_names = "|".join(sorted(MATERIAL_UV1_SLOTS))
		set_texture_consts = "|".join(sorted(SET_TEXTURE_CONSTS))
		load_call = r"(?:ResourceLoader\.)?(?:preload|load)\(\s*\"\s*\"\s*\)"
		# Direct slot assignment: mat.albedo_texture = preload("...").
		if re.search(r"\.(%s)\s*=\s*%s" % (slot_names, load_call), code_line):
			return True, "gdscript_material_slot", "direct slot assignment (material flags not verifiable)"
		m = re.match(r"\s*(?:@\w+(?:\([^)]*\))?\s+)*(?:static\s+)?(const|var)\s+(\w+)\s*(?::\s*[\w.\[\]]*)?\s*:?=\s*%s\s*$" % load_call, code_line)
		if m:
			name = m.group(2)
			uses = [u for u in re.finditer(r"\b%s\b" % re.escape(name), code)]
			uses = [u for u in uses if code[code.rfind("\n", 0, u.start()) + 1:code.find("\n", u.start()) if code.find("\n", u.start()) >= 0 else len(code)] != code_line]
			if not uses:
				return False, "gdscript_reference", "%s %s is never used here" % (m.group(1), name)
			for u in uses:
				ls = code.rfind("\n", 0, u.start()) + 1
				le = code.find("\n", u.start())
				ul = code[ls:le if le >= 0 else len(code)]
				ok = re.search(r"\.(%s)\s*=\s*%s\b" % (slot_names, re.escape(name)), ul) or re.search(
					r"\.set_texture\(\s*(?:BaseMaterial3D|StandardMaterial3D|ORMMaterial3D)\.TEXTURE_(%s)\s*,\s*%s\s*\)" % (set_texture_consts, re.escape(name)), ul)
				if not ok:
					line_index = code.count("\n", 0, u.start())
					shown = lines[line_index].strip() if line_index < len(lines) else ul.strip()
					return False, "gdscript_reference", "%s used at line %d: %s" % (name, line_index + 1, shown[:120])
			if not name.startswith("_") and len(re.findall(r"\.%s\b" % re.escape(name), all_masked)) > 0:
				return False, "gdscript_reference", "%s may be read from other scripts" % name
			return True, "gdscript_material_slot", "%s only assigned to material slots (material flags not verifiable)" % name
		return False, "gdscript_reference", line.strip()[:140]

	# -- Models.

	def scan_models(self):
		for res in self.files:
			ext = res.rsplit(".", 1)[-1].lower() if "." in res else ""
			if ext in GLTF_EXTS:
				self.scan_gltf(res, ext)
			elif ext == "obj":
				self.scan_obj(res)
			elif ext in UNPARSED_MODEL_EXTS:
				self.scan_unparsed_model(res)

	def _scene_import_params(self, res):
		path = self.abs_path(res) + ".import"
		params = {}
		if os.path.isfile(path):
			for tag, _, props in tokenize_sections(read_text(path)):
				if tag == "params":
					for k, v in props:
						params[k] = v
				if tag == "remap":
					for k, v in props:
						params["remap/" + k] = v
		return params

	def scan_gltf(self, res, ext):
		params = self._scene_import_params(res)
		importer = parse_scalar(params.get("remap/importer", '""')) or ""
		if importer and importer != "scene":
			return
		raw = b""
		try:
			raw = read_bytes(self.abs_path(res))
			if ext == "glb":
				if raw[:4] != b"glTF":
					raise ValueError("bad glb magic")
				clen, ctype = struct.unpack_from("<II", raw, 12)
				if ctype != 0x4E4F534A:
					raise ValueError("first glb chunk is not JSON")
				gltf = json.loads(raw[20:20 + clen].decode("utf-8"))
			else:
				gltf = json.loads(raw.decode("utf-8"))
		except (OSError, ValueError, struct.error) as e:
			self.warnings.append("%s: cannot parse glTF (%s)" % (res, e))
			for p in self.textures_in_bytes(raw):
				self.add_use(p, False, "unparsed_model", res, "glTF parse failed")
			return
		base = res_dir(res)
		prefix = res.rsplit("/", 1)[-1].rsplit(".", 1)[0]
		handling = parse_scalar(params.get("gltf/embedded_image_handling", "1"))
		map_mode = parse_scalar(params.get("gltf/texture_map_mode", "1"))
		images = gltf.get("images") or []
		image_paths = []
		used_names = set()
		for i, img in enumerate(images):
			name = img.get("name") or ""
			if name:
				name = name.replace("\\", "/").rsplit("/", 1)[-1]
				name = name.rsplit(".", 1)[0] if "." in name else name
				name = name.strip()
				for ch in [":", "/", "\\", "?", "*", '"', "|", "%", "<", ">"]:
					name = name.replace(ch, "_")
			if not name:
				name = str(i)
			while name in used_names:
				name += "_" + str(i)
			used_names.add(name)
			uri = img.get("uri") or ""
			found = None
			if uri and not uri.startswith("data:"):
				from urllib.parse import unquote
				found = self.resolve_model_texture(join_res(base, unquote(uri)))
			elif handling == 1:
				mime = img.get("mimeType") or ""
				exts = {"image/png": [".png"], "image/jpeg": [".jpg"], "image/webp": [".webp"]}.get(mime, [".png", ".jpg", ".webp", ".ktx2"])
				for e in exts:
					found = self.resolve_model_texture(join_res(base, prefix + "_" + name + e))
					if found:
						break
			image_paths.append(found)
		textures = gltf.get("textures") or []

		def tex_image(index):
			if not isinstance(index, int) or index < 0 or index >= len(textures):
				return None
			t = textures[index]
			src = None
			for ext_dict in (t.get("extensions") or {}).values():
				if isinstance(ext_dict, dict) and "source" in ext_dict:
					src = ext_dict["source"]
					break
			if src is None:
				src = t.get("source")
			if isinstance(src, int) and 0 <= src < len(image_paths):
				return image_paths[src]
			return None

		for mi, mat in enumerate(gltf.get("materials") or []):
			mname = mat.get("name") or "material_%d" % mi
			slots = []  # (slot, texinfo)
			exts = mat.get("extensions") or {}
			sg = exts.get("KHR_materials_pbrSpecularGlossiness")
			if isinstance(sg, dict):
				for key in ("diffuseTexture", "specularGlossinessTexture"):
					if isinstance(sg.get(key), dict):
						slots.append((key, sg[key]))
			pbr = mat.get("pbrMetallicRoughness")
			if isinstance(pbr, dict) and not isinstance(sg, dict):
				for key in ("baseColorTexture", "metallicRoughnessTexture"):
					if isinstance(pbr.get(key), dict):
						slots.append((key, pbr[key]))
			for key in ("normalTexture", "occlusionTexture", "emissiveTexture"):
				if isinstance(mat.get(key), dict):
					slots.append((key, mat[key]))
			# Primary UV set, as GLTFDocument::_parse_materials picks it.
			primary = -1
			for key, info in slots:
				if key in ("diffuseTexture", "baseColorTexture"):
					primary = int(info.get("texCoord", 0))
					break
			if primary == -1:
				for key, info in slots:
					if "texCoord" in info:
						primary = int(info["texCoord"])
						break
			if primary == -1:
				primary = 0
			for key, info in slots:
				p = tex_image(info.get("index"))
				coord = int(info.get("texCoord", 0))
				where = "%s material '%s'.%s" % (res, mname, key)
				if p is None:
					continue
				if coord != primary or (map_mode != 1 and coord != 0):
					self.add_use(p, False, "model_uv2", where, "texCoord %d (primary %d)" % (coord, primary))
				else:
					self.add_use(p, True, "model_material", where, "glTF material, UV set %d" % coord)

	def textures_in_bytes(self, raw):
		text = raw.decode("latin-1") if raw else ""
		return self.textures_in_string(text)

	def scan_obj(self, res):
		try:
			text = read_text(self.abs_path(res))
		except OSError:
			return
		base = res_dir(res)
		for m in re.finditer(r"^\s*mtllib\s+(.+?)\s*$", text, re.MULTILINE):
			mtl = join_res(base, m.group(1))
			abs_mtl = self.abs_path(mtl)
			if not os.path.isfile(abs_mtl):
				continue
			mbase = res_dir(mtl)
			for line in read_text(abs_mtl).splitlines():
				mm = re.match(r"\s*(map_Kd|map_Ks|map_Ns|map_bump|map_Bump|map_Ka|bump|map_d|disp|norm)\s+(.+?)\s*$", line)
				if not mm:
					continue
				arg = mm.group(2).split()[-1]
				p = self.resolve_model_texture(join_res(mbase, arg))
				if p:
					if mm.group(1) in ("map_Kd", "map_Ks", "map_Ns", "map_bump", "map_Bump"):
						self.add_use(p, True, "model_material", "%s (%s)" % (mtl, mm.group(1)), "OBJ material, UV")
					else:
						self.add_use(p, False, "unparsed_model", "%s (%s)" % (mtl, mm.group(1)), "map not imported by Godot's OBJ importer")

	def scan_unparsed_model(self, res):
		try:
			raw = read_bytes(self.abs_path(res))
		except OSError:
			return
		base = res_dir(res)
		names = collections.defaultdict(list)
		for tp in self.textures:
			if tp.startswith(base + "/") or res_dir(tp) == base:
				names[tp.rsplit("/", 1)[-1].encode("utf-8")].append(tp)
		for name, paths in names.items():
			if len(name) >= 5 and name in raw:
				for tp in paths:
					self.add_use(tp, False, "unparsed_model", res, "file name found inside the model")
		# Images the importer extracts from embedded data: <model basename>_<image name>.<ext>.
		prefix = base + "/" + res.rsplit("/", 1)[-1].rsplit(".", 1)[0] + "_"
		for tp in self.textures:
			if tp.startswith(prefix) and "/" not in tp[len(prefix):]:
				self.add_use(tp, False, "unparsed_model", res, "looks extracted from this model")

	# -- Other text files.

	def scan_other_text(self):
		for res in self.files:
			name = res.rsplit("/", 1)[-1]
			ext = name.rsplit(".", 1)[-1].lower() if "." in name else ""
			reason = None
			if name == "project.godot":
				reason = "project_settings_reference"
			elif ext == "import":
				src = res[:-7]
				if src in self.textures:
					continue
				src_ext = src.rsplit(".", 1)[-1].lower() if "." in src else ""
				if src_ext in IMAGE_EXTS:
					continue
				reason = "scene_import_option"
			elif ext in GENERIC_TEXT_EXTS:
				reason = "other_text_reference"
			if reason is None:
				continue
			try:
				text = read_text(self.abs_path(res))
			except OSError:
				continue
			for p in self.textures_in_string(text):
				self.add_use(p, False, reason, res)

	def scan_imported_paths(self):
		"""Finds resources that load a texture's imported file directly, such as an embedded
		CompressedTexture2D with load_path = "res://.godot/imported/<name>-<hash>.s3tc.ctex". The streamed
		importer writes .stex files instead, so such a resource would load nothing."""
		stems = {}
		for t in self.textures.values():
			for key, value in list(t.remap.items()) + list(t.deps.items()):
				if not (key.startswith("path") or key == "dest_files"):
					continue
				for found in re.findall(r"res://\.godot/imported/([^\"/]+?-[0-9a-f]{32})\.", value):
					stems[found] = t.res
		if not stems:
			return
		pattern = re.compile(rb"res://\.godot/imported/([^\"/\x00]+?-[0-9a-f]{32})\.")
		for res in self.files:
			if res.endswith(".import"):
				continue
			try:
				data = read_bytes(self.abs_path(res))
			except OSError:
				continue
			if b".godot/imported/" not in data:
				continue
			for found in set(pattern.findall(data)):
				tex = stems.get(found.decode("utf-8", "replace"))
				if tex:
					self.add_use(tex, False, "imported_path_reference", res)

	# -- Import option checks.

	def check_params(self, t):
		issues = []
		src_ext = t.res.rsplit(".", 1)[-1].lower()
		for key, raw in t.params.items():
			if key in TEXTURE_PARAM_RULES:
				want = TEXTURE_PARAM_RULES[key]
				if want is None:
					continue
				val = raw.strip()
				if key == "svg/scale":
					try:
						if abs(float(val) - 1.0) > 1e-9:
							issues.append("%s=%s" % (key, val))
					except ValueError:
						issues.append("%s=%s" % (key, val))
					continue
				if val != want:
					issues.append("%s=%s" % (key, val))
			elif key in CARRIED_OPTIONS:
				continue
			else:
				issues.append("unknown option %s=%s" % (key, raw.strip()))
		if "compress/mode" not in t.params:
			issues.append("compress/mode missing (default is not VRAM)")
		if t.params.get("process/fix_alpha_border", "true").strip() == "true":
			matters, note = alpha_fix_matters(self.abs_path(t.res), src_ext)
			if matters is not False:
				issues.append("process/fix_alpha_border=true and %s (streamed importer does not fix alpha borders)" % note)
		return issues


def alpha_fix_matters(abs_path, ext):
	"""Tells whether Image::fix_alpha_edges() would change this image.

	It only rewrites RGB of texels with alpha < 20 in RGBA8 images. Returns (True/False/None, note)."""
	has = image_has_alpha(abs_path, ext)
	if has is False:
		return False, "image has no alpha"
	if ext == "svg":
		return True, "SVG rasterizes to RGBA8 with transparent texels"
	try:
		from PIL import Image  # Optional.
	except ImportError:
		return True, "image %s alpha (install Pillow to check its values)" % ("has" if has else "may have")
	try:
		with Image.open(abs_path) as im:
			if im.mode in ("RGB", "L", "I", "F", "CMYK", "YCbCr") and "transparency" not in im.info:
				return False, "image has no alpha"
			low = im.convert("RGBA").getchannel("A").getextrema()[0]
	except Exception as e:  # Pillow raises many types for odd files.
		return True, "image alpha could not be read (%s)" % type(e).__name__
	if low >= 20:
		return False, "alpha never below 20"
	return True, "image has texels with alpha %d (< 20)" % low


def image_has_alpha(abs_path, ext):
	"""Returns True/False when the source format says it, None when unknown."""
	try:
		with open(abs_path, "rb") as f:
			head = f.read(1 << 16)
	except OSError:
		return None
	if ext in ("jpg", "jpeg"):
		return False
	if ext in HDR_EXTS:
		return False  # Float formats; fix_alpha_edges only touches RGBA8.
	if ext == "png" and head[:8] == b"\x89PNG\r\n\x1a\n":
		color_type = head[25]
		if color_type in (4, 6):
			return True
		pos = 8
		while pos + 8 <= len(head):
			length, ctype = struct.unpack_from(">I4s", head, pos)
			if ctype == b"tRNS":
				return True
			if ctype == b"IDAT":
				return False
			pos += 12 + length
		return None
	if ext == "webp" and head[:4] == b"RIFF" and head[8:12] == b"WEBP":
		chunk = head[12:16]
		if chunk == b"VP8 ":
			return False
		if chunk == b"VP8X":
			return bool(head[20] & 0x10)
		if chunk == b"VP8L":
			return bool((head[24] >> 4) & 1)
		return None
	return None


def gd_mask(text):
	"""Returns (code with comments removed and string bodies blanked, list of literals).

	Each literal is (start, end, value, line) where start/end index the quotes in the masked code."""
	out = list(text)
	lits = []
	i = 0
	n = len(text)
	line = 1
	while i < n:
		c = text[i]
		if c == "\n":
			line += 1
			i += 1
			continue
		if c == "#":
			j = text.find("\n", i)
			j = n if j < 0 else j
			for k in range(i, j):
				out[k] = " "
			i = j
			continue
		if c in "\"'":
			raw = i > 0 and text[i - 1] == "r" and (i < 2 or not (text[i - 2].isalnum() or text[i - 2] == "_"))
			q3 = text.startswith(c * 3, i)
			q = c * 3 if q3 else c
			j = i + len(q)
			start_line = line
			while j < n:
				if text[j] == "\\" and not raw:
					j += 2
					continue
				if text.startswith(q, j):
					break
				if text[j] == "\n":
					if not q3:
						break
					line += 1
				j += 1
			body = text[i + len(q):j]
			value = body if raw else godot_unescape(body)
			for k in range(i + len(q), min(j, n)):
				if out[k] != "\n":
					out[k] = " "
			end = min(j + len(q), n)
			lits.append((i, end, value, start_line))
			i = end
			continue
		i += 1
	return "".join(out), lits


# ----------------------------------------------------------------------------
# Conversion.


def c_escape(s):
	return s.replace("\\", "\\\\").replace('"', '\\"')


def build_streamed_import(t):
	"""Builds the .import text Godot 4.8 writes for the streamed importer.

	The path/dest_files entries name the .stex files the importer will create. They do not
	exist yet, so EditorFileSystem::_test_for_reimport() always sees the import as stale and
	reimports, with or without a filesystem cache; the editor then rewrites this file."""
	params = t.params
	hq = params.get("compress/high_quality", "false").strip() == "true"
	src_ext = t.res.rsplit(".", 1)[-1].lower()
	is_hdr = src_ext in HDR_EXTS
	old_variants = [k[5:] for k in t.remap if k.startswith("path.")]
	groups = []
	for v in old_variants:
		if v in ("s3tc", "bptc") and "s3tc_bptc" not in groups:
			groups.append("s3tc_bptc")
		elif v in ("etc2", "astc") and "etc2_astc" not in groups:
			groups.append("etc2_astc")
	if not groups:
		groups = ["s3tc_bptc"]
	groups.sort(key=lambda g: 0 if g == "s3tc_bptc" else 1)  # Importer order.
	base = "res://.godot/imported/%s-%s" % (t.res.rsplit("/", 1)[-1], hashlib.md5(t.res.encode("utf-8")).hexdigest())
	variants = []
	for g in groups:
		if g == "s3tc_bptc":
			variants.append("bptc" if hq or is_hdr else "s3tc")
		else:
			variants.append("astc" if hq or is_hdr else "etc2")
	dest = ["%s.%s.%s" % (base, v, STREAMED_EXT) for v in variants]

	lines = ["[remap]", "", 'importer="%s"' % STREAMED_IMPORTER, 'type="%s"' % STREAMED_TYPE]
	if t.uid_line:
		lines.append(t.uid_line)
	if "group_file" in t.remap:
		lines.append("group_file=" + t.remap["group_file"].strip())
	for v, d in zip(variants, dest):
		lines.append('path.%s="%s"' % (v, c_escape(d)))
	if "generator_parameters" in t.remap:
		lines.append("generator_parameters=" + t.remap["generator_parameters"].strip())
	lines += ["", "[deps]", ""]
	source = t.deps.get("source_file", '"%s"' % c_escape(t.res)).strip()
	lines.append("source_file=" + source)
	lines.append("dest_files=[" + ", ".join('"%s"' % c_escape(d) for d in dest) + "]")
	lines += ["", "[params]", ""]
	for key, default in STREAMED_OPTIONS:
		value = params[key].strip() if key in CARRIED_OPTIONS and key in params else default
		lines.append("%s=%s" % (key, value))
	return "\n".join(lines) + "\n"


# ----------------------------------------------------------------------------
# Main.


def analyze(root, checked=()):
	project = Project(root)
	project.walk()
	project.load_imports()
	for res in project.files:
		ext = res.rsplit(".", 1)[-1].lower() if "." in res else ""
		if ext in TEXT_RES_EXTS or ext in BIN_RES_EXTS or ext == MATERIAL_EXT:
			project.scan_doc(res)
	project.scan_scripts()
	project.scan_models()
	project.scan_other_text()
	project.scan_imported_paths()
	reason_order = list(REASON_TEXT.keys())
	for t in project.textures.values():
		if t.importer == STREAMED_IMPORTER:
			t.status = "ALREADY_CONVERTED"
			continue
		t.param_issues = project.check_params(t)
		reasons = []
		if t.param_issues:
			reasons.append("import_params")
		if t.res in checked:
			t.uses = [(True, "checked_by_hand") + tuple(u[2:]) if u[1] == "gdscript_reference" else u for u in t.uses]
		unsafe = [u for u in t.uses if u[0] is False]
		safe = [u for u in t.uses if u[0] is True]
		for u in unsafe:
			if u[1] not in reasons:
				reasons.append(u[1])
		if not safe and not unsafe:
			reasons.append("no_uses_found")
		reasons.sort(key=lambda r: reason_order.index(r) if r in reason_order else len(reason_order))
		t.reasons = reasons
		t.status = "UNSAFE" if reasons else "SAFE"
	return project


def top_folder(res_path, depth=2):
	parts = res_path[6:].split("/")[:-1]
	return "res://" + "/".join(parts[:depth]) if parts else "res://"


def write_report(project, path, applied):
	textures = sorted(project.textures.values(), key=lambda t: t.res)
	safe = [t for t in textures if t.status == "SAFE"]
	unsafe = [t for t in textures if t.status == "UNSAFE"]
	done = [t for t in textures if t.status == "ALREADY_CONVERTED"]
	primary = collections.Counter(t.reasons[0] for t in unsafe)
	anyr = collections.Counter(r for t in unsafe for r in t.reasons)
	safe_paths = {t.res for t in safe}
	out = []
	w = out.append
	w("Texture streaming conversion report")
	w("Project: %s" % project.root)
	w("Generated: %s" % time.strftime("%Y-%m-%d %H:%M:%S"))
	w("Mode: %s" % ("APPLY (SAFE .import files rewritten)" if applied else "report only (nothing written in the project)"))
	w("")
	w("Candidates (importer texture/streamed_texture_2d on image files): %d" % len(textures))
	w("  SAFE: %d" % len(safe))
	w("  UNSAFE: %d" % len(unsafe))
	w("  Already converted: %d" % len(done))
	w("")
	w("UNSAFE by primary reason:")
	for r in REASON_TEXT:
		if primary.get(r):
			w("  %-28s %5d   %s" % (r, primary[r], REASON_TEXT[r]))
	w("")
	w("UNSAFE textures having each reason (a texture can have several):")
	for r in REASON_TEXT:
		if anyr.get(r):
			w("  %-28s %5d" % (r, anyr[r]))
	w("")
	w("SAFE by folder:")
	for folder, n in collections.Counter(top_folder(t.res, 3) for t in safe).most_common():
		w("  %5d  %s" % (n, folder))
	w("")
	w("Notes:")
	w("  - process/fix_alpha_border=true is accepted only when Image::fix_alpha_edges() would change nothing")
	w("    (no alpha, or alpha never below 20, read with Pillow); the streamed importer never fixes alpha borders.")
	w("  - gdscript_material_slot uses (script assigns the texture to a BaseMaterial3D UV1 slot) count as safe;")
	w("    the target material's triplanar/billboard flags cannot be checked from the script.")
	w("  - Binary .scn/.res/.material files are decoded (ext_resource table, sub-resources, PackedScene nodes).")
	w("  - 'skip' uses are neutral: stale shader parameters, never-sampled uniforms, ext_resources declared but unused.")
	w("  - Converted .import files name the .stex outputs the importer will write; they do not exist yet, so the")
	w("    editor always reimports (EditorFileSystem::_test_for_reimport), then rewrites the file itself.")
	w("")

	w("=" * 100)
	w("GDScript that depends on the concrete texture class (CompressedTexture2D / load_path):")
	refs = getattr(project, "script_texture_refs", {})
	if not project.type_deps:
		w("  none found")
	for res, line, text, kind in project.type_deps:
		hit = sorted(refs.get(res, set()) & safe_paths)
		note = ("  <-- this script also references SAFE textures: " + ", ".join(hit[:5])) if hit else ""
		w("  %s:%d [%s] %s%s" % (res, line, kind, text, note))
	w("")
	w('ext_resource entries with type="CompressedTexture2D" that point at SAFE textures:')
	hits = [(f, p) for f, p in project.compressed_ext_refs if p in safe_paths]
	if not hits:
		w("  none found")
	for f, p in sorted(set(hits)):
		w("  %s -> %s" % (f, p))
	w("")

	def dump(t):
		w("%s  [%s]" % (t.res, t.status if t.status != "UNSAFE" else "UNSAFE: " + ", ".join(t.reasons)))
		for issue in t.param_issues:
			w("    param: %s" % issue)
		for safe_flag, reason, where, detail in t.uses:
			tag = {True: "ok  ", False: "BAD ", None: "skip"}[safe_flag]
			w("    %s %-24s %s%s" % (tag, reason or "-", where, (" :: " + detail) if detail else ""))

	w("=" * 100)
	w("SAFE textures (%d)" % len(safe))
	w("=" * 100)
	for t in safe:
		dump(t)
	w("")
	w("=" * 100)
	w("UNSAFE textures (%d), grouped by primary reason" % len(unsafe))
	w("=" * 100)
	for r in REASON_TEXT:
		group = [t for t in unsafe if t.reasons[0] == r]
		if not group:
			continue
		w("")
		w("--- %s (%d): %s" % (r, len(group), REASON_TEXT[r]))
		for t in group:
			dump(t)
	w("")
	w("=" * 100)
	w("Already converted (%d)" % len(done))
	for t in done:
		w("  " + t.res)
	if project.warnings:
		w("")
		w("Warnings:")
		for msg in project.warnings:
			w("  " + msg)
	os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
	with open(path, "w", encoding="utf-8", newline="\n") as f:
		f.write("\n".join(out) + "\n")


def apply_conversion(project):
	changed = 0
	for t in sorted(project.textures.values(), key=lambda x: x.res):
		if t.status != "SAFE":
			continue
		current = read_text(t.import_abs)
		if re.search(r'^importer="%s"' % STREAMED_IMPORTER, current, re.MULTILINE):
			continue
		if not re.search(r'^importer="texture"', current, re.MULTILINE):
			continue
		new_text = build_streamed_import(t)
		tmp = t.import_abs + ".tmp_stream"
		with open(tmp, "w", encoding="utf-8", newline="\n") as f:
			f.write(new_text)
		os.replace(tmp, t.import_abs)
		changed += 1
	return changed


def main():
	ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	ap.add_argument("--project", required=True, help="folder with project.godot")
	ap.add_argument("--report", help="write a readable report to this file")
	ap.add_argument("--apply", action="store_true", help="rewrite the .import files of SAFE textures")
	ap.add_argument("--checked", nargs="*", default=[], metavar="RES_PATH",
		help="textures whose GDScript uses were checked by hand and are safe")
	args = ap.parse_args()
	try:
		sys.stdout.reconfigure(errors="replace")
	except AttributeError:
		pass
	root = os.path.abspath(args.project)
	if not os.path.isfile(os.path.join(root, "project.godot")):
		print("error: %s has no project.godot" % root, file=sys.stderr)
		return 2
	if _zstd is None:
		print("warning: zstd is not available (Python < 3.14); compressed binary resources will be treated as unparsed", file=sys.stderr)
	project = analyze(root, set(args.checked))
	changed = apply_conversion(project) if args.apply else 0
	if args.report:
		write_report(project, args.report, args.apply)
	textures = list(project.textures.values())
	safe = [t for t in textures if t.status == "SAFE"]
	unsafe = [t for t in textures if t.status == "UNSAFE"]
	done = [t for t in textures if t.status == "ALREADY_CONVERTED"]
	print("Candidates: %d  SAFE: %d  UNSAFE: %d  already converted: %d" % (len(textures), len(safe), len(unsafe), len(done)))
	primary = collections.Counter(t.reasons[0] for t in unsafe)
	for r in REASON_TEXT:
		if primary.get(r):
			print("  UNSAFE %-28s %5d" % (r, primary[r]))
	print("SAFE top folders:")
	for folder, n in collections.Counter(top_folder(t.res, 3) for t in safe).most_common(8):
		print("  %5d  %s" % (n, folder))
	if project.type_deps:
		print("GDScript lines depending on CompressedTexture2D/load_path: %d (see report)" % len(project.type_deps))
	if args.apply:
		print("Rewrote %d .import files. Open the project in the editor to reimport them." % changed)
	if args.report:
		print("Report: %s" % os.path.abspath(args.report))
	return 0


if __name__ == "__main__":
	sys.exit(main())
