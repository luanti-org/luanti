// Copyright (C) 2027 Luanti contributors
// Copyright (C) 2008-2012 Nikolaus Gebhardt
// This file is part of the "Irrlicht Engine".
// For conditions of distribution and use, see copyright notice in irrlicht.h

#pragma once

#include "irr_types.h"
#include "IReferenceCounted.h"
#include "EPrimitiveTypes.h"
#include "SVertexIndex.h"
#include "HWBuffer.h"
#include <algorithm>
#include <cassert>
#include <vector>
#include <variant>
#include <initializer_list>

namespace scene
{

/// Variant of vectors for indices, upgrades itself to 32-bit if necessary.
/// 16-bit storage is guaranteed to hold values < U16_MAX.
struct IndexVector
{
	IndexVector() = default;

	IndexVector(std::initializer_list<u32> indices);

	/// @note given indices must be != U16_MAX
	explicit IndexVector(std::vector<u16> &&indices) : data(std::move(indices)) {}

	explicit IndexVector(std::vector<u32> &&indices) : data(std::move(indices)) {}

	/// Generate indices n-1, n-2, ..., 1, 0
	static IndexVector make_descending(u32 n);

	/// Pointer to the indices, which are u16 or u32 depending on getIndexType()
	const void *getData() const;
	void *getData();

	/// Size of one index in bytes
	u32 getElementSize() const;

	/// Number of indices
	u32 getCount() const;

	bool empty() const { return getCount() == 0; }

	video::E_INDEX_TYPE getIndexType() const;

	/// Get the i-th index
	u32 get(u32 i) const;

	/// Reserve space for up to `cap` many indices for vertices up to n_verts
	void reserve(u32 cap, u32 n_verts = 0);

	/// Resize to given size (pads with zeroes if growing)
	void resize(u32 size);

	/// Add an index, upgrading to 32-bit if necessary
	void pushBack(u32 index);

	/// Append all indices in the range [it, last), adding an offset to each index.
	template<typename It>
	void append(It first, It last, u32 offset = 0)
	{
		const u32 n_old = getCount();
		if (auto *vec_16 = std::get_if<std::vector<u16>>(&data)) {
			const auto fits_u16 = offset < U16_MAX &&
					std::all_of(first, last, [&](auto index) { return index < U16_MAX - offset; });
			if (fits_u16) {
				vec_16->insert(vec_16->end(), first, last);
			} else {
				std::vector<u32> vec_32;
				vec_32.reserve(vec_16->size() + std::distance(first, last));
				vec_32.insert(vec_32.end(), vec_16->begin(), vec_16->end());
				vec_32.insert(vec_32.end(), first, last);
				data = std::move(vec_32);
			}
		} else {
			auto &vec_32 = std::get<std::vector<u32>>(data);
			vec_32.insert(vec_32.end(), first, last);
		}
		// Apply the offset
		if (offset != 0) {
			std::visit([&](auto &vec) {
				for (u32 i = n_old; i < vec.size(); ++i)
					vec[i] += offset;
			}, data);
		}
	}

	/// Append all indices of `other`, adding an offset to each index.
	void append(const IndexVector &other, u32 offset = 0)
	{
		assert(&other != this);
		std::visit([&](auto &vec) {
			append(vec.begin(), vec.end(), offset);
		}, other.data);
	}

	/// Calculate how many geometric primitives would be drawn
	u32 getPrimitiveCount(E_PRIMITIVE_TYPE primitiveType) const;

	std::variant<std::vector<u16>, std::vector<u32>> data;
};

/// Index buffer that can be uploaded to the GPU by the driver.
struct IndexBuffer final : public virtual IReferenceCounted, public HWBuffer
{
	IndexBuffer() = default;

	explicit IndexBuffer(IndexVector &&indices) : data(std::move(indices)) {}

	HWBuffer::Type getBufferType() const override
	{ return HWBuffer::Type::INDEX; }

	const void *getData() const override
	{ return data.getData(); }

	u32 getElementSize() const override
	{ return data.getElementSize(); }

	u32 getCount() const override
	{ return data.getCount(); }

	video::E_INDEX_TYPE getIndexType() const
	{ return data.getIndexType(); }

	IndexVector data;
};

} // end namespace scene
