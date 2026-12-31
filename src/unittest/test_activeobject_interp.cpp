// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later
// Copyright (C) 2026 Luanti core developers

#include "client/activeobject_interp.h"
#include "catch.h"

#include <cmath>

namespace {

bool near(double a, double b, double eps = 1e-4)
{
	return std::fabs(a - b) <= eps;
}

bool near(const v3f &a, const v3f &b, f32 eps = 1e-4f)
{
	return a.getDistanceFrom(b) <= eps;
}

} // namespace

TEST_CASE("ActiveObjectInterpolator basic interpolation") {
	ActiveObjectInterpolator interp;
	interp.setDelay(0.3f);
	interp.seed(v3f(0, 0, 0), v3f(0, 0, 0), v3f(2, 0, 0));
	interp.addSample(1.0, v3f(10, 0, 0), v3f(0, 180, 0), v3f(4, 0, 0), false);

	CHECK(interp.getSamples().size() == 2);

	InterpSample mid = interp.interpolateAt(0.5);
	CHECK(near(mid.pos, v3f(5, 0, 0)));
	CHECK(near(mid.vel, v3f(3, 0, 0)));
	// Slerp midpoint between 0 and 180 degrees is 90 or 270 degrees.
	f32 yaw = mid.rot.Y;
	CHECK((near(yaw, 90.0f) || near(yaw, 270.0f)));

	// Rendering uses the configured delay.
	interp.step(0.8f); // time = 0.8, render_time = 0.5
	CHECK(near(interp.getSample().pos, v3f(5, 0, 0)));

	// Before the first sample returns the first sample.
	CHECK(near(interp.interpolateAt(-0.5).pos, v3f(0, 0, 0)));
}

TEST_CASE("ActiveObjectInterpolator extrapolation and underrun") {
	ActiveObjectInterpolator interp;
	interp.setDelay(0.3f);
	interp.addSample(0.0, v3f(0, 0, 0), v3f(0, 0, 0), v3f(0, 0, 0), false);
	interp.addSample(1.0, v3f(0, 0, 0), v3f(0, 0, 0), v3f(10, 0, 0), false);

	// Extrapolates with the last velocity up to 0.5 * delay.
	CHECK(near(interp.interpolateAt(1.1).pos, v3f(1, 0, 0)));
	CHECK(near(interp.interpolateAt(1.15).pos, v3f(1.5f, 0, 0)));
	// After the extrapolation cap, position holds.
	CHECK(near(interp.interpolateAt(1.2).pos, v3f(1.5f, 0, 0)));
	CHECK(near(interp.interpolateAt(1.5).pos, v3f(1.5f, 0, 0)));
	CHECK(near(interp.interpolateAt(10.0).pos, v3f(1.5f, 0, 0)));

	// movement_end suppresses extrapolation.
	ActiveObjectInterpolator movement_end_interp;
	movement_end_interp.setDelay(0.3f);
	movement_end_interp.addSample(0.0, v3f(0, 0, 0), v3f(0, 0, 0), v3f(0, 0, 0), false);
	movement_end_interp.addSample(1.0, v3f(3, 0, 0), v3f(0, 0, 0), v3f(10, 0, 0), true);
	CHECK(near(movement_end_interp.interpolateAt(1.2).pos, v3f(3, 0, 0)));
}

TEST_CASE("ActiveObjectInterpolator sample timestamps") {
	ActiveObjectInterpolator interp;
	interp.setDelay(0.3f);
	interp.step(5.0f);
	interp.seed(v3f(0, 0, 0), v3f(0, 0, 0), v3f(0, 0, 0));

	// sample_dt == 0 replaces the last sample and keeps the timestamp.
	interp.addNetworkSample(0.0f, v3f(1, 0, 0), v3f(0, 0, 0), v3f(0, 0, 0), false);
	REQUIRE(interp.getSamples().size() == 1);
	CHECK(near(interp.getSamples().back().time, 0.0f, 1e-9));
	CHECK(near(interp.getSamples().back().pos, v3f(1, 0, 0)));

	// Positive sample_dt continues from the previous sample timestamp.
	interp.addNetworkSample(0.25f, v3f(2, 0, 0), v3f(0, 0, 0), v3f(4, 0, 0), false);
	REQUIRE(interp.getSamples().size() == 2);
	CHECK(near(interp.getSamples().back().time, 0.25f, 1e-9));

	// Missing sample_dt falls back to client time (old-server behavior).
	ActiveObjectInterpolator old_server_interp;
	old_server_interp.setDelay(0.3f);
	old_server_interp.step(2.0f);
	old_server_interp.seed(v3f(0, 0, 0), v3f(0, 0, 0), v3f(0, 0, 0));
	old_server_interp.step(0.1f);
	old_server_interp.addNetworkSample(std::nullopt, v3f(1, 0, 0), v3f(0, 0, 0), v3f(0, 0, 0), false);
	REQUIRE(old_server_interp.getSamples().size() == 2);
	CHECK(near(old_server_interp.getSamples().back().time, 0.1f, 1e-9));
}

TEST_CASE("ActiveObjectInterpolator first sample after seed") {
	ActiveObjectInterpolator interp;
	interp.setDelay(0.3f);
	interp.step(10.0f);
	interp.seed(v3f(0, 0, 0), v3f(0, 0, 0), v3f(0, 0, 0));
	interp.step(0.125f);

	// A stale sample_dt from before seed() is ignored for the first network
	// sample; its timestamp is anchored to local time instead.
	interp.addNetworkSample(60.0f, v3f(1, 0, 0), v3f(0, 0, 0), v3f(0, 0, 0), false);
	REQUIRE(interp.getSamples().size() == 2);
	CHECK(near(interp.getSamples().back().time, 0.125, 1e-9));

	// Subsequent samples continue from the previous network sample.
	interp.addNetworkSample(0.25f, v3f(2, 0, 0), v3f(0, 0, 0), v3f(0, 0, 0), false);
	REQUIRE(interp.getSamples().size() == 3);
	CHECK(near(interp.getSamples().back().time, 0.375, 1e-9));

	// Multiple network samples in the same frame: only the first is anchored
	// to local time; the second still uses sample_dt.
	ActiveObjectInterpolator same_frame;
	same_frame.setDelay(0.3f);
	same_frame.seed(v3f(0, 0, 0), v3f(0, 0, 0), v3f(0, 0, 0));
	same_frame.addNetworkSample(60.0f, v3f(1, 0, 0), v3f(0, 0, 0), v3f(0, 0, 0), false);
	REQUIRE(same_frame.getSamples().size() == 1);
	CHECK(near(same_frame.getSamples().back().time, 0.0, 1e-9));
	same_frame.addNetworkSample(0.25f, v3f(2, 0, 0), v3f(0, 0, 0), v3f(0, 0, 0), false);
	REQUIRE(same_frame.getSamples().size() == 2);
	CHECK(near(same_frame.getSamples().back().time, 0.25, 1e-9));
}

TEST_CASE("ActiveObjectInterpolator pruning and cap") {
	ActiveObjectInterpolator interp;
	interp.setDelay(0.3f);
	interp.seed(v3f(0, 0, 0), v3f(0, 0, 0), v3f(0, 0, 0));

	interp.addSample(0.5, v3f(1, 0, 0), v3f(0, 0, 0), v3f(0, 0, 0), false);
	interp.addSample(1.0, v3f(2, 0, 0), v3f(0, 0, 0), v3f(0, 0, 0), false);
	interp.step(1.2f); // render_time = 0.9
	interp.addSample(1.5, v3f(3, 0, 0), v3f(0, 0, 0), v3f(0, 0, 0), false);

	// Samples before render_time are dropped, keeping one left endpoint.
	// render_time = 0.9, so 0.5 is the left endpoint and 1.0/1.5 remain.
	REQUIRE(interp.getSamples().size() == 3);
	CHECK(near(interp.getSamples().front().time, 0.5, 1e-9));
	CHECK(near(interp.getSamples().back().time, 1.5, 1e-9));

	// The hard cap limits memory use.
	ActiveObjectInterpolator capped_interp;
	capped_interp.setDelay(0.3f);
	for (int i = 0; i <= 100; i++)
		capped_interp.addSample(i * 0.1, v3f(i, 0, 0), v3f(0, 0, 0), v3f(0, 0, 0), false);
	CHECK(capped_interp.getSamples().size() == ActiveObjectInterpolator::MAX_SAMPLES);
}

TEST_CASE("ActiveObjectInterpolator catch-up clamp") {
	ActiveObjectInterpolator interp;

	InterpSample sample;
	sample.pos = v3f(10, 0, 0);
	sample.vel = v3f(1, 0, 0);
	interp.limitCatchup(sample, v3f(0, 0, 0), 1.0f);
	// Max movement is 4 * |velocity| * dtime.
	CHECK(near(sample.pos, v3f(4, 0, 0)));

	// Zero velocity falls back to snapping to the target.
	sample.pos = v3f(10, 0, 0);
	sample.vel = v3f(0, 0, 0);
	interp.limitCatchup(sample, v3f(0, 0, 0), 1.0f);
	CHECK(near(sample.pos, v3f(10, 0, 0)));

	// Small deltas pass through unchanged.
	sample.pos = v3f(1, 0, 0);
	sample.vel = v3f(1, 0, 0);
	interp.limitCatchup(sample, v3f(0, 0, 0), 1.0f);
	CHECK(near(sample.pos, v3f(1, 0, 0)));
}

TEST_CASE("ActiveObjectInterpolator snapRotation and seed reset") {
	ActiveObjectInterpolator interp;
	interp.setDelay(0.3f);
	interp.seed(v3f(0, 0, 0), v3f(0, 0, 0), v3f(0, 0, 0));
	interp.addSample(1.0, v3f(1, 0, 0), v3f(0, 90, 0), v3f(0, 0, 0), false);

	interp.snapRotation(v3f(0, 42, 0));
	for (const auto &sample : interp.getSamples())
		CHECK(near(sample.rot, v3f(0, 42, 0)));

	interp.seed(v3f(5, 6, 7), v3f(0, 0, 0), v3f(0, 0, 0));
	REQUIRE(interp.getSamples().size() == 1);
	CHECK(near(interp.getSamples().front().pos, v3f(5, 6, 7)));
}
