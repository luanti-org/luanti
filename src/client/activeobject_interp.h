// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later
// Copyright (C) 2026 Luanti core developers

#pragma once

#include <deque>
#include <optional>

#include "irr_v3d.h"
#include "irrlichttypes.h"

/// A position/rotation/velocity sample received from the server for
/// remote-object interpolation.
struct InterpSample
{
	/// Client time in seconds
	double time = 0.0;
	v3f pos;
	/// Rotation as right-handed Z-X-Y Euler angles
	v3f rot;
	v3f vel;
	/// If true, don't extrapolate past this sample (movement ends here)
	bool is_movement_end = false;
};

/// Buffered snapshot interpolation for remote active objects.
class ActiveObjectInterpolator
{
public:
	static constexpr size_t MAX_SAMPLES = 64;

	ActiveObjectInterpolator() = default;

	void setDelay(float delay) { m_delay = delay; }
	float getDelay() const { return m_delay; }

	/// Advance the local client timeline.
	void step(float dtime) { m_time += dtime; }
	double getTime() const { return m_time; }

	bool empty() const { return m_samples.empty(); }
	const std::deque<InterpSample> &getSamples() const { return m_samples; }

	/// Reset the buffer and local timeline to a single snapshot at time zero.
	void seed(const v3f &pos, const v3f &rot, const v3f &vel);

	/// Append a sample with an explicit timestamp.
	void addSample(double time, const v3f &pos, const v3f &rot,
			const v3f &vel, bool is_movement_end);

	/// Append a sample received from the network.
	/// The first sample after seed() uses the current local time as its
	/// timestamp. Subsequent samples continue from the previous sample using
	/// sample_dt when present, or the current local time otherwise.
	void addNetworkSample(const std::optional<float> &sample_dt,
			const v3f &pos, const v3f &rot, const v3f &vel,
			bool is_movement_end);

	/// Get the interpolated sample at the configured delay.
	InterpSample getSample() const { return interpolateAt(m_time - m_delay); }

	/// Interpolate (or briefly extrapolate) the object state at the given time.
	InterpSample interpolateAt(double time) const;

	/// Limit how far sample.pos may move from previous_pos this frame.
	void limitCatchup(InterpSample &sample, const v3f &previous_pos, float dtime) const;

	/// Set all buffered rotations to the given rotation (snap immediately).
	void snapRotation(const v3f &rot);

private:
	std::deque<InterpSample> m_samples;
	/// Whether a network sample has been received since the last seed()
	bool m_has_network_sample = false;
	/// Local client simulation time, advanced in step()
	double m_time = 0.0;
	/// Render remote objects this far behind the newest received sample
	float m_delay = 0.3f;
};
