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
	void testActivationStaticData(ServerEnvironment *env);
	void testStaticToFalse(ServerEnvironment *env);
	void testStaticToTrue(ServerEnvironment *env);
	void testShutdown(ServerEnvironment *env);
	void testUpdateStaticData(ServerEnvironment *env);
	void testDistanceResave(ServerEnvironment *env);
	void testStaticDataDestinationFull(ServerEnvironment *env);
	void testInvalidStaticDataUpdate(ServerEnvironment *env);
	void testUpdateBeforeDeactivate(ServerEnvironment *env);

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
	on_activate = function(self)
		test_object = self.object
		self.save_calls = 0
		self.value = "initial snapshot"
		assert(self.object:update_staticdata())
	end,
	get_staticdata = function(self)
		self.save_calls = self.save_calls + 1
		if self.request_again then
			self.request_again = false
			assert(self.object:update_staticdata())
		end
		if self.disable_on_save then
			self.object:set_properties({static_save = false})
		end
		if self.remove_on_save then
			self.object:remove()
		end
		return self.value
	end,
})
local activation_def = {
	on_activate = function(self, mode)
		self.value = mode .. " refreshed"
		if mode == "remove" then
			self.object:remove()
		elseif mode == "disable" then
			self.object:set_properties({static_save = false})
		else
			if mode == "enable" then
				self.object:set_properties({static_save = true})
			end
			assert(self.object:update_staticdata())
		end
	end,
	get_staticdata = function(self)
		assert(self.object:is_valid())
		assert(self.object:get_properties().static_save)
		return self.value
	end,
}
core.register_entity(":test:activation_static", table.copy(activation_def))
activation_def.initial_properties = {static_save = false}
core.register_entity(":test:activation_non_static", activation_def)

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
	try {
		auto script = server.getScriptIface();
		script->loadBuiltin();
		script->loadMod(helper_lua, BUILTIN_MOD_NAME);
	} catch (ModError &e) {
		rawstream << e.what() << std::endl;
		num_tests_failed = 1;
		return;
	}

	// unfortunately we have to create a lot since a DummyMap doesn't cut it.
	// TODO: best to factor entity mgmt out of ServerEnvironment, also
	//       EmergeManager should become mockable
	MetricsBackend mb;
	EmergeManager emerge(&server, &mb);
	auto map = std::make_unique<ServerMap>(server.getWorldPath(), gamedef, &emerge, &mb);
	ServerEnvironment env(std::move(map), &server, &mb);
	server.getScriptIface()->initializeEnvironment(&env);
	env.loadMeta();

	m_step_interval = std::max(
		g_settings->getFloat("active_block_mgmt_interval"), 0.5f) + 0.1f;

	TEST(testStaticSave, &env);
	TEST(testNotSaved, &env);
	TEST(testActivate, &env);
	TEST(testActivationStaticData, &env);
	TEST(testStaticToFalse, &env);
	TEST(testStaticToTrue, &env);
	TEST(testUpdateStaticData, &env);
	TEST(testDistanceResave, &env);
	TEST(testStaticDataDestinationFull, &env);
	TEST(testInvalidStaticDataUpdate, &env);
	TEST(testUpdateBeforeDeactivate, &env);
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

void TestSAO::testUpdateStaticData(ServerEnvironment *env)
{
	auto &map = env->getServerMap();
	auto *obj = add_entity(env, v3f(1100 * BS, 0, 0), "test:save_request");
	UASSERT(obj);
	const u16 id = obj->getId();
	const v3s16 old_pos = obj->m_static_block;
	auto *old_block = map.getBlockNoCreateNoEx(old_pos);
	old_block->resetModified();
	runLua(env, R"(
		local self = test_object:get_luaentity()
		assert(self.save_calls == 1)
		self.value = "stationary snapshot"
		assert(test_object:update_staticdata())
		assert(self.save_calls == 2)
		assert(test_object:update_staticdata())
		assert(self.save_calls == 3) -- every call runs synchronously
		self.request_again = true -- deliberate, bounded recursion
		assert(test_object:update_staticdata())
		assert(self.save_calls == 5)
	)");
	UASSERT(old_block->m_static_objects.getAllActives().at(id).data.find(
			"stationary snapshot") != std::string::npos);
	UASSERT(old_block->getModified() >= MOD_STATE_WRITE_NEEDED);
	obj->setPos(v3f(1120 * BS, 0, 0));
	const v3s16 new_pos = getNodeBlockPos(floatToInt(obj->getBasePosition(), BS));
	runLua(env, R"(
		test_object:get_luaentity().value = "updated snapshot"
		assert(test_object:update_staticdata())
		assert(test_object:get_luaentity().save_calls == 6)
	)");
	UASSERT(!obj->isGone());
	UASSERTEQ(v3s16, obj->m_static_block, new_pos);
	UASSERTEQ(size_t, old_block->m_static_objects.getActiveSize(), 0);
	auto *block = map.getBlockNoCreateNoEx(new_pos);
	const auto snapshot = block->m_static_objects.getAllActives().at(id);
	UASSERT(snapshot.data.find("updated snapshot") != std::string::npos);
	UASSERT(block->getModified() >= MOD_STATE_WRITE_NEEDED);
	UASSERT(old_block->getModified() >= MOD_STATE_WRITE_NEEDED);
	env->step(0.0f);
	runLua(env, "assert(test_object:get_luaentity().save_calls == 6)");

	// The normal map save writes the refreshed snapshot while the object is
	// still active. Remove it in memory and reload to verify database contents.
	map.save(MOD_STATE_WRITE_NEEDED);
	UASSERTEQ(u32, block->getModified(), MOD_STATE_CLEAN);
	obj->markForRemoval();
	env->step(m_step_interval);
	block = map.loadBlock(new_pos);
	UASSERT(block);
	UASSERTEQ(size_t, block->m_static_objects.getStoredSize(), 1);
	UASSERTEQ(std::string, block->m_static_objects.getAllStored().front().data, snapshot.data);
	old_block = map.loadBlock(old_pos);
	UASSERTEQ(size_t, old_block->m_static_objects.size(), 0);
	block->m_static_objects.clear();
}

void TestSAO::testDistanceResave(ServerEnvironment *env)
{
	auto *obj = add_entity(env, v3f(1500 * BS, 0, 0), "test:save_request");
	UASSERT(obj);
	const u16 id = obj->getId();
	auto *old_block = env->getMap().getBlockNoCreateNoEx(obj->m_static_block);
	obj->setPos(v3f(1600 * BS, 0, 0));
	const auto pos = getNodeBlockPos(floatToInt(obj->getBasePosition(), BS));
	env->getMap().emergeBlock(pos);
	env->getForceloadedBlocks()->insert(pos);
	runLua(env, "test_object:get_luaentity().value = 'distance snapshot'");
	env->step(m_step_interval);
	UASSERT(!obj->isGone());
	UASSERTEQ(v3s16, obj->m_static_block, pos);
	UASSERTEQ(size_t, old_block->m_static_objects.getActiveSize(), 0);
	auto *block = env->getMap().getBlockNoCreateNoEx(pos);
	UASSERT(block->m_static_objects.getAllActives().at(id).data.find(
			"distance snapshot") != std::string::npos);
	// Automatic resaves still leave database writes to the normal save cycle.
	UASSERT(block->getModified() != MOD_STATE_CLEAN);
	// Automatic resaving retains its existing delete-before-save behavior.
	env->forceActivateBlock(old_block);
	env->getForceloadedBlocks()->insert(old_block->getPos());
	const auto snapshot = block->m_static_objects.getAllActives().at(id);
	const size_t limit = std::max<u16>(256, g_settings->getU16("max_objects_per_block"));
	for (size_t i = 0; i < limit; ++i)
		old_block->m_static_objects.pushStored(snapshot);
	obj->setPos(v3f(1500 * BS, 0, 0));
	env->step(m_step_interval);
	UASSERT(!obj->isGone());
	UASSERT(!obj->m_static_exists);
	UASSERTEQ(size_t, block->m_static_objects.getActiveSize(), 0);
	old_block->m_static_objects.clearStored();
	env->getForceloadedBlocks()->erase(old_block->getPos());
	env->getForceloadedBlocks()->erase(pos);
	obj->markForRemoval();
	env->step(m_step_interval);
}

void TestSAO::testStaticDataDestinationFull(ServerEnvironment *env)
{
	for (bool move : {false, true}) {
		auto *obj = add_entity(env, v3f(3100 * BS, 0, 0), "test:save_request");
		UASSERT(obj);
		const u16 id = obj->getId();
		const auto old_pos = obj->m_static_block;
		auto *old_block = env->getMap().getBlockNoCreateNoEx(old_pos);
		const auto initial = old_block->m_static_objects.getAllActives().at(id);
		old_block->resetModified();
		if (move)
			obj->setPos(v3f(3200 * BS, 0, 0));
		const auto pos = getNodeBlockPos(floatToInt(obj->getBasePosition(), BS));
		auto *block = env->getMap().emergeBlock(pos);
		const size_t limit = std::max<u16>(256, g_settings->getU16("max_objects_per_block"));
		for (size_t i = 0; i < limit; ++i)
			block->m_static_objects.pushStored(initial);
		UASSERT(!block->canSaveStaticObject());
		runLua(env, R"(
			test_object:get_luaentity().value = "replacement snapshot"
			assert(not test_object:update_staticdata())
		)");
		UASSERT(obj->m_static_exists);
		UASSERTEQ(v3s16, obj->m_static_block, old_pos);
		UASSERTEQ(std::string,
				old_block->m_static_objects.getAllActives().at(id).data, initial.data);
		UASSERTEQ(u32, old_block->getModified(), MOD_STATE_CLEAN);
		if (move)
			UASSERTEQ(size_t, block->m_static_objects.getActiveSize(), 0);

		block->m_static_objects.clearStored();
		runLua(env, "assert(test_object:update_staticdata())");
		UASSERTEQ(v3s16, obj->m_static_block, pos);
		UASSERT(block->m_static_objects.getAllActives().at(id).data.find(
				"replacement snapshot") != std::string::npos);
		UASSERT(block->getModified() >= MOD_STATE_WRITE_NEEDED);
		obj->markForRemoval();
		env->step(m_step_interval);
	}
}

void TestSAO::testInvalidStaticDataUpdate(ServerEnvironment *env)
{
	UASSERT(!env->updateStaticData(nullptr));
	auto *obj = add_entity(env, v3f(1140 * BS, 0, 0), "test:save_request");
	UASSERT(obj);
	const auto pos = obj->m_static_block;
	auto &map = env->getServerMap();
	map.save(MOD_STATE_WRITE_NEEDED);
	runLua(env, R"(
		assert(test_object:update_staticdata())
		test_object:set_pos({x = 1172, y = 0, z = 0})
		test_object:set_properties({static_save = false})
		assert(test_object:update_staticdata())
		assert(test_object:update_staticdata()) -- already absent
	)");
	UASSERT(!obj->m_static_exists);
	UASSERT(!obj->isGone());
	auto *previous_block = map.getBlockNoCreateNoEx(pos);
	UASSERTEQ(size_t, previous_block->m_static_objects.size(), 0);
	UASSERT(previous_block->getModified() >= MOD_STATE_WRITE_NEEDED);
	map.save(MOD_STATE_WRITE_NEEDED);
	UASSERTEQ(size_t, map.loadBlock(pos)->m_static_objects.size(), 0);
	obj->setPos(v3f(1140 * BS, 0, 0));
	runLua(env, R"(
		assert(test_object:get_luaentity().save_calls == 2)
		test_object:set_properties({static_save = true})
		assert(test_object:update_staticdata())
		test_object:get_luaentity().disable_on_save = true
		assert(test_object:update_staticdata())
		assert(test_object:get_luaentity().save_calls == 4)
	)");
	UASSERT(!obj->m_static_exists);
	UASSERTEQ(size_t, previous_block->m_static_objects.size(), 0);
	runLua(env, R"(
		test_object:remove()
		assert(not test_object:update_staticdata())
	)");
	env->step(m_step_interval);

	obj = add_entity(env, v3f(1160 * BS, 0, 0), "test:save_request");
	UASSERT(obj);
	auto *block = env->getMap().getBlockNoCreateNoEx(obj->m_static_block);
	runLua(env, R"(
		test_object:get_luaentity().remove_on_save = true
		assert(not test_object:update_staticdata())
	)");
	env->step(0.0f);
	UASSERT(obj->isPendingRemoval());
	// A callback that removes the entity must not install a fresh snapshot.
	UASSERT(block->getModified() != MOD_STATE_CLEAN);
	env->step(m_step_interval);
}

void TestSAO::testUpdateBeforeDeactivate(ServerEnvironment *env)
{
	auto *obj = add_entity(env, v3f(1180 * BS, 0, 0), "test:save_request");
	UASSERT(obj);
	const auto pos = obj->m_static_block;
	runLua(env, R"(
		test_object:get_luaentity().value = "deactivated snapshot"
		assert(test_object:update_staticdata())
	)");
	env->step(m_step_interval);
	auto *block = env->getMap().getBlockNoCreateNoEx(pos);
	UASSERT(block);
	UASSERTEQ(size_t, block->m_static_objects.getStoredSize(), 1);
	UASSERT(block->m_static_objects.getAllStored().front().data.find(
			"deactivated snapshot") != std::string::npos);
	UASSERT(block->getModified() >= MOD_STATE_WRITE_NEEDED);
	block->m_static_objects.clear();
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
		auto obj = std::make_unique<LuaEntitySAO>(env, testpos, "test:static", "");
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

	// let the object be deactivated, it causes a warning when we unload
	// MapBlocks in further tests otherwise
	// FIXME: figure out if this is a bug that needs to be fixed
	env->step(m_step_interval);
}

void TestSAO::testActivationStaticData(ServerEnvironment *env)
{
	int x = 2000;
	for (bool stored : {false, true}) {
		for (const std::string mode : {"update", "remove", "disable", "enable"}) {
			const v3f pos(x * BS, 0, 0);
			x += 100;
			const auto blockpos = getNodeBlockPos(floatToInt(pos, BS));
			auto *block = env->getMap().emergeBlock(blockpos);
			const char *name = mode == "enable" ?
					"test:activation_non_static" : "test:activation_static";
			auto object = std::make_unique<LuaEntitySAO>(env, pos, name, mode);
			ServerActiveObject *obj;
			u16 id;
			if (stored) {
				block->m_static_objects.insert(0, StaticObject(object.get(), pos));
				env->forceActivateBlock(block);
				id = assert_active_in_block(block);
				obj = env->getActiveObject(id);
			} else {
				id = env->addActiveObject(std::move(object));
				obj = env->getActiveObject(id);
			}
			UASSERT(obj);
			if (mode == "remove" || mode == "disable") {
				// Loaded snapshots remain tracked for cleanup; spawning must not
				// create a snapshot after removal or disabling static saving.
				UASSERTEQ(bool, obj->m_static_exists, stored);
				UASSERTEQ(size_t, block->m_static_objects.getActiveSize(), stored ? 1 : 0);
				UASSERTEQ(bool, obj->isPendingRemoval(), mode == "remove");
				if (mode == "disable")
					UASSERT(!obj->isStaticAllowed());
			} else {
				UASSERT(obj->m_static_exists);
				assert_active_in_block(block, id);
				UASSERT(block->m_static_objects.getAllActives().at(id).data.find(
						mode + " refreshed") != std::string::npos);
			}
			obj->markForRemoval();
			env->step(m_step_interval);
			UASSERT(!env->getActiveObject(id));
			UASSERTEQ(size_t, block->m_static_objects.size(), 0);
		}
	}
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
