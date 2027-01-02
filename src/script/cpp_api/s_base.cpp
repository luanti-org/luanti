// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later
// Copyright (C) 2013 celeron55, Perttu Ahola <celeron55@gmail.com>

#include "common/c_internal.h"
#include "common/c_types.h"
#include "cpp_api/s_base.h"
#include "cpp_api/s_internal.h"
#include "cpp_api/s_security.h"
#include "debug.h"
#include "log.h"
#include "lua_api/l_object.h"
#include "common/c_converter.h"
#include "server/player_sao.h"
#include "filesys.h"
#include "porting.h"
#include "server.h"
#if CHECK_CLIENT_BUILD()
#include "client/client.h"
#include "client/mod_vfs.h"
#include "sscsm/sscsm_environment.h"
#endif

#if BUILD_WITH_TRACY
	#include "tracy/TracyLua.hpp"
#endif

extern "C" {
#include "lualib.h"
#if USE_LUAJIT
	#include "luajit.h"
#else
	#include "bit.h"
#endif
#include "lstrpack.h"
}

#include "script/common/c_content.h"
#include <limits>


class ModNameStorer
{
private:
	lua_State *L;
public:
	ModNameStorer(lua_State *L_, const std::string &mod_name):
		L(L_)
	{
		// Store current mod name in registry
		lua_pushstring(L, mod_name.c_str());
		lua_rawseti(L, LUA_REGISTRYINDEX, CUSTOM_RIDX_CURRENT_MOD_NAME);
	}
	~ModNameStorer()
	{
		// Clear current mod name from registry
		lua_pushnil(L);
		lua_rawseti(L, LUA_REGISTRYINDEX, CUSTOM_RIDX_CURRENT_MOD_NAME);
	}
};

/// @brief like lua_getfield but bypasses metamethods
static void rawgetfield(lua_State *L, int index, std::string_view k)
{
	if (index < 0 && index >= LUA_REGISTRYINDEX)
		index = lua_gettop(L) + index + 1;
	lua_pushlstring(L, k.data(), k.size());
	lua_rawget(L, index);
}

/// @brief like lua_setfield but bypasses metamethods
static void rawsetfield(lua_State *L, int index, std::string_view k)
{
	if (index < 0 && index >= LUA_REGISTRYINDEX)
		index = lua_gettop(L) + index + 1;
	assert(index != lua_gettop(L)); // that's where the value-to-set is
	lua_pushlstring(L, k.data(), k.size());
	lua_insert(L, -2);
	lua_rawset(L, index);
}

// Unique constant, pushed as light userdata. Must be small enough to fit in a pointer.
// By using light userdata, we avoid the need to use the registry,
// and we can be sure that the later table copy preserves reference equality.
static void *const REQUIRE_SENTINEL = reinterpret_cast<void *>(0x10aded);

/*
	ScriptApiBase
*/

ScriptApiBase::ScriptApiBase(ScriptingType type):
		m_type(type)
{
#ifdef SCRIPTAPI_LOCK_DEBUG
	m_lock_recursion_count = 0;
#endif

	// Make sure Lua uses the right locale
	setlocale(LC_NUMERIC, "C");

	m_luastack = luaL_newstate();
	FATAL_ERROR_IF(!m_luastack, "luaL_newstate() failed");

	lua_atpanic(m_luastack, &luaPanic);

	// reserve r-indices for the engine
	for (int i = CUSTOM_RIDX_FIRST; i < CUSTOM_RIDX_LAST; i++) {
		lua_pushlightuserdata(m_luastack, nullptr);
		lua_rawseti(m_luastack, LUA_REGISTRYINDEX, i);
	}

	if (m_type == ScriptingType::Client || m_type == ScriptingType::SSCSM)
		clientOpenLibs(m_luastack);
	else
		luaL_openlibs(m_luastack);

	// Load bit library
	lua_pushcfunction(m_luastack, luaopen_bit);
	lua_pushstring(m_luastack, LUA_BITLIBNAME);
	lua_call(m_luastack, 1, 0);

	// Load string.{pack,unpack,packsize}
	setup_lstrpack(m_luastack);

#if BUILD_WITH_TRACY
	// Load tracy lua bindings
	tracy::LuaRegister(m_luastack);
#endif

	// Make the ScriptApiBase* accessible to ModApiBase
#if INDIRECT_SCRIPTAPI_RIDX
	*(void **)(lua_newuserdata(m_luastack, sizeof(void *))) = this;
#else
	lua_pushlightuserdata(m_luastack, this);
#endif
	lua_rawseti(m_luastack, LUA_REGISTRYINDEX, CUSTOM_RIDX_SCRIPTAPI);

	lua_pushcfunction(m_luastack, script_error_handler);
	lua_rawseti(m_luastack, LUA_REGISTRYINDEX, CUSTOM_RIDX_ERROR_HANDLER);

	// Add a C++ wrapper function to catch exceptions thrown in Lua -> C++ calls
#if USE_LUAJIT
	lua_pushlightuserdata(m_luastack, (void*) script_exception_wrapper);
	luaJIT_setmode(m_luastack, -1, LUAJIT_MODE_WRAPCFUNC | LUAJIT_MODE_ON);
	lua_pop(m_luastack, 1);
#else
	// (This is a custom API from the bundled Lua.)
	lua_atccall(m_luastack, script_exception_wrapper);
#endif

	// Add basic globals

	// "core" table:
	lua_newtable(m_luastack);
	// Populate with some internal functions which will be removed in Lua:
	lua_pushcfunction(m_luastack, [](lua_State *L) -> int {
		lua_rawseti(L, LUA_REGISTRYINDEX, CUSTOM_RIDX_READ_VECTOR);
		return 0;
	});
	lua_setfield(m_luastack, -2, "set_read_vector");
	lua_pushcfunction(m_luastack, [](lua_State *L) -> int {
		lua_rawseti(L, LUA_REGISTRYINDEX, CUSTOM_RIDX_PUSH_VECTOR);
		return 0;
	});
	lua_setfield(m_luastack, -2, "set_push_vector");
	lua_pushcfunction(m_luastack, [](lua_State *L) -> int {
		lua_rawseti(L, LUA_REGISTRYINDEX, CUSTOM_RIDX_READ_VECTOR2);
		return 0;
	});
	lua_setfield(m_luastack, -2, "set_read_vector2");
	lua_pushcfunction(m_luastack, [](lua_State *L) -> int {
		lua_rawseti(L, LUA_REGISTRYINDEX, CUSTOM_RIDX_PUSH_VECTOR2);
		return 0;
	});
	lua_setfield(m_luastack, -2, "set_push_vector2");
	lua_pushcfunction(m_luastack, [](lua_State *L) -> int {
		lua_rawseti(L, LUA_REGISTRYINDEX, CUSTOM_RIDX_READ_NODE);
		return 0;
	});
	lua_setfield(m_luastack, -2, "set_read_node");
	lua_pushcfunction(m_luastack, [](lua_State *L) -> int {
		lua_rawseti(L, LUA_REGISTRYINDEX, CUSTOM_RIDX_PUSH_NODE);
		return 0;
	});
	lua_setfield(m_luastack, -2, "set_push_node");
	lua_pushcfunction(m_luastack, [](lua_State *L) -> int {
		lua_rawseti(L, LUA_REGISTRYINDEX, CUSTOM_RIDX_PUSH_MOVERESULT1);
		return 0;
	});
	lua_setfield(m_luastack, -2, "set_push_moveresult1");
	lua_pushlightuserdata(m_luastack, REQUIRE_SENTINEL);
	lua_setfield(m_luastack, -2, "require_sentinel");
	// Finally, put the table into the global environment:
	lua_setglobal(m_luastack, "core");

	if (m_type == ScriptingType::Client
			|| m_type == ScriptingType::SSCSM)
		lua_pushstring(m_luastack, "/");
	else
		lua_pushstring(m_luastack, DIR_DELIM);
	lua_setglobal(m_luastack, "DIR_DELIM");

	lua_pushstring(m_luastack, porting::getPlatformName());
	lua_setglobal(m_luastack, "PLATFORM");
}

ScriptApiBase::~ScriptApiBase()
{
#ifdef SCRIPTAPI_LOCK_DEBUG
	assert(m_lock_recursion_count == 0);
#endif
	lua_close(m_luastack);
}

std::string ScriptApiBase::getBuiltinLuaPath()
{
	return porting::path_share + DIR_DELIM "builtin";
}

int ScriptApiBase::luaPanic(lua_State *L)
{
	std::string s("LUA PANIC: unprotected error in call to Lua API (");
	s.append(readParam<std::string_view>(L, -1)).append(")");
	FATAL_ERROR(s.c_str());
	// NOTREACHED
	return 0;
}

#if CHECK_CLIENT_BUILD()
void ScriptApiBase::clientOpenLibs(lua_State *L)
{
	static const std::vector<std::pair<std::string, lua_CFunction>> m_libs = {
		{ "", luaopen_base },
		{ LUA_TABLIBNAME,  luaopen_table   },
		{ LUA_OSLIBNAME,   luaopen_os      },
		{ LUA_STRLIBNAME,  luaopen_string  },
		{ LUA_MATHLIBNAME, luaopen_math    },
		{ LUA_DBLIBNAME,   luaopen_debug   },
#if USE_LUAJIT
		{ LUA_JITLIBNAME,  luaopen_jit     },
#endif
	};

	for (const auto &lib : m_libs) {
	    lua_pushcfunction(L, lib.second);
	    lua_pushstring(L, lib.first.c_str());
	    lua_call(L, 1, 0);
	}
}
#endif

#define CHECK(ridx, name) do { \
	lua_rawgeti(L, LUA_REGISTRYINDEX, ridx); \
	FATAL_ERROR_IF(lua_type(L, -1) != LUA_TFUNCTION, "missing " name); \
	lua_pop(L, 1); \
	} while (0)

void ScriptApiBase::checkSetByBuiltin()
{
	lua_State *L = getStack();

	CHECK(CUSTOM_RIDX_READ_VECTOR, "read_vector");
	CHECK(CUSTOM_RIDX_PUSH_VECTOR, "push_vector");
	CHECK(CUSTOM_RIDX_READ_VECTOR2, "read_vector2");
	CHECK(CUSTOM_RIDX_PUSH_VECTOR2, "push_vector2");

	if (getType() == ScriptingType::Server ||
			(getType() == ScriptingType::Async && m_gamedef) ||
			getType() == ScriptingType::Emerge ||
			getType() == ScriptingType::Client ||
			getType() == ScriptingType::SSCSM) {
		CHECK(CUSTOM_RIDX_READ_NODE, "read_node");
		CHECK(CUSTOM_RIDX_PUSH_NODE, "push_node");
	}

	if (getType() == ScriptingType::Server) {
		CHECK(CUSTOM_RIDX_PUSH_MOVERESULT1, "push_moveresult1");
	}
}

#undef CHECK

std::string ScriptApiBase::getCurrentModNameInsecure(lua_State *L)
{
	lua_rawgeti(L, LUA_REGISTRYINDEX, CUSTOM_RIDX_CURRENT_MOD_NAME);
	auto ret = lua_isstring(L, -1) ? readParam<std::string>(L, -1) : "";
	lua_pop(L, 1);
	return ret;
}

static void load_script(lua_State *L, const char *script_path, int nresults)
{
	verbosestream << "Loading and running script from " << script_path << std::endl;

	int error_handler = PUSH_ERROR_HANDLER(L);

	bool ok;
	if (ScriptApiSecurity::isSecure(L)) {
		ok = ScriptApiSecurity::safeLoadFile(L, script_path);
	} else {
		ok = !luaL_loadfile(L, script_path);
	}
	ok = ok && !lua_pcall(L, 0, nresults, error_handler);
	if (!ok) {
		const char *error_msg = lua_tostring(L, -1);
		if (!error_msg)
			error_msg = "(error object is not a string)";
		lua_pop(L, 2); // Pop error message and error handler
		throw ModError(std::string("Failed to load and run script from ") +
				script_path + ":\n" + error_msg);
	}
	lua_remove(L, error_handler);
	// leave the return values from loading the file on the stack
}

void ScriptApiBase::loadMod(const std::string &script_path,
		const std::string &mod_name, bool set_package_loaded)
{
	lua_State *L = getStack();
	StackUnroller unroller(L);
	ModNameStorer mod_name_storer(L, mod_name);

	if (set_package_loaded) {
		lua_getglobal(L, "package");
		lua_getfield(L, -1, "loaded");
		lua_pushlightuserdata(L, REQUIRE_SENTINEL);
		lua_setfield(L, -2, mod_name.c_str());
		lua_pop(L, 2);
	}
	load_script(L, script_path.c_str(), 1);
	if (set_package_loaded) {
		int retval = lua_gettop(L); // script return value = module
		// nil -> true to mark as loaded
		if (lua_isnil(L, -1)) {
			lua_pop(L, 1);
			lua_pushboolean(L, true);
		}
		lua_getglobal(L, "package");
		lua_getfield(L, -1, "loaded");
		lua_pushvalue(L, retval);
		lua_setfield(L, -2, mod_name.c_str());
		lua_pop(L, 2);
	}
}

void ScriptApiBase::loadScript(const std::string &script_path)
{
	load_script(getStack(), script_path.c_str(), 0);
}

#if CHECK_CLIENT_BUILD()
void ScriptApiBase::loadModFromMemory(const std::string &mod_name, std::string init_path)
{
	lua_State *L = getStack();
	ModNameStorer mod_name_storer(L, mod_name);

	sanity_check(m_type == ScriptingType::Client
			|| m_type == ScriptingType::SSCSM);

	if (init_path.empty())
		init_path = mod_name + ":init.lua";
	const std::string chunk_name = "@" + init_path;

	const std::string *contents = getModVFS()->getModFile(init_path);
	if (!contents)
		throw ModError("Mod \"" + mod_name + "\" lacks init.lua");

	verbosestream << "Loading and running script " << chunk_name << std::endl;

	int error_handler = PUSH_ERROR_HANDLER(L);

	bool ok = ScriptApiSecurity::safeLoadFileContent(L, *contents, chunk_name.c_str());
	if (ok)
		ok = !lua_pcall(L, 0, 0, error_handler);
	if (!ok) {
		const char *error_msg = lua_tostring(L, -1);
		if (!error_msg)
			error_msg = "(error object is not a string)";
		lua_pop(L, 2); // Pop error message and error handler
		throw ModError("Failed to load and run mod \"" +
				mod_name + "\":\n" + error_msg);
	}
	lua_pop(L, 1); // Pop error handler
}
#endif

// Push the list of callbacks (a lua table).
// Then push nargs arguments.
// Then call this function, which
// - runs the callbacks
// - replaces the table and arguments with the return value,
//     computed depending on mode
// This function must only be called with scriptlock held (i.e. inside of a
// code block with SCRIPTAPI_PRECHECKHEADER declared)
void ScriptApiBase::runCallbacksRaw(int nargs,
		RunCallbacksMode mode, const char *fxn)
{
#if CHECK_CLIENT_BUILD()
	// Hard fail for bad guarded callbacks
	// Only run callbacks when the scripting environment is loaded
	FATAL_ERROR_IF(m_type == ScriptingType::Client &&
			!getClient()->modsLoaded(), fxn);
#endif

#ifdef SCRIPTAPI_LOCK_DEBUG
	assert(m_lock_recursion_count > 0);
#endif
	lua_State *L = getStack();
	FATAL_ERROR_IF(lua_gettop(L) < nargs + 1, "Not enough arguments");

	// Insert error handler
	PUSH_ERROR_HANDLER(L);
	int error_handler = lua_gettop(L) - nargs - 1;
	lua_insert(L, error_handler);

	// Insert run_callbacks between error handler and table
	lua_getglobal(L, "core");
	lua_getfield(L, -1, "run_callbacks");
	lua_remove(L, -2);
	lua_insert(L, error_handler + 1);

	// Insert mode after table
	lua_pushnumber(L, (int)mode);
	lua_insert(L, error_handler + 3);

	// Stack now looks like this:
	// ... <error handler> <run_callbacks> <table> <mode> <arg#1> <arg#2> ... <arg#n>

	int result = lua_pcall(L, nargs + 2, 1, error_handler);
	if (result != 0)
		scriptError(result, fxn);

	lua_remove(L, error_handler);
}

void ScriptApiBase::realityCheck()
{
	int top = lua_gettop(m_luastack);
	if (top >= 30) {
		stackDump(dstream);
		std::string traceback = script_get_backtrace(m_luastack);
		throw LuaError("Stack is over 30 (reality check)\n" + traceback);
	}
}

void ScriptApiBase::scriptError(int result, const char *fxn)
{
	script_error(getStack(), result, m_last_run_mod.c_str(), fxn);
}

void ScriptApiBase::stackDump(std::ostream &o)
{
	o << "stack: ";
	int top = lua_gettop(m_luastack);
	for (int i = 1; i <= top; i++) {  /* repeat for each level */
		int t = lua_type(m_luastack, i);
		switch (t) {
			case LUA_TSTRING:  /* strings */
				o << "\"" << readParam<std::string_view>(m_luastack, i) << "\"";
				break;
			case LUA_TBOOLEAN:  /* booleans */
				o << (readParam<bool>(m_luastack, i) ? "true" : "false");
				break;
			case LUA_TNUMBER:  /* numbers */ {
				char buf[10];
				porting::mt_snprintf(buf, sizeof(buf), "%lf", lua_tonumber(m_luastack, i));
				o << buf;
				break;
			}
			default:  /* other values */
				o << '(' << lua_typename(m_luastack, t) << ')';
				break;
		}
		o << ' ';
	}
	o << std::endl;
}

void ScriptApiBase::setOriginDirect(const char *origin)
{
	m_last_run_mod = origin ? origin : "??";
}

void ScriptApiBase::setOriginFromTableRaw(int index, const char *fxn)
{
	lua_State *L = getStack();
	m_last_run_mod = lua_istable(L, index) ?
		getstringfield_default(L, index, "mod_origin", "") : "";
}

/*
 * How ObjectRefs are handled in Lua:
 * When an active object is created, an ObjectRef is created on the Lua side
 * and stored in core.object_refs[id] and in core.objects_by_guids[GUID].
 * Methods that require an ObjectRef to a certain object retrieve it from that
 * table instead of creating their own.
 * When an active object is removed, the existing ObjectRef is invalidated
 * using ::set_null() and removed from the core.object_refs and
 * core.object_by_guids tables.
 */
void ScriptApiBase::addObjectReference(ServerActiveObject *cobj)
{
	SCRIPTAPI_PRECHECKHEADER
	assert(getType() == ScriptingType::Server);

	// Create object on stack
	ObjectRef::create(L, cobj); // Puts ObjectRef (as userdata) on stack
	int object = lua_gettop(L);

	// Get core.object_refs table
	lua_getglobal(L, "core");
	int core = lua_gettop(L);

	lua_getfield(L, -1, "object_refs");
	luaL_checktype(L, -1, LUA_TTABLE);
	int objectstable = lua_gettop(L);

	// object_refs[id] = object
	auto id = cobj->getId();
	// `lua_rawseti` takes an `int`. Ensure `object_t` fits entirely.
	// Note: ::digits does not include the sign bit (of `int`).
	static_assert(std::numeric_limits<decltype(id)>::digits <=
		std::numeric_limits<int>::digits,
		"ID type must fit into int argument of lua_rawseti");
	lua_pushvalue(L, object);
	lua_rawseti(L, objectstable, id);

	// Get core.objects_by_guid table
	lua_getfield(L, core, "objects_by_guid");
	luaL_checktype(L, -1, LUA_TTABLE);
	objectstable = lua_gettop(L);

	// if objects_by_guid[guid] ~= nil
	auto guid = cobj->getGUID();
	assert(!guid.empty());
	rawgetfield(L, objectstable, guid);
	if (!lua_isnil(L, -1)) {
		lua_getglobal(L, "tostring");
		lua_insert(L, -2);
		lua_call(L, 1, 1);
		auto s = readParam<std::string_view>(L, -1);
		errorstream << "ScriptApiBase::addObjectReference(): "
			"Found duplicate GUID \"" << guid
			<< "\" while creating object id=" << cobj->getId()
			<< ". previous was \"" << s << "\"" << std::endl;
	}
	lua_pop(L, 1);
	// objects_by_guid[guid] = object
	lua_pushvalue(L, object);
	rawsetfield(L, objectstable, guid);
}

void ScriptApiBase::removeObjectReference(ServerActiveObject *cobj)
{
	SCRIPTAPI_PRECHECKHEADER
	assert(getType() == ScriptingType::Server);

	// Get core.object_refs table
	lua_getglobal(L, "core");
	int core = lua_gettop(L);

	lua_getfield(L, -1, "object_refs");
	luaL_checktype(L, -1, LUA_TTABLE);
	int objectstable = lua_gettop(L);

	// Get object_refs[id]
	lua_rawgeti(L, objectstable, cobj->getId());
	// Set object reference to NULL
	ObjectRef::set_null(L, cobj);
	lua_pop(L, 1); // pop object

	// Set object_refs[id] = nil
	lua_pushnil(L);
	lua_rawseti(L, objectstable, cobj->getId());

	// Get core.objects_by_guid table
	lua_getfield(L, core, "objects_by_guid");
	luaL_checktype(L, -1, LUA_TTABLE);
	objectstable = lua_gettop(L);

	// Set objects_by_guid[guid] = nil
	lua_pushnil(L);
	rawsetfield(L, objectstable, cobj->getGUID());
}

void ScriptApiBase::objectrefGetOrCreate(lua_State *L, ServerActiveObject *cobj)
{
	assert(getType() == ScriptingType::Server);
	if (!cobj) {
		ObjectRef::create(L, nullptr); // dummy reference
	} else if (cobj->getId() == 0) {
		FATAL_ERROR("ScriptApiBase::objectrefGetOrCreate(): "
				"Pushing orphan ObjectRef. Please open a bug report for this.");
	} else {
		push_objectRef(L, cobj->getId());
		if (cobj->isGone())
			warningstream << "ScriptApiBase::objectrefGetOrCreate(): "
					<< "Pushing ObjectRef to removed/deactivated object"
					<< ", this is probably a bug." << std::endl;
	}
}

void ScriptApiBase::pushPlayerHPChangeReason(lua_State *L, const PlayerHPChangeReason &reason)
{
	assert(getType() == ScriptingType::Server);
	if (reason.hasLuaReference())
		lua_rawgeti(L, LUA_REGISTRYINDEX, reason.lua_reference);
	else
		lua_newtable(L);

	lua_getfield(L, -1, "type");
	bool has_type = (bool)lua_isstring(L, -1);
	lua_pop(L, 1);
	if (!has_type) {
		lua_pushstring(L, reason.getTypeAsString().c_str());
		lua_setfield(L, -2, "type");
	}

	lua_pushstring(L, reason.from_mod ? "mod" : "engine");
	lua_setfield(L, -2, "from");

	if (reason.object) {
		objectrefGetOrCreate(L, reason.object);
		lua_setfield(L, -2, "object");
	}
	if (!reason.node.empty()) {
		lua_pushstring(L, reason.node.c_str());
		lua_setfield(L, -2, "node");

		push_v3s16(L, reason.node_pos);
		lua_setfield(L, -2, "node_pos");
	}
}

Server* ScriptApiBase::getServer()
{
	// Since the gamedef is the server it's still possible to retrieve it in
	// e.g. the async environment, but this isn't meant to happen.
	// TODO: still needs work
	//assert(getType() == ScriptingType::Server);
	return dynamic_cast<Server *>(m_gamedef);
}

#if CHECK_CLIENT_BUILD()
Client *ScriptApiBase::getClient()
{
	return dynamic_cast<Client *>(m_gamedef);
}

ModVFS *ScriptApiBase::getModVFS()
{
	if (m_type == ScriptingType::Client)
		return getClient()->getModVFS();
	else if (m_type == ScriptingType::SSCSM)
		return getSSCSMEnv()->getModVFS();
	else
		return nullptr;
}
#endif
