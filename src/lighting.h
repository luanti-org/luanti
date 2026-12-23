// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later
// Copyright (C) 2021 x2048, Dmitry Kostenko <codeforsmile@gmail.com>

#pragma once
#include "irrlichttypes.h"
#include "SColor.h"
#include "irr_v3d.h"

#include "irr_v3d.h"

/**
 * Parameters for automatic exposure compensation
 *
 * Automatic exposure compensation uses the following equation:
 *
 * wanted_exposure = 2^exposure_correction / clamp(observed_luminance, 2^luminance_min, 2^luminance_max)
 *
 */
struct AutoExposure
{
	/// @brief Minimum boundary for computed luminance
	float luminance_min;
	/// @brief Maximum boundary for computed luminance
	float luminance_max;
	/// @brief Luminance bias. Higher values make the scene darker, can be negative.
	float exposure_correction;
	/// @brief Speed of transition from dark to bright scenes
	float speed_dark_bright;
	/// @brief Speed of transition from bright to dark scenes
	float speed_bright_dark;
	/// @brief Power value for center-weighted metering. Value of 1.0 measures entire screen uniformly
	float center_weight_power;

	constexpr AutoExposure()
		: luminance_min(-3.f),
		luminance_max(-3.f),
		exposure_correction(0.0f),
		speed_dark_bright(1000.f),
		speed_bright_dark(1000.f),
		center_weight_power(1.f)
	{}
};

/*
 * Describes the "static" lighting parameters for a player.
 *
 * The difference is that these are baked into the map block meshes and require
 * more work to update.
 */
struct StaticLighting
{
	static constexpr int LIGHT_CURVE_SIZE = 16;

	// Light curve: used to decode map light (0-15) into intensity (0-255)
	bool light_curve_set = false;
	u8 light_curve[LIGHT_CURVE_SIZE];

	// Ambient occlusion gamma
	float ao_gamma = 1.8f;

	bool operator==(const StaticLighting &other) const;
	bool operator!=(const StaticLighting &other) const {
		return !(*this == other);
	}
};

/**
 * Parameters for set color and intensity of night and day light.
 *
 * Light color is calculated in function get_sunlight_color.
 * Variable daynight_ration can be from 0 to 1000.
 *
 * sky_light->r = color_offset.X+color_ratio_coef.X*daynight_ratio;
 * sky_light->g = color_offset.Y+color_ratio_coef.Y*daynight_ratio;
 * sky_light->b = color_offset.Z+color_ratio_coef.Z*daynight_ratio;
 *
 */
struct SkyLight
{
	/// @brief Sunlight color offset
	v3f color_offset;
	/// @brief Sunlight color dayratio effect
	v3f color_ratio_coef;

	constexpr SkyLight()
		: color_offset{-0.04, -0.04, 0.078},
		color_ratio_coef{1e-3, 1e-3, 0.98e-3}
	{}
};

/** Describes ambient light settings for a player
 */
struct Lighting
{
	AutoExposure exposure;
	SkyLight sky_light;
	float shadow_intensity {0.0f};
	float saturation {1.0f};
	float volumetric_light_strength {0.0f};
	video::SColor shadow_tint {255, 0, 0, 0};
	float bloom_intensity {0.05f};
	float bloom_strength_factor {1.0f};
	float bloom_radius {1.0f};
	v3f shadow_direction;

	StaticLighting static_;
};
