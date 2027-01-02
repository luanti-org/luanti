// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later
// Copyright (C) 2024 sfan5

#include "test.h"

#include "mock_server.h"
#include "server/luaentity_sao.h"
#include "serverenvironment.h"
#include "servermap.h"
#include "emerge.h"

/*
 * Tests how SAOs behave in the server environment.
 * See also test_serveractiveobjectmgr.cpp and test_activeobject.cpp for other tests.
 */

class TestSAO : public TestBase
{
public:
	TestSAO() { TestManager::registerTestModule(this); }
	const char *getName() { return "TestSAO"; }

	void runTests(IGameDef *gamedef);

	void testStaticSave(ServerEnvironment *env);
	void testNotSaved(ServerEnvironment *env);
	void testActivate(ServerEnvironment *env);
	void testReactivate(ServerEnvironment *env);
	void testStaticToFalse(ServerEnvironment *env);
	void testStaticToTrue(ServerEnvironment *env);
	void testShutdown(ServerEnvironment *env);
	void testUpdateStaticData(ServerEnvironment *env);
	void testDistanceResave(ServerEnvironment *env);
	void testInvalidStaticDataUpdate(ServerEnvironment *env);

private:
	void runLua(ServerEnvironment *env, const char *code);
	// enough for both removeRemovedObjects and deactivateFarObjects to be called
	// use as param to ServerEnvironment::step()
	float m_step_interval;
};

static TestSAO g_test_instance;

const static char *helper_lua_src = R"(
test_object = false
local function assert_objectref(self)
	assert(self.object:is_valid(), "ObjectRef is not valid in callback")
end
local def = {
	on_activate = assert_objectref,
	on_deactivate = assert_objectref,
	on_step = assert_objectref,
	get_staticdata = assert_objectref,
}
core.register_entity(":test:static", table.copy(def))
def.initial_properties = { static_save = false }
core.register_entity(":test:non_static", table.copy(def))
core.register_entity(":test:save_request", {
	on_deactivate = function(self)
		self.object:request_save() -- must not duplicate object
		assert(self.object:is_valid())
	end,
	on_activate = function(self)
		test_object = self.object
		self.save_calls = 0
		self.value = "initial data"
		self.object:request_save()
		assert(self.object:is_valid())
	end,
	get_staticdata = function(self)
		self.save_calls = self.save_calls + 1
		if self.request_again then
			self.request_again = false
			self.object:request_save()
		end
		if self.disable_on_save then
			self.object:set_properties({static_save = false})
		end
		assert(self.object:is_valid())
		if self.remove_on_save then
			self.object:remove()
		end
		return self.value
	end,
})

)";

void TestSAO::runTests(IGameDef *gamedef)
{
	MockServer server(getTestTempDirectory());

	const auto helper_lua = getTestTempFile();
	{
		std::ofstream ofs(helper_lua, std::ios::out | std::ios::binary);
		ofs << helper_lua_src;
		std::ofstream ofs2(server.getWorldPath() + DIR_DELIM "world.mt",
			std::ios::out | std::ios::binary);
		ofs2 << "backend = dummy\n";
	}

	server.createScripting();

	// unfortunately we have to create a lot since a DummyMap doesn't cut it.
	// TODO: best to factor entity mgmt out of ServerEnvironment, also
	//       EmergeManager should become mockable
	MetricsBackend mb;
	EmergeManager emerge(&server, &mb);
	auto map = std::make_unique<ServerMap>(server.getWorldPath(), gamedef, &emerge, &mb);
	ServerEnvironment env(std::move(map), &server, &mb);

	try {
		auto script = server.getScriptIface();
		script->loadBuiltin();
		script->loadMod(helper_lua, BUILTIN_MOD_NAME);
		script->initializeEnvironment(&env);
	} catch (ModError &e) {
		rawstream << e.what() << std::endl;
		num_tests_failed = 1;
		return;
	}

	env.loadMeta();

	m_step_interval = std::max(
		g_settings->getFloat("active_block_mgmt_interval"), 0.5f) + 0.1f;

	TEST(testStaticSave, &env);
	TEST(testNotSaved, &env);
	TEST(testActivate, &env);
	TEST(testReactivate, &env);
	TEST(testStaticToFalse, &env);
	TEST(testStaticToTrue, &env);
	TEST(testUpdateStaticData, &env);
	TEST(testDistanceResave, &env);
	TEST(testInvalidStaticDataUpdate, &env);
	// must be last since it shuts down the environment
	TEST(testShutdown, &env);

	env.deactivateBlocksAndObjects();
}

static LuaEntitySAO *add_entity(ServerEnvironment *env, v3f pos, const char *name)
{
	auto obj_u = std::make_unique<LuaEntitySAO>(env, pos, name, "");
	auto obj = obj_u.get();
	u16 id = env->addActiveObject(std::move(obj_u));
	if (!id || obj->isGone())
		return nullptr;
	return obj;
}

static u16 assert_active_in_block(MapBlock *block, u16 obj_id = 0)
{
	const auto &so = block->m_static_objects;
	UASSERTEQ(size_t, so.getStoredSize(), 0);
	UASSERTEQ(size_t, so.getActiveSize(), 1);
	if (obj_id) {
		UASSERT(so.getAllActives().count(obj_id) == 1);
	} else {
		obj_id = so.getAllActives().begin()->first;
		UASSERT(obj_id != 0);
	}
	return obj_id;
}

void TestSAO::runLua(ServerEnvironment *env, const char *code)
{
	const auto path = getTestTempFile();
	{
		std::ofstream ofs(path, std::ios::out | std::ios::binary);
		ofs << code;
	}
	env->getScriptIface()->loadScript(path);
}

void TestSAO::testStaticSave(ServerEnvironment *env)
{
	Map &map = env->getMap();

	const v3f testpos(0, -66 * BS, 0);
	const v3s16 testblockpos = getNodeBlockPos(floatToInt(testpos, BS));

	auto obj = add_entity(env, testpos, "test:static");
	UASSERT(obj);
	const u16 obj_id = obj->getId();

	// static data should have been created
	UASSERT(obj->accessObjectProperties()->static_save);
	UASSERT(obj->m_static_exists);
	UASSERTEQ(auto, obj->m_static_block, testblockpos);
	// check that it's really in there
	auto *block = map.getBlockNoCreateNoEx(testblockpos);
	UASSERT(block);
	assert_active_in_block(block, obj_id);

	// Since we have no active blocks, stepping will deactivate it.
	env->step(m_step_interval);

	obj = nullptr; // dangling reference
	UASSERT(!env->getActiveObject(obj_id));
	UASSERTEQ(size_t, block->m_static_objects.getStoredSize(), 1);
	UASSERTEQ(size_t, block->m_static_objects.getActiveSize(), 0);
}

void TestSAO::testNotSaved(ServerEnvironment *env)
{
	Map &map = env->getMap();

	const v3f testpos(0, 4 * BS, 0);
	const v3s16 testblockpos = getNodeBlockPos(floatToInt(testpos, BS));

	// make sure matching block exists (see below)
	auto *block = map.emergeBlock(testblockpos, true);
	UASSERT(block);

	auto obj = add_entity(env, testpos, "test:non_static");
	UASSERT(obj);
	const u16 obj_id = obj->getId();

	UASSERT(!obj->accessObjectProperties()->static_save);
	UASSERT(!obj->m_static_exists);
	UASSERTEQ(size_t, block->m_static_objects.size(), 0);

	// Non-static objects are only unloaded together with their block, so doing
	// this will *not* delete it.
	env->step(m_step_interval);

	UASSERT(env->getActiveObject(obj_id) == obj);

	// Here we force the block to be unloaded, this has the expected effect.
	map.timerUpdate(10.0f, 5.0f, -1);
	env->step(m_step_interval);

	block = nullptr;
	obj = nullptr;
	UASSERT(!env->getActiveObject(obj_id));
	block = map.emergeBlock(testblockpos, false);
	if (block)
		UASSERTEQ(size_t, block->m_static_objects.size(), 0);
}

void TestSAO::testActivate(ServerEnvironment *env)
{
	Map &map = env->getMap();

	const v3f testpos(0, 0, 100 * BS);
	const v3s16 testblockpos = getNodeBlockPos(floatToInt(testpos, BS));

	// this time insert the static object manually
	StaticObject s_obj;
	{
		auto obj = std::make_unique<LuaEntitySAO>(env, testpos, "test:save_request", "");
		s_obj = StaticObject(obj.get(), obj->getBasePosition());
	}

	auto *block = map.emergeBlock(testblockpos, true);
	UASSERT(block);
	block->m_static_objects.insert(0, s_obj);

	// this will convert it to an active object
	env->forceActivateBlock(block);

	const u16 obj_id = assert_active_in_block(block);
	auto *obj = env->getActiveObject(obj_id);
	UASSERT(obj);

	// same conditions as testStaticSave
	UASSERT(obj->m_static_exists);
	UASSERTEQ(auto, obj->m_static_block, testblockpos);

	env->step(0.0f);
	UASSERT(block->m_static_objects.getAllActives().at(obj_id).data.find(
			"initial data") != std::string::npos);
	runLua(env, "assert(test_object:get_luaentity().save_calls == 1)");

	// let the object be deactivated, it causes a warning when we unload
	// MapBlocks in further tests otherwise
	// FIXME: figure out if this is a bug that needs to be fixed
	env->step(m_step_interval);
	UASSERTEQ(size_t, block->m_static_objects.getStoredSize(), 1);
	UASSERTEQ(size_t, block->m_static_objects.getActiveSize(), 0);
}

void TestSAO::testReactivate(ServerEnvironment *env)
{
	Map &map = env->getMap();

	const v3f testpos(0, 10 * BS, 50 * BS);
	const v3s16 testblockpos = getNodeBlockPos(floatToInt(testpos, BS));

	ServerActiveObject *obj = add_entity(env, testpos, "test:static");
	UASSERT(obj);
	u16 obj_id = obj->getId();

	auto *block = map.getBlockNoCreateNoEx(testblockpos);
	UASSERT(block);
	assert_active_in_block(block, obj_id);

	// Test reactivating blocks that contain deactivated objects that
	// have no been fully removed yet
	obj->m_known_by_count = 1; // causes step to not remove the object
	env->step(m_step_interval);
	auto const &active_blocks = env->getActiveBlocks();
	UASSERT(active_blocks.find(testblockpos) == active_blocks.end());
	obj_id = assert_active_in_block(block);
	obj = env->getActiveObject(obj_id);
	UASSERT(obj); // Object still exists but is marked as gone
	UASSERT(obj->isGone());
	obj->m_known_by_count = 0;

	env->forceActivateBlock(block);
	obj_id = assert_active_in_block(block);
	obj = env->getActiveObject(obj_id);
	UASSERT(obj);
	UASSERT(!obj->isGone()); // Object is valid again

	// Deactivate again
	env->step(m_step_interval);
	const auto &so = block->m_static_objects;
	UASSERTEQ(size_t, so.getStoredSize(), 1);
	UASSERTEQ(size_t, so.getActiveSize(), 0);
}

void TestSAO::testStaticToFalse(ServerEnvironment *env)
{
	Map &map = env->getMap();

	const v3f testpos(0, 0, -22 * BS);
	const v3s16 testblockpos = getNodeBlockPos(floatToInt(testpos, BS));

	/*
	 * This test represents an edge case where static_save changed from true
	 * to false while the server was off.
	 */

	StaticObject s_obj;
	{
		auto obj = std::make_unique<LuaEntitySAO>(env, testpos, "test:non_static", "");
		// since the object is not added, it doesn't read info from Lua and retains
		// the default value. This is what allows us to do this.
		UASSERT(obj->isStaticAllowed());
		s_obj = StaticObject(obj.get(), obj->getBasePosition());
	}

	auto *block = map.emergeBlock(testblockpos, true);
	UASSERT(block);
	block->m_static_objects.insert(0, s_obj);

	env->forceActivateBlock(block);

	const u16 obj_id = assert_active_in_block(block);
	auto *obj = env->getActiveObject(obj_id);
	UASSERT(obj);

	// environment must remember place of static data
	UASSERT(obj->m_static_exists);
	UASSERTEQ(auto, obj->m_static_block, testblockpos);

#if 0
	/*
	 * FIXME: needs investigation
	 * When using this code path the test fails and there's also a warning.
	 * The problem is that the block is unloaded while the object is still in the
	 * active list, removeFarObjects() has no chance at doing something.
	 * This seems to be a general issue that in practice only applies with static_save=false.
	 */
	map.timerUpdate(10.0f, 5.0f, -1);
	env->step(m_step_interval);
#else
	obj->markForRemoval();
	env->step(m_step_interval);
#endif

	block = nullptr;
	obj = nullptr;
	UASSERT(!env->getActiveObject(obj_id));
	// static data must have been deleted
	block = map.emergeBlock(testblockpos, false);
	if (block)
		UASSERTEQ(size_t, block->m_static_objects.size(), 0);
}

void TestSAO::testStaticToTrue(ServerEnvironment *env)
{
	Map &map = env->getMap();

	const v3f testpos(123 * BS, 5 * BS, 0);
	const v3s16 testblockpos = getNodeBlockPos(floatToInt(testpos, BS));

	auto obj = add_entity(env, testpos, "test:non_static");
	UASSERT(obj);
	const u16 obj_id = obj->getId();

	UASSERT(!obj->m_static_exists);
	obj->accessObjectProperties()->static_save = true;

	env->step(m_step_interval);

	obj = nullptr;
	UASSERT(!env->getActiveObject(obj_id));

	// data must have been newly saved
	auto *block = map.getBlockNoCreateNoEx(testblockpos);
	UASSERT(block);
	UASSERTEQ(size_t, block->m_static_objects.getStoredSize(), 1);
	UASSERTEQ(size_t, block->m_static_objects.getActiveSize(), 0);
}

void TestSAO::testShutdown(ServerEnvironment *env)
{
	Map &map = env->getMap();

	const v3f testpos1(0, 0, 200 * BS);
	const v3s16 testblockpos1 = getNodeBlockPos(floatToInt(testpos1, BS));
	const v3f testpos2(0, 0, -200 * BS);
	const v3s16 testblockpos2 = getNodeBlockPos(floatToInt(testpos2, BS));

	auto obj1 = add_entity(env, testpos1, "test:static");
	UASSERT(obj1);
	const u16 obj1_id = obj1->getId();

	// Pretend a client knows about the object and step to trigger
	// deactivateFarObjects.
	obj1->m_known_by_count = 1;
	env->step(m_step_interval);

	// It should have been marked for deactivation, but kept active.
	UASSERT(env->getActiveObject(obj1_id) == obj1);
	UASSERT(obj1->isGone() && !obj1->isPendingRemoval());
	UASSERT(obj1->m_static_exists);
	UASSERTEQ(auto, obj1->m_static_block, testblockpos1);
	auto *block1 = map.getBlockNoCreateNoEx(testblockpos1);
	UASSERT(block1);
	assert_active_in_block(block1, obj1_id);

	// For comparison, an object that is removed right before shutdown
	auto obj2 = add_entity(env, testpos2, "test:static");
	UASSERT(obj2);
	const u16 obj2_id = obj2->getId();
	auto *block2 = map.getBlockNoCreateNoEx(testblockpos2);
	UASSERT(block2);
	assert_active_in_block(block2, obj2_id);
	obj2->markForRemoval();

	// Shutdown
	env->deactivateBlocksAndObjects();
	obj1 = nullptr;
	obj2 = nullptr;

	UASSERT(!env->getActiveObject(obj1_id));
	UASSERT(!env->getActiveObject(obj2_id));

	// obj1 should have been saved
	UASSERTEQ(size_t, block1->m_static_objects.getStoredSize(), 1);
	UASSERTEQ(size_t, block1->m_static_objects.getActiveSize(), 0);

	// obj2 should have been removed
	UASSERTEQ(size_t, block2->m_static_objects.size(), 0);
}

void TestSAO::testUpdateStaticData(ServerEnvironment *env)
{
	ServerMap &map = env->getServerMap();
	LuaEntitySAO *obj = add_entity(env, v3f(1100 * BS, 0, 0), "test:save_request");
	UASSERT(obj);
	const u16 id = obj->getId();
	const v3s16 old_block_pos = obj->m_static_block;
	MapBlock *old_block = map.getBlockNoCreateNoEx(old_block_pos);
	old_block->resetModified();

	runLua(env, R"(
		local self = test_object:get_luaentity()
		assert(self.save_calls == 1)
		self.value = "update 1"
		test_object:request_save()
		test_object:request_save()
		assert(self.save_calls == 1)
	)");
	env->step(0.0f);
	runLua(env, "assert(test_object:get_luaentity().save_calls == 2)");
	UASSERT(old_block->m_static_objects.getAllActives().at(id).data.find(
			"update 1") != std::string::npos);
	UASSERT(old_block->getModified() >= MOD_STATE_WRITE_NEEDED);
	env->step(0.0f);
	runLua(env, "assert(test_object:get_luaentity().save_calls == 2)");

	obj->setPos(v3f(1120 * BS, 0, 0));
	const v3s16 new_block_pos = getNodeBlockPos(floatToInt(obj->getBasePosition(), BS));
	runLua(env, R"(
		test_object:get_luaentity().value = "update 2"
		test_object:request_save()
		assert(test_object:get_luaentity().save_calls == 2)
	)");
	env->step(0.0f);
	runLua(env, "assert(test_object:get_luaentity().save_calls == 3)");
	UASSERT(!obj->isGone());
	UASSERTEQ(v3s16, obj->m_static_block, new_block_pos);
	UASSERTEQ(size_t, old_block->m_static_objects.getActiveSize(), 0);
	MapBlock *new_block = map.getBlockNoCreateNoEx(new_block_pos);
	assert_active_in_block(new_block, id);
	UASSERT(new_block->getModified() >= MOD_STATE_WRITE_NEEDED);
	UASSERT(old_block->getModified() >= MOD_STATE_WRITE_NEEDED);

	const std::string data = new_block->m_static_objects.getAllActives().at(id).data;
	UASSERT(data.find("update 2") != std::string::npos);
	UASSERT(data.find("update 1") == std::string::npos);

	// The normal map save writes the refreshed data while the object is
	// still active. Remove it in memory and reload to verify database contents.
	map.save(MOD_STATE_WRITE_NEEDED);
	UASSERTEQ(u32, new_block->getModified(), MOD_STATE_CLEAN);

	// A request from serialization must wait for the next step.
	runLua(env, R"(
		test_object:get_luaentity().request_again = true
		test_object:request_save()
	)");
	env->step(0.0f);
	runLua(env, "assert(test_object:get_luaentity().save_calls == 4)");
	env->step(0.0f);
	runLua(env, "assert(test_object:get_luaentity().save_calls == 5)");
	env->step(0.0f);
	runLua(env, "assert(test_object:get_luaentity().save_calls == 5)");

	obj->markForRemoval();
	env->step(m_step_interval);

	new_block = map.loadBlock(new_block_pos);
	UASSERT(new_block);
	UASSERTEQ(size_t, new_block->m_static_objects.getStoredSize(), 1);
	UASSERTEQ(std::string, new_block->m_static_objects.getAllStored().front().data, data);
	old_block = map.loadBlock(old_block_pos);
	UASSERTEQ(size_t, old_block->m_static_objects.size(), 0);
	new_block->m_static_objects.clear();
	UASSERT(map.deleteBlock(new_block_pos));
	UASSERT(map.deleteBlock(old_block_pos));
}

void TestSAO::testDistanceResave(ServerEnvironment *env)
{
	LuaEntitySAO *obj = add_entity(env, v3f(1500 * BS, 0, 0), "test:save_request");
	UASSERT(obj);
	const u16 id = obj->getId();
	MapBlock *old_block = env->getMap().getBlockNoCreateNoEx(obj->m_static_block);
	env->getForceloadedBlocks()->insert(old_block->getPos());

	runLua(env, "test_object:get_luaentity().value = 'distance update'");

	obj->setPos(v3f(1600 * BS, 0, 0));
	const v3s16 new_block_pos = getNodeBlockPos(floatToInt(obj->getBasePosition(), BS));
	MapBlock *new_block = env->getMap().emergeBlock(new_block_pos);
	env->getForceloadedBlocks()->insert(new_block_pos);
	env->step(m_step_interval);

	UASSERT(!obj->isGone());
	UASSERTEQ(v3s16, obj->m_static_block, new_block_pos);
	UASSERTEQ(size_t, old_block->m_static_objects.getActiveSize(), 0);
	UASSERT(new_block->m_static_objects.getAllActives().at(id).data.find(
			"distance update") != std::string::npos);
	UASSERT(new_block->getModified() != MOD_STATE_CLEAN);

	env->getForceloadedBlocks()->erase(old_block->getPos());
	env->getForceloadedBlocks()->erase(new_block_pos);
	obj->markForRemoval();
	env->step(m_step_interval);
}

void TestSAO::testInvalidStaticDataUpdate(ServerEnvironment *env)
{
	ServerMap &map = env->getServerMap();

	LuaEntitySAO *obj = add_entity(env, v3f(1140 * BS, 0, 0), "test:save_request");
	UASSERT(obj);
	const v3s16 block_pos = obj->m_static_block;
	MapBlock *previous_block = map.getBlockNoCreateNoEx(block_pos);
	previous_block->resetModified();

	runLua(env, R"(
		test_object:set_pos({x = 1160, y = 0, z = 0})
		test_object:set_properties({static_save = false})
		test_object:request_save()
		test_object:request_save() -- repeated request
	)");
	env->step(0.0f);
	UASSERT(!obj->m_static_exists);
	UASSERT(!obj->isGone());
	UASSERTEQ(size_t, previous_block->m_static_objects.size(), 0);
	UASSERT(previous_block->getModified() >= MOD_STATE_WRITE_NEEDED);

	runLua(env, R"(
		assert(test_object:get_luaentity().save_calls == 1)
		test_object:set_properties({static_save = true})
		test_object:request_save()
		test_object:get_luaentity().disable_on_save = true
		test_object:request_save()
		assert(test_object:get_luaentity().save_calls == 1)
	)");
	env->step(0.0f);
	runLua(env, "assert(test_object:get_luaentity().save_calls == 2)");
	UASSERT(!obj->m_static_exists);
	MapBlock *block = map.getBlockNoCreateNoEx(
			getNodeBlockPos(floatToInt(obj->getBasePosition(), BS)));
	if (block)
		UASSERTEQ(size_t, block->m_static_objects.size(), 0);

	runLua(env, R"(
		test_object:remove()
		test_object:request_save()
	)");
	env->step(m_step_interval);

	obj = add_entity(env, v3f(1160 * BS, 0, 0), "test:save_request");
	UASSERT(obj);
	block = env->getMap().getBlockNoCreateNoEx(obj->m_static_block);
	const u16 id = obj->getId();
	const std::string data = block->m_static_objects.getAllActives().at(id).data;
	runLua(env, R"(
		test_object:get_luaentity().value = "must not be saved"
		test_object:get_luaentity().remove_on_save = true
		test_object:request_save()
	)");
	env->step(0.0f);
	obj = dynamic_cast<LuaEntitySAO *>(env->getActiveObject(id));
	UASSERT(!obj || obj->isPendingRemoval());
	const auto &active = block->m_static_objects.getAllActives();
	if (auto it = active.find(id); it != active.end())
		UASSERTEQ(std::string, it->second.data, data);
	env->step(m_step_interval);
}
