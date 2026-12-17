// Copyright (C) 2008-2012 Nikolaus Gebhardt
// This file is part of the "Irrlicht Engine".
// For conditions of distribution and use, see copyright notice in irrlicht.h

#pragma once

#include "irr_ptr.h"
#include "irr_types.h"
#include "IReferenceCounted.h"
#include "EPrimitiveTypes.h"
#include "SVertexIndex.h"
#include "HWBuffer.h"
#include <algorithm>
#include <vector>
#include <variant>

namespace scene
{

/// Buffer for storing indices, upgrades itself to 32-bit if necessary.
/// A 16-bit buffer is guaranteed to hold values < U16_MAX.
struct IndexBuffer : public virtual IReferenceCounted, public HWBuffer
{
	/// Generate an index buffer with indices n-1, n-2, ..., 1, 0
	static irr_ptr<IndexBuffer> make_descending(u32 n);

	HWBuffer::Type getBufferType() const override
	{ return HWBuffer::Type::INDEX; }

	const void *getData() const override;
	void *getData();

	u32 getElementSize() const override;

	u32 getCount() const override;

	bool empty() const { return getCount() == 0; }

	video::E_INDEX_TYPE getIndexType() const;

	/// Get the i-th index
	u32 get(u32 i) const;

	/// Reserve space for up to `cap` many indices for vertices up to n_verts
	void reserve(u32 cap, u32 n_verts = 0);

	/// Add an index, upgrading the buffer to 32-bit if necessary
	void pushBack(u32 index);

	/// Append all indices in the range [it, last), adding an offset to each index.
	template<typename It>
	void append(It first, It last, u32 offset = 0)
	{
		const u32 n_old = getCount();
		if (auto *vec_16 = std::get_if<std::vector<u16>>(&data)) {
			if (std::all_of(first, last, [&](u16 index) { return index < U16_MAX - offset; })) {
				// all indices will fit into 16-bit, even after offsetting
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

	void append(const IndexBuffer &ibuf, u32 offset = 0)
	{
		std::visit([&](auto &vec) {
			append(vec.begin(), vec.end(), offset);
		}, ibuf.data);
	}

	/// Calculate how many geometric primitives would be drawn
	u32 getPrimitiveCount(E_PRIMITIVE_TYPE primitiveType) const;

	std::variant<std::vector<u16>, std::vector<u32>> data;
};

} // end namespace scene
