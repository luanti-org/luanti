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
static constexpr f32 CATCHUP_SPEED_MULTIPLIER = 4.0f;

void ActiveObjectInterpolator::seed(const v3f &pos, const v3f &rot, const v3f &vel)
{
	m_samples.clear();
	m_has_network_sample = false;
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
	// After seed(), m_time was reset but a server sample_dt may cover time
	// before the reset (e.g. while an object was attached or a client was
	// just activated). Anchor the first network sample to the local clock.
	double sample_time = m_time;
	if (sample_dt && m_has_network_sample && !m_samples.empty())
		sample_time = m_samples.back().time + *sample_dt;
	m_has_network_sample = true;

	// sample_dt == 0 means the server sent multiple updates within one
	// step (for example a mod calling move_to() multiple times); keep the
	// same timestamp and let addSample() replace the previous sample.
	addSample(sample_time, pos, rot, vel, is_movement_end);
}

InterpSample ActiveObjectInterpolator::interpolateAt(double time) const
{
	const InterpSample &first = m_samples.front();
	if (time <= first.time)
		return first;

	const InterpSample &last = m_samples.back();
	if (time >= last.time) {
		// Extrapolate briefly on underrun, then hold until new samples arrive.
		InterpSample sample = last;
		if (!sample.is_movement_end) {
			const f32 max_extrapolation = m_delay * 0.5f;
			const f32 extrapolation_time = std::min(
					static_cast<f32>(time - sample.time), max_extrapolation);
			sample.pos += sample.vel * extrapolation_time;
		}
		return sample;
	}

	// Samples are sorted by time. Find the first sample at or after `time` and
	// the sample immediately preceding it. Both exist here because `time` is
	// strictly between the first and last sample times.
	auto newer_it = std::find_if(m_samples.begin() + 1, m_samples.end(),
			[time](const InterpSample &sample) { return sample.time >= time; });
	auto older_it = newer_it - 1;

	const double span = newer_it->time - older_it->time;
	f32 alpha = span > 1e-9 ?
			static_cast<f32>((time - older_it->time) / span) : 1.0f;
	alpha = rangelim(alpha, 0.0f, 1.0f);

	InterpSample sample;
	sample.pos = older_it->pos + (newer_it->pos - older_it->pos) * alpha;
	sample.vel = older_it->vel + (newer_it->vel - older_it->vel) * alpha;

	core::quaternion q;
	q.slerp(quat_from_euler(older_it->rot), quat_from_euler(newer_it->rot), alpha);
	sample.rot = wrapDegrees_0_360_v3f(euler_from_quat(q));
	return sample;
}

void ActiveObjectInterpolator::limitCatchup(InterpSample &sample,
		const v3f &previous_pos, f32 dtime) const
{
	const v3f delta = sample.pos - previous_pos;
	const f32 distance = delta.getLength();
	const f32 max_distance =
			sample.vel.getLength() * CATCHUP_SPEED_MULTIPLIER * dtime;
	if (distance > max_distance && max_distance > 1e-6f)
		sample.pos = previous_pos + delta * (max_distance / distance);
}

void ActiveObjectInterpolator::snapRotation(const v3f &rot)
{
	for (auto &sample : m_samples)
		sample.rot = rot;
}
