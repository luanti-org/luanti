// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later
// Copyright (C) 2010-2013 celeron55, Perttu Ahola <celeron55@gmail.com>

#pragma once

#include <unordered_set>
#include <map>
#include <memory>
#include "metadata.h"
#include "mapnode.h"

/*
	NodeMetadata stores arbitary amounts of data for special blocks.
	Used for furnaces, chests and signs.

	There are two interaction methods: inventory menu and text input.
	Only one can be used for a single metadata, thus only inventory OR
	text input should exist in a metadata.
*/

class Inventory;
class IItemDefManager;
class NodeDefManager;
struct ContentFeatures;

class NodeMetadata : public SimpleMetadata
{
public:
	NodeMetadata(const IItemDefManager *item_def_mgr);
	~NodeMetadata();

	void serialize(std::ostream &os, u8 version, bool disk=true) const;
	void deSerialize(std::istream &is, u8 version);

	void clear();
	bool empty() const;

	// The inventory
	Inventory *getInventory()
	{
		return m_inventory.get();
	}

	inline bool isPrivate(const std::string &name) const
	{
		return m_privatevars.count(name) != 0;
	}

	/// Marks a key as private.
	/// @return metadata modified?
	bool markPrivate(const std::string &name, bool set);

private:
	int countNonPrivate() const;

	std::unique_ptr<Inventory> m_inventory;
	std::unordered_set<std::string> m_privatevars;
};

struct RenderCachedMetadata
{
	// sunken/covered
	content_t inner_id;
	u8 inner_param2;
};


/*
	List of metadata of all the nodes of a block
*/

typedef std::map<v3s16, NodeMetadata *> NodeMetadataMap;
typedef std::map<v3s16, RenderCachedMetadata> RenderCachedMetadataMap;

class NodeMetadataList
{
public:
	NodeMetadataList(bool is_metadata_owner = true) :
		m_is_metadata_owner(is_metadata_owner)
	{}

	~NodeMetadataList();

	void serialize(std::ostream &os, u8 blockver, bool disk = true,
		bool absolute_pos = false, bool include_empty = false) const;
	void deSerialize(std::istream &is, const IItemDefManager *item_def_mgr,
		bool absolute_pos = false);

	// Return all keys
	std::vector<v3s16> getAllKeys() const;
	// Get pointer to data
	NodeMetadata *get(v3s16 p) const;

	/// @brief Deletes data
	/// @return the old data (if it was owned)
	std::unique_ptr<NodeMetadata> remove(v3s16 p);
	/// @brief Deletes old data and sets a new one
	/// @return the old data (if it was owned)
	std::unique_ptr<NodeMetadata> set(v3s16 p, NodeMetadata *d);
	/// @brief Deletes all entries
	/// @warning Make sure no pointers are still in use!
	void clear();

	size_t size() const { return m_data.size(); }

	NodeMetadataMap::const_iterator begin() const
	{
		return m_data.begin();
	}

	NodeMetadataMap::const_iterator end() const
	{
		return m_data.end();
	}

#ifndef SERVER // Only on client
	// return copy of render cache
	RenderCachedMetadataMap getRenderCache() { return m_render_cache; }
	// clear render cache
	void clearRenderCache() { m_render_cache.clear(); }
	// Deletes old data and sets a new one with render cache update
	void set(v3s16 p, NodeMetadata *d, const ContentFeatures *f, const NodeDefManager *ndef);
	// set render cache for data
	void setRenderCache(v3s16 p, const ContentFeatures *f, const NodeDefManager *ndef);
private:
	void setRenderCacheRaw(v3s16 p, NodeMetadata *d, const ContentFeatures *f, const NodeDefManager *ndef);
#endif
private:
	int countNonEmpty() const;

	// FIXME: having a single class own or not own pointers depending on a variable
	// is not clean and prevents refactoring this to unique_ptr...
	const bool m_is_metadata_owner;
	NodeMetadataMap m_data;
#ifndef SERVER // Only on client
	RenderCachedMetadataMap m_render_cache;
#endif
};
