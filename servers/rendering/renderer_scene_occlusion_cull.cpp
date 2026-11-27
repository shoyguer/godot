/**************************************************************************/
/*  renderer_scene_occlusion_cull.cpp                                     */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "renderer_scene_occlusion_cull.h"

#include "core/config/engine.h"
#include "servers/rendering/rendering_server.h"

RendererSceneOcclusionCull *RendererSceneOcclusionCull::singleton = nullptr;

bool RendererSceneOcclusionCull::HZBuffer::occlusion_jitter_enabled = false;

void RendererSceneOcclusionCull::HZBuffer::clear() {
	if (sizes.is_empty()) {
		return; // Already cleared
	}

	data.clear();
	sizes.clear();
	mips.clear();

	debug_data.clear();
	if (debug_image.is_valid()) {
		debug_image.unref();
	}

	ERR_FAIL_NULL(RenderingServer::get_singleton());
	RS::get_singleton()->free_rid(debug_texture);
}

void RendererSceneOcclusionCull::HZBuffer::resize(const Size2i &p_size) {
	occlusion_buffer_size = p_size;

	if (p_size == Size2i()) {
		clear();
		return;
	}

	if (!sizes.is_empty() && p_size == sizes[0]) {
		return; // Size didn't change
	}

	int mip_count = 0;
	int data_size = 0;
	int w = p_size.x;
	int h = p_size.y;

	while (true) {
		data_size += h * w;

		w = MAX(1, w >> 1);
		h = MAX(1, h >> 1);

		mip_count++;

		if (w == 1U && h == 1U) {
			data_size += 1U;
			mip_count++;
			break;
		}
	}

	data.resize(data_size);
	mips.resize(mip_count);
	sizes.resize(mip_count);

	w = p_size.x;
	h = p_size.y;
	float *ptr = data.ptr();

	for (int i = 0; i < mip_count; i++) {
		sizes[i] = Size2i(w, h);
		mips[i] = ptr;

		ptr = &ptr[w * h];
		w = MAX(1, w >> 1);
		h = MAX(1, h >> 1);
	}

	for (int i = 0; i < data_size; i++) {
		data[i] = FLT_MAX;
	}

	debug_data.resize(sizes[0].x * sizes[0].y);
	if (debug_texture.is_valid()) {
		RS::get_singleton()->free_rid(debug_texture);
		debug_texture = RID();
	}
}

void RendererSceneOcclusionCull::HZBuffer::set_update_camera(const Transform3D &p_transform, const Projection &p_projection, bool p_orthogonal) {
	update_camera_transform = p_transform;
	update_camera_projection = p_projection;
	update_camera_orthogonal = p_orthogonal;
	update_camera_set = true;
}

// Screen rectangle (0..1) of p_aabb seen from the update camera. False when a corner lies behind the
// near plane or outside the view, so part of the box was never tested.
static bool _hz_rect_in_view(const AABB &p_aabb, const Transform3D &p_inv_cam, const Projection &p_projection, Vector2 &r_min, Vector2 &r_max) {
	const real_t z_near = p_projection.get_z_near();
	r_min = Vector2(FLT_MAX, FLT_MAX);
	r_max = Vector2(-FLT_MAX, -FLT_MAX);
	for (int i = 0; i < 8; i++) {
		const Vector3 view = p_inv_cam.xform(p_aabb.get_endpoint(i));
		if (-view.z < z_near) {
			return false;
		}

		const Vector3 projected = p_projection.xform(view);
		const Vector2 normalized(projected.x * 0.5f + 0.5f, projected.y * 0.5f + 0.5f);
		if (normalized.x < 0.0f || normalized.y < 0.0f || normalized.x > 1.0f || normalized.y > 1.0f) {
			return false;
		}

		r_min = r_min.min(normalized);
		r_max = r_max.max(normalized);
	}

	return true;
}

bool RendererSceneOcclusionCull::HZBuffer::is_aabb_hidden_at_update(const AABB &p_aabb) const {
	if (is_empty() || !update_camera_set) {
		return false;
	}

	const Transform3D inv_cam = update_camera_transform.affine_inverse();
	Vector2 rect_min;
	Vector2 rect_max;
	if (!_hz_rect_in_view(p_aabb, inv_cam, update_camera_projection, rect_min, rect_max)) {
		return false;
	}

	const Vector3 end = p_aabb.get_end();
	const real_t bounds[6] = { p_aabb.position.x, p_aabb.position.y, p_aabb.position.z, end.x, end.y, end.z };
	return _is_occluded(bounds, update_camera_transform.origin, inv_cam, update_camera_projection, update_camera_projection.get_z_near(), update_camera_orthogonal);
}

bool RendererSceneOcclusionCull::HZBuffer::get_nearest_occluder_at_update(const AABB &p_aabb, float &r_nearest, int p_max_samples) const {
	r_nearest = FLT_MAX;
	if (is_empty() || !update_camera_set) {
		return false;
	}

	const Transform3D inv_cam = update_camera_transform.affine_inverse();
	const real_t z_near = update_camera_projection.get_z_near();
	Vector2 rect_min(FLT_MAX, FLT_MAX);
	Vector2 rect_max(-FLT_MAX, -FLT_MAX);
	for (int i = 0; i < 8; i++) {
		const Vector3 view = inv_cam.xform(p_aabb.get_endpoint(i));
		if (-view.z < z_near) {
			// Part of the box sits behind the camera: take the whole view.
			rect_min = Vector2(0.0f, 0.0f);
			rect_max = Vector2(1.0f, 1.0f);
			break;
		}

		const Vector3 projected = update_camera_projection.xform(view);
		const Vector2 normalized(projected.x * 0.5f + 0.5f, projected.y * 0.5f + 0.5f);
		rect_min = rect_min.min(normalized);
		rect_max = rect_max.max(normalized);
	}

	rect_min = rect_min.maxf(0.0f);
	rect_max = rect_max.minf(1.0f);
	if (rect_min.x > rect_max.x || rect_min.y > rect_max.y) {
		return true;
	}

	// Level 0 of the buffer holds the distance of the first occluder along each camera ray.
	const int w = sizes[0].x;
	const int h = sizes[0].y;
	const int minx = CLAMP(int(rect_min.x * w) - 1, 0, w - 1);
	const int maxx = CLAMP(int(rect_max.x * w) + 1, 0, w - 1);
	const int miny = CLAMP(int(rect_min.y * h) - 1, 0, h - 1);
	const int maxy = CLAMP(int(rect_max.y * h) + 1, 0, h - 1);
	if ((maxx - minx + 1) * (maxy - miny + 1) > p_max_samples) {
		return false;
	}

	float nearest = FLT_MAX;
	for (int y = miny; y <= maxy; y++) {
		const float *row = &mips[0][y * w];
		for (int x = minx; x <= maxx; x++) {
			nearest = MIN(nearest, row[x]);
		}
	}

	r_nearest = nearest;
	return true;
}

void RendererSceneOcclusionCull::HZBuffer::update_mips() {
	// Keep this up to date as a local to be used for occlusion timers.
	occlusion_frame = Engine::get_singleton()->get_frames_drawn();

	if (sizes.is_empty()) {
		return;
	}

	for (uint32_t mip = 1; mip < mips.size(); mip++) {
		for (int y = 0; y < sizes[mip].y; y++) {
			for (int x = 0; x < sizes[mip].x; x++) {
				int prev_x = x * 2;
				int prev_y = y * 2;

				int prev_w = sizes[mip - 1].width;
				int prev_h = sizes[mip - 1].height;

				bool odd_w = (prev_w % 2) != 0;
				bool odd_h = (prev_h % 2) != 0;

#define CHECK_OFFSET(xx, yy) max_depth = MAX(max_depth, mips[mip - 1][MIN(prev_h - 1, prev_y + (yy)) * prev_w + MIN(prev_w - 1, prev_x + (xx))])

				float max_depth = mips[mip - 1][prev_y * sizes[mip - 1].x + prev_x];
				CHECK_OFFSET(0, 1);
				CHECK_OFFSET(1, 0);
				CHECK_OFFSET(1, 1);

				if (odd_w) {
					CHECK_OFFSET(2, 0);
					CHECK_OFFSET(2, 1);
				}

				if (odd_h) {
					CHECK_OFFSET(0, 2);
					CHECK_OFFSET(1, 2);
				}

				if (odd_w && odd_h) {
					CHECK_OFFSET(2, 2);
				}

				mips[mip][y * sizes[mip].x + x] = max_depth;
#undef CHECK_OFFSET
			}
		}
	}
}

RID RendererSceneOcclusionCull::HZBuffer::get_debug_texture() {
	if (sizes.is_empty() || sizes[0] == Size2i()) {
		return RID();
	}

	if (debug_image.is_null()) {
		debug_image.instantiate();
	}

	unsigned char *ptrw = debug_data.ptrw();
	for (int i = 0; i < debug_data.size(); i++) {
		ptrw[i] = MIN(Math::log(1.0 + mips[0][i]) / Math::log(1.0 + debug_tex_range), 1.0) * 255;
	}

	debug_image->set_data(sizes[0].x, sizes[0].y, false, Image::FORMAT_L8, debug_data);

	if (debug_texture.is_null()) {
		debug_texture = RS::get_singleton()->texture_2d_create(debug_image);
	} else {
		RenderingServer::get_singleton()->texture_2d_update(debug_texture, debug_image);
	}

	return debug_texture;
}
