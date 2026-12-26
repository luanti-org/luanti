// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later
// Copyright (C) 2026 Luanti core developers

#include "activeobject.h"
#include "catch.h"
#include "server/unit_sao.h"
#include "util/serialize.h"

#include <cmath>
#include <sstream>

TEST_CASE("AO_CMD_UPDATE_POSITION serialization includes sample_dt") {
	const v3f pos(1, 2, 3);
	const v3f vel(4, 5, 6);
	const v3f accel(7, 8, 9);
	const v3f rot(10, 20, 30);
	const bool do_interpolate = true;
	const bool is_movement_end = false;
	const f32 update_interval = 0.09f;
	const bool do_interpolate_rotation = true;
	const f32 sample_dt = 0.25f;

	std::string msg = UnitSAO::generateUpdatePositionCommand(
			pos, vel, accel, rot, do_interpolate, is_movement_end,
			update_interval, do_interpolate_rotation, sample_dt);

	std::istringstream is(msg, std::ios::binary);
	CHECK(readU8(is) == AO_CMD_UPDATE_POSITION);
	CHECK(readV3F32(is) == pos);
	CHECK(readV3F32(is) == vel);
	CHECK(readV3F32(is) == accel);
	CHECK(readV3F32(is) == rot);
	CHECK(readU8(is) == do_interpolate);
	CHECK(readU8(is) == is_movement_end);
	CHECK(std::fabs(readF32(is) - update_interval) < 1e-6f);
	CHECK(readU8(is) == do_interpolate_rotation);
	REQUIRE(canRead(is));
	CHECK(std::fabs(readF32(is) - sample_dt) < 1e-6f);
	CHECK(!canRead(is));
}
