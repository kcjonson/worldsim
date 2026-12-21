// A <cover>'s script (skeleton-figures.md, section 5.16): runs once for a figure lying on the item and writes the
// cloth over it. It is an asset script like any generator: the prelude is loaded, `seed` and math.random are seeded,
// and getFloat / getString read the <cover>'s attributes, which are also the table `params` so a script can refuse
// one it does not know. Unlike a generator's, its state is kept between runs with the script compiled (read again only when the file is
// saved), and each run
// has globals of its own (kEnvironment below), so what one sleeper's run sets is gone before the next.
// A run has a budget: kRunInstructions of the Lua machine and kRunBytes of memory over what the state held when it
// began. Past either the run ends in a script error like any other.
// It reads two more tables, in metres in the sleeper's frame (FigureCover.h):
//   sleeper = { hips = {x, y, z}, neck = {..}, head = {..},
//               parts = { { bone = "thigh", limb = "leg", side = "left", neck = false, from = {..}, to = {..},
//                           sections = { { x = .., y = .., z = .., radius = .., top = .. }, .. } }, .. } }
//   surface = { top = 0.36, outline = { { x = .., y = .. }, .. } }
// and writes through `cloth`, in the order the shapes are drawn:
//   cloth:flat{ points = { {x, y, z}, .. }, color = Color.rgba(..), facing = {x, y, z}, tone = "face", lod = 0 }
//   cloth:loft{ rings = { { {x, y, z}, .. }, .. }, color = Color.rgba(..), lod = 0 }
//   cloth:outline{ points = {..}, closed = false, facing = {..} }
//   cloth:line{ points = {..}, color = Color.rgba(..), width = 0.01, closed = false, lod = 24 }
//   cloth:cut{ points = {..}, facing = {..} }
//   cloth:hide(3)     -- sleeper.parts[3] is not drawn
// A point is a table with x, y, and z.

#include "assets/figure/FigureCover.h"
#include "assets/lua/LuaEngine.h"
#include "assets/lua/LuaTables.h"

#include <cedar/utils/Log.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>

namespace assets {

	namespace {

		using luatables::field;
		using luatables::onlyKeys;
		using luatables::text;

		// A script that writes more than this has run away; a figure's whole mesh holds 65,535 vertices.
		constexpr size_t kMostPoints = 8192;

		// One run's budget. The shipped blanket's run over the settler is about 415,000 instructions and 200 KiB, so a
		// script fifty times its work still fits, and one that loops is ended.
		constexpr int	 kRunInstructions = 20'000'000;
		constexpr size_t kRunBytes = size_t{64} * 1024 * 1024;

		// The count hook of a run: reached once, when the budget is spent. From then every instruction raises, so a
		// script that catches the error in a pcall and loops on is ended at its next instruction outside one.
		void pastBudget(lua_State* state, lua_Debug* /*record*/) {
			lua_sethook(state, &pastBudget, LUA_MASKCOUNT, 1);
			luaL_error(state, "the script ran past its budget of %d instructions a run", kRunInstructions);
		}

		/// A kept state's memory: what it holds, and the most it may. The state's own allocator does the work.
		struct Memory {
			lua_Alloc inner = nullptr;
			void*	  innerData = nullptr;
			size_t	  held = 0;
			size_t	  most = std::numeric_limits<size_t>::max();
		};

		void* boundedAllocate(void* data, void* block, size_t oldSize, size_t newSize) {
			Memory&		 memory = *static_cast<Memory*>(data);
			const size_t before = block != nullptr ? oldSize : 0; // for a new block Lua passes its kind there
			if (newSize > before && newSize - before > memory.most - std::min(memory.held, memory.most)) {
				return nullptr;
			}
			void* moved = memory.inner(memory.innerData, block, oldSize, newSize);
			if (moved != nullptr || newSize == 0) {
				memory.held = memory.held - before + newSize;
			}
			return moved;
		}

		sol::table tableOf(sol::state& lua, glm::vec3 point) {
			return lua.create_table_with("x", point.x, "y", point.y, "z", point.z);
		}

		glm::vec3 pointFrom(const sol::object& entry, const char* what) {
			if (!entry.is<sol::table>()) {
				throw std::runtime_error(std::string("a point of ") + what + " is not a table with x, y, and z");
			}
			const sol::table table = entry.as<sol::table>();
			onlyKeys(table, {"x", "y", "z"}, "a point");
			const glm::vec3 point{field(table, "x"), field(table, "y"), field(table, "z")};
			if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) {
				throw std::runtime_error(std::string("a point of ") + what + " is not a finite number");
			}
			return point;
		}

		// Makes one run's globals. The script's own globals are fields of a table made for the run. What the state
		// holds for every run (the libraries, math, string, the game's types) is read through views that refuse a
		// write, made afresh each run, so a script can neither change a library for the next run nor keep anything
		// in one. `load` would run code against the state's real globals, and collectgarbage is the host's. A __gc or
		// __close metamethod would run after the run that set it, in another sleeper's, so setmetatable refuses both.
		constexpr const char* kEnvironment = R"lua(
local clothMethods = ...
local globals, type, next, error, tostring, setmetatable, getmetatable, rawset, rawget = _G, type, next, error, tostring, setmetatable, getmetatable, rawset, rawget
getmetatable("").__metatable = false
local clothMeta = { __index = clothMethods, __metatable = false }
local withheld = { load = true, collectgarbage = true }
return function(inputs)
	local views = {}
	local function view(original)
		local made = views[original]
		if not made then
			made = setmetatable({}, {
				__index = function(_, key)
					local value = original[key]
					if type(value) == "table" then
						return view(value)
					end
					return value
				end,
				__newindex = function(_, key)
					error("a cover script cannot set '" .. tostring(key) .. "' on what the game and its libraries define", 2)
				end,
				__pairs = function()
					return function(_, key)
						local following, value = next(original, key)
						if type(value) == "table" then
							value = view(value)
						end
						return following, value
					end
				end,
				__len = function()
					return #original
				end,
				__call = function(_, ...)
					return original(...)
				end,
				__metatable = false,
			})
			views[original] = made
		end
		return made
	end
	inputs.cloth = setmetatable({}, clothMeta)
	inputs._G = inputs
	inputs.getmetatable = function(value)
		if type(value) == "table" then
			return getmetatable(value)
		end
	end
	inputs.setmetatable = function(value, meta)
		if type(meta) == "table" and (rawget(meta, "__gc") ~= nil or rawget(meta, "__close") ~= nil) then
			error("a cover script cannot set __gc or __close on a table", 2)
		end
		return setmetatable(value, meta)
	end
	return setmetatable(inputs, {
		__index = function(environment, key)
			if withheld[key] then
				return nil
			end
			local value = globals[key]
			if type(value) == "table" then
				value = view(value)
			end
			if value ~= nil then
				rawset(environment, key, value)
			end
			return value
		end,
		__metatable = false,
	})
end
)lua";

		/// When the file at `path` was last written; the earliest time there is for one that cannot be read.
		std::filesystem::file_time_type writtenAt(const std::filesystem::path& path) {
			std::error_code						  failed;
			const std::filesystem::file_time_type written = std::filesystem::last_write_time(path, failed);
			return failed ? std::filesystem::file_time_type::min() : written;
		}

		struct Writer {
			CoverCloth cloth;
			size_t	   partCount = 0;
			size_t	   points = 0;

			std::vector<glm::vec3> pointsOf(const sol::table& table, const char* key, const char* what, size_t least) {
				const sol::optional<sol::table> list = table[key];
				if (!list.has_value()) {
					throw std::runtime_error(std::string(what) + " needs " + key);
				}
				return pointsIn(*list, what, least);
			}

			std::vector<glm::vec3> pointsIn(const sol::table& list, const char* what, size_t least) {
				std::vector<glm::vec3> out;
				for (size_t index = 1; index <= list.size(); ++index) {
					out.push_back(pointFrom(list[index], what));
				}
				if (out.size() < least) {
					throw std::runtime_error(std::string(what) + " needs " + std::to_string(least) + " points or more");
				}
				points += out.size();
				if (points > kMostPoints) {
					throw std::runtime_error("the cloth has more than " + std::to_string(kMostPoints) + " points");
				}
				return out;
			}

			static cedar::Color colorOf(const sol::table& table, const char* what) {
				const sol::optional<cedar::Color> color = table["color"];
				if (!color.has_value()) {
					throw std::runtime_error(std::string(what) + " needs color, a Color (Color.rgba)");
				}
				return *color;
			}

			static std::optional<glm::vec3> facingOf(const sol::table& table, const char* what) {
				const sol::object facing = table["facing"];
				if (facing.get_type() == sol::type::lua_nil) {
					return std::nullopt;
				}
				const glm::vec3 way = pointFrom(facing, what);
				const float		length = std::sqrt(way.x * way.x + way.y * way.y + way.z * way.z);
				if (length < 1.0e-6F) {
					throw std::runtime_error(std::string("the facing of ") + what + " has no length");
				}
				return way / length;
			}

			static float lodOf(const sol::table& table) {
				const float lod = field(table, "lod", 0.0F);
				if (!(lod >= 0.0F)) {
					throw std::runtime_error("lod is a density, 0 or more");
				}
				return lod;
			}
		};

		/// One run's inputs: the tables a script reads, made afresh so a script that writes to one changes its own run's.
		sol::table inputsOf(
			sol::state&					  lua,
			const std::vector<glm::vec2>& surface,
			const GeneratorParams&		  given,
			const CoverSleeper&			  sleeper,
			uint32_t					  seed
		) {
			sol::table parts = lua.create_table();
			for (const CoverPart& part : sleeper.parts) {
				sol::table sections = lua.create_table();
				for (const CoverSection& section : part.sections) {
					sections.add(lua.create_table_with(
						"x", section.centre.x, "y", section.centre.y, "z", section.centre.z, "radius", section.radius, "top", section.top
					));
				}
				sol::table entry = lua.create_table_with(
					"bone", part.bone, "neck", part.neck, "from", tableOf(lua, part.from), "to", tableOf(lua, part.to), "sections", sections
				);
				if (!part.limb.empty()) {
					entry["limb"] = part.limb;
					entry["side"] = part.side;
				}
				parts.add(entry);
			}
			sol::table outline = lua.create_table();
			for (const glm::vec2 point : surface) {
				outline.add(lua.create_table_with("x", point.x, "y", point.y));
			}
			sol::table params = lua.create_table();
			for (const auto& [name, value] : given.sorted()) {
				params[name] = value;
			}
			return lua.create_table_with(
				"seed",
				seed,
				"sleeper",
				lua.create_table_with(
					"hips",
					tableOf(lua, sleeper.hips),
					"neck",
					tableOf(lua, sleeper.neck),
					"head",
					tableOf(lua, sleeper.head),
					"parts",
					parts
				),
				"surface",
				lua.create_table_with("top", sleeper.restTop, "outline", outline),
				"params",
				params
			);
		}

		/// The functions of `cloth`. Each writes through `writer`, which points at the run's while a script runs.
		sol::table clothMethods(sol::state& lua, Writer& writer) {
			sol::table cloth = lua.create_table();
			cloth.set_function("flat", [&writer](const sol::table&, const sol::table& table) {
				onlyKeys(table, {"points", "color", "facing", "tone", "lod"}, "cloth:flat");
				CoverShape shape{.kind = CoverShapeKind::Flat};
				shape.points = writer.pointsOf(table, "points", "cloth:flat", 3);
				shape.color = Writer::colorOf(table, "cloth:flat");
				shape.facing = Writer::facingOf(table, "cloth:flat");
				shape.lod = Writer::lodOf(table);
				if (const std::string tone = text(table, "tone"); tone == "face") {
					if (!shape.facing.has_value()) {
						throw std::runtime_error("cloth:flat tone = \"face\" needs facing");
					}
					shape.faceToned = true;
				} else if (!tone.empty()) {
					throw std::runtime_error("cloth:flat tone is \"face\" or left out, not '" + tone + "'");
				}
				writer.cloth.shapes.push_back(std::move(shape));
			});
			cloth.set_function("loft", [&writer](const sol::table&, const sol::table& table) {
				onlyKeys(table, {"rings", "color", "lod"}, "cloth:loft");
				CoverShape						shape{.kind = CoverShapeKind::Loft};
				const sol::optional<sol::table> rings = table["rings"];
				if (!rings.has_value() || rings->size() < 2) {
					throw std::runtime_error("cloth:loft needs rings, two or more");
				}
				for (size_t index = 1; index <= rings->size(); ++index) {
					const sol::object ring = (*rings)[index];
					if (!ring.is<sol::table>()) {
						throw std::runtime_error("a ring of cloth:loft is not a list of points");
					}
					shape.rings.push_back(writer.pointsIn(ring.as<sol::table>(), "a ring of cloth:loft", 2));
				}
				shape.color = Writer::colorOf(table, "cloth:loft");
				shape.lod = Writer::lodOf(table);
				writer.cloth.shapes.push_back(std::move(shape));
			});
			cloth.set_function("outline", [&writer](const sol::table&, const sol::table& table) {
				onlyKeys(table, {"points", "closed", "facing"}, "cloth:outline");
				CoverShape shape{.kind = CoverShapeKind::Outline};
				shape.points = writer.pointsOf(table, "points", "cloth:outline", 2);
				shape.closed = table.get_or("closed", false);
				shape.facing = Writer::facingOf(table, "cloth:outline");
				writer.cloth.shapes.push_back(std::move(shape));
			});
			cloth.set_function("line", [&writer](const sol::table&, const sol::table& table) {
				onlyKeys(table, {"points", "color", "width", "closed", "lod"}, "cloth:line");
				CoverShape shape{.kind = CoverShapeKind::Line};
				shape.points = writer.pointsOf(table, "points", "cloth:line", 2);
				shape.color = Writer::colorOf(table, "cloth:line");
				shape.closed = table.get_or("closed", false);
				shape.widthMeters = field(table, "width");
				if (!(shape.widthMeters > 0.0F) || !std::isfinite(shape.widthMeters)) {
					throw std::runtime_error("cloth:line width is metres, more than 0");
				}
				shape.lod = Writer::lodOf(table);
				writer.cloth.shapes.push_back(std::move(shape));
			});
			cloth.set_function("cut", [&writer](const sol::table&, const sol::table& table) {
				onlyKeys(table, {"points", "facing"}, "cloth:cut");
				CoverShape shape{.kind = CoverShapeKind::Cut};
				shape.points = writer.pointsOf(table, "points", "cloth:cut", 3);
				shape.facing = Writer::facingOf(table, "cloth:cut");
				writer.cloth.shapes.push_back(std::move(shape));
			});
			cloth.set_function("hide", [&writer](const sol::table&, double part) {
				if (!(part >= 1.0) || part > static_cast<double>(writer.partCount) || part != std::floor(part)) {
					throw std::runtime_error("cloth:hide takes a part's number in sleeper.parts, 1 to " + std::to_string(writer.partCount));
				}
				writer.cloth.hides.push_back(static_cast<size_t>(part) - 1);
			});
			return cloth;
		}

	} // namespace

	struct CoverScript::Kept {
		UseCover						cover;
		std::filesystem::file_time_type written; ///< the file's time when it was read
		Writer							writer;
		Memory							memory;
		std::string						error; ///< why it cannot run: the prelude's failure, or the file's
		// The state closes before anything above goes, since closing it runs what finalizers it holds, and after the
		// two functions below, which live in it.
		LuaEngine				engine;
		sol::protected_function script;		 ///< the compiled file
		sol::protected_function environment; ///< kEnvironment's function: a run's inputs to its globals

		explicit Kept(const UseCover& from)
			: cover(from),
			  written(writtenAt(from.script)) {
			const std::string path = cover.script.string();
			if (!engine.initialize(cover.preludeDir)) {
				error = engine.getLastError();
				return;
			}
			lua_State* state = engine.state().lua_state();
			memory.inner = lua_getallocf(state, &memory.innerData);
			memory.held = static_cast<size_t>(lua_gc(state, LUA_GCCOUNT)) * 1024 + static_cast<size_t>(lua_gc(state, LUA_GCCOUNTB));
			lua_setallocf(state, &boundedAllocate, &memory);
			engine.bindParams(cover.params);
			if (!engine.runPrelude()) {
				error = engine.getLastError();
				return;
			}
			std::ifstream file(cover.script);
			if (!file.is_open()) {
				error = "Failed to open script: " + path;
				LOG_ERROR(Engine, "%s", error.c_str());
				return;
			}
			std::stringstream source;
			source << file.rdbuf();
			sol::state&		 lua = engine.state();
			sol::load_result compiled = lua.load(source.str(), "@" + path);
			if (!compiled.valid()) {
				const sol::error failure = compiled;
				error = std::string("Script execution failed: ") + failure.what();
				LOG_ERROR(Engine, "%s", error.c_str());
				return;
			}
			script = compiled.get<sol::protected_function>();
			const sol::protected_function made = lua.load(kEnvironment, "=cover environment").get<sol::protected_function>();
			environment = made(clothMethods(lua, writer)).get<sol::protected_function>();
		}
	};

	CoverScript::CoverScript(const UseCover& cover)
		: kept(std::make_unique<Kept>(cover)) {}

	CoverScript::~CoverScript() = default;
	CoverScript::CoverScript(CoverScript&&) noexcept = default;
	CoverScript& CoverScript::operator=(CoverScript&&) noexcept = default;

	CoverSpread CoverScript::spread(const CoverSleeper& sleeper, uint32_t seed) {
		// A script saved since it was read is readied again, so an edit shows the next time someone lies down.
		if (writtenAt(kept->cover.script) != kept->written) {
			kept = std::make_unique<Kept>(UseCover{kept->cover});
		}
		CoverSpread spread;
		if (!kept->error.empty()) {
			spread.error = kept->error;
			return spread;
		}
		sol::state& lua = kept->engine.state();
		kept->writer = Writer{.cloth = {}, .partCount = sleeper.parts.size()};
		// The libraries read the seed as the state's own global; math.random's draws follow from it alone.
		lua["seed"] = seed;
		LuaEngine::seedRandom(lua, seed);
		kept->memory.most = kept->memory.held + kRunBytes;
		lua_sethook(lua.lua_state(), &pastBudget, LUA_MASKCOUNT, kRunInstructions);
		try {
			const sol::table globals = kept->environment(inputsOf(lua, kept->cover.outline, kept->cover.params, sleeper, seed));
			// A compiled file's one upvalue is its globals.
			kept->script.push();
			globals.push();
			if (lua_setupvalue(lua.lua_state(), -2, 1) == nullptr) {
				lua_pop(lua.lua_state(), 1);
			}
			lua_pop(lua.lua_state(), 1);
			const sol::protected_function_result result = kept->script();
			if (result.status() == sol::call_status::memory) {
				spread.error = "Script execution failed: the script held more than its budget of " + std::to_string(kRunBytes / (1024 * 1024)) +
							   " MiB a run";
			} else if (!result.valid()) {
				const sol::error failure = result;
				spread.error = std::string("Script execution failed: ") + failure.what();
			}
		} catch (const std::exception& failure) {
			spread.error = std::string("Script execution failed: ") + failure.what();
		}
		lua_sethook(lua.lua_state(), nullptr, 0, 0);
		kept->memory.most = std::numeric_limits<size_t>::max();
		if (spread.error.empty()) {
			spread.cloth = std::move(kept->writer.cloth);
		} else {
			LOG_ERROR(Engine, "%s", spread.error.c_str());
		}
		kept->writer = {};
		return spread;
	}

} // namespace assets
