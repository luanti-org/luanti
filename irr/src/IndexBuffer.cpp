// Copyright (C) 2027 Luanti contributors
// Copyright (C) 2008-2012 Nikolaus Gebhardt
// This file is part of the "Irrlicht Engine".
// For conditions of distribution and use, see copyright notice in irrlicht.h

#include "IndexBuffer.h"
#include "irr_types.h"

#include <algorithm>
#include <numeric>
#include <stdexcept>

template<class T>
static std::vector<T> iota_descending(T n)
{
	std::vector<T> v(n);
	std::iota(v.rbegin(), v.rend(), 0);
	return v;
}

namespace scene
{

IndexVector::IndexVector(std::initializer_list<u32> indices)
{
	if (std::all_of(indices.begin(), indices.end(), [](u32 i) { return i < U16_MAX; })) {
		data = std::vector<u16>(indices.begin(), indices.end());
	} else {
		data = std::vector<u32>(indices);
	}
}

IndexVector IndexVector::make_descending(u32 n)
{
	if (n <= U16_MAX)
		return IndexVector(iota_descending<u16>(n));
	return IndexVector(iota_descending<u32>(n));
}

const void *IndexVector::getData() const
{
	return std::visit([](const auto &vec) {
		return static_cast<const void *>(vec.data());
	}, data);
}

void *IndexVector::getData()
{
	return std::visit([](auto &vec) {
		return static_cast<void *>(vec.data());
	}, data);
}

u32 IndexVector::getElementSize() const
{
	if (std::holds_alternative<std::vector<u16>>(data))
		return sizeof(u16);
	if (std::holds_alternative<std::vector<u32>>(data))
		return sizeof(u32);
	IRR_CODE_UNREACHABLE();
}

u32 IndexVector::getCount() const
{
	return std::visit([](const auto &vec) {
		return static_cast<u32>(vec.size());
	}, data);
}

video::E_INDEX_TYPE IndexVector::getIndexType() const
{
	if (std::holds_alternative<std::vector<u16>>(data))
		return video::EIT_16BIT;
	if (std::holds_alternative<std::vector<u32>>(data))
		return video::EIT_32BIT;
	IRR_CODE_UNREACHABLE();
}

u32 IndexVector::get(u32 i) const
{
	return std::visit([i](const auto &vec) {
		return static_cast<u32>(vec[i]);
	}, data);
}

void IndexVector::reserve(u32 cap, u32 n_verts)
{
	const auto *vec_16 = std::get_if<std::vector<u16>>(&data);
	if (vec_16 && n_verts >= U16_MAX) {
		std::vector<u32> v;
		v.reserve(cap);
		v.insert(v.end(), vec_16->begin(), vec_16->end());
		data = std::move(v);
	} else {
		std::visit([&](auto &vec) {
			vec.reserve(cap);
		}, data);
	}
}

void IndexVector::resize(u32 size)
{
	std::visit([&](auto &vec) {
		vec.resize(size);
	}, data);
}

void IndexVector::pushBack(u32 index)
{
	if (auto *vec_16 = std::get_if<std::vector<u16>>(&data)) {
		// Note: < instead of <= to be safe
		if (index < U16_MAX) {
			vec_16->push_back(static_cast<u16>(index));
			return;
		}
		data = std::vector<u32>(vec_16->begin(), vec_16->end());
	}
	std::get<std::vector<u32>>(data).push_back(index);
}

// TODO remove once we have proper checked operations
static u32 ckd_sub(u32 lhs, u32 rhs)
{
	if (rhs > lhs)
		throw std::underflow_error("lhs - rhs < 0");
	return lhs - rhs;
}

u32 IndexVector::getPrimitiveCount(E_PRIMITIVE_TYPE primitiveType) const
{
	const u32 indexCount = getCount();
	switch (primitiveType) {
	case scene::EPT_POINTS:
		return indexCount;
	case scene::EPT_LINE_STRIP:
		return ckd_sub(indexCount, 1);
	case scene::EPT_LINE_LOOP:
		return indexCount;
	case scene::EPT_LINES:
		return indexCount / 2;
	case scene::EPT_TRIANGLE_STRIP:
		return ckd_sub(indexCount, 2);
	case scene::EPT_TRIANGLE_FAN:
		return ckd_sub(indexCount, 2);
	case scene::EPT_TRIANGLES:
		return indexCount / 3;
	case scene::EPT_POINT_SPRITES:
		return indexCount;
	}
	return 0;
}

} // end namespace scene
