// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later
// Copyright (C) 2026 Luanti core developers

#include "client/activeobject_interp.h"

#include <algorithm>
#include <cmath>

#include <quaternion.h>

#include "util/numeric.h"

// TODO rotations are converted back and forth between Euler angles and quaternions.
// In the future, we might want to use quaternions as the primary internal representation.
// However, we might need to keep Euler angles around as mods have likely come to expect
// that get_rotation() returns the particular Euler angle representation they passed in.

static inline core::quaternion quat_from_euler(v3f rot)
{
	// Also invert to treat right-handed quaternion as left-handed.
	rot *= -core::DEGTORAD;
	return core::quaternion::eulerZXY(rot.X, rot.Y, rot.Z);
}

static inline v3f euler_from_quat(core::quaternion q)
{
	// Also invert to convert left-handed Euler angles back to right handed.
	return -getPitchYawRoll(q.getMatrix());
}

/// Catch-up speed scales with the object's own speed
static constexpr f32 INTERP_CATCHUP_SPEED_MULT = 4.0f;

void ActiveObjectInterpolator::seed(const v3f &pos, const v3f &rot, const v3f &vel)
{
	m_samples.clear();
	m_time = 0.0;
	addSample(0.0, pos, rot, vel, true);
}

void ActiveObjectInterpolator::addSample(double time, const v3f &pos,
		const v3f &rot, const v3f &vel, bool is_movement_end)
{
	InterpSample sample{time, pos, rot, vel, is_movement_end};

	if (!m_samples.empty() && time <= m_samples.back().time) {
		// Duplicate timestamp (e.g. multiple updates in one server step or
		// several updates in one client frame): keep the newest one.
		m_samples.back() = sample;
	} else {
		m_samples.push_back(sample);
	}

	// Drop samples that are already behind the render time, but always keep
	// one sample before it as the left endpoint of the interpolation interval.
	const double render_time = m_time - m_delay;
	while (m_samples.size() > 2 && m_samples[1].time <= render_time)
		m_samples.pop_front();
	while (m_samples.size() > MAX_SAMPLES)
		m_samples.pop_front();
}

void ActiveObjectInterpolator::addNetworkSample(
		const std::optional<float> &sample_dt, const v3f &pos, const v3f &rot,
		const v3f &vel, bool is_movement_end)
{
	double sample_time = m_time;
	// sample_dt == 0 means the server sent multiple updates within one
	// step (for example a mod calling move_to() multiple times); keep the
	// same timestamp and let addSample() replace the previous sample.
	if (sample_dt && !m_samples.empty())
		sample_time = m_samples.back().time + *sample_dt;

	addSample(sample_time, pos, rot, vel, is_movement_end);
}

InterpSample ActiveObjectInterpolator::interpolateAt(double time) const
{
	const InterpSample &front = m_samples.front();
	if (time <= front.time)
		return front;

	const InterpSample &back = m_samples.back();
	if (time >= back.time) {
		// Extrapolate briefly on underrun, then hold until new samples arrive.
		InterpSample sample = back;
		if (!sample.is_movement_end) {
			const f32 max_extrapolation = m_delay * 0.5f;
			f32 ext = std::min(static_cast<f32>(time - sample.time),
					max_extrapolation);
			sample.pos += sample.vel * ext;
		}
		return sample;
	}

	auto it1 = std::find_if(m_samples.begin() + 1, m_samples.end(),
			[time](const InterpSample &s) { return s.time >= time; });
	auto it0 = it1 - 1;
	const double span = it1->time - it0->time;
	f32 alpha = span > 1e-9 ?
			static_cast<f32>((time - it0->time) / span) : 1.0f;
	alpha = rangelim(alpha, 0.0f, 1.0f);

	InterpSample sample;
	sample.pos = it0->pos + (it1->pos - it0->pos) * alpha;
	sample.vel = it0->vel + (it1->vel - it0->vel) * alpha;

	core::quaternion q0 = quat_from_euler(it0->rot);
	core::quaternion q1 = quat_from_euler(it1->rot);
	core::quaternion q;
	q.slerp(q0, q1, alpha);
	sample.rot = wrapDegrees_0_360_v3f(euler_from_quat(q));
	return sample;
}

void ActiveObjectInterpolator::limitCatchup(InterpSample &sample,
		const v3f &lastpos, f32 dtime) const
{
	v3f delta = sample.pos - lastpos;
	f32 dist = delta.getLength();
	f32 max_step = sample.vel.getLength() * INTERP_CATCHUP_SPEED_MULT * dtime;
	if (dist > max_step && max_step > 1e-6f)
		sample.pos = lastpos + delta * (max_step / dist);
}

void ActiveObjectInterpolator::snapRotation(const v3f &rot)
{
	for (auto &sample : m_samples)
		sample.rot = rot;
}
