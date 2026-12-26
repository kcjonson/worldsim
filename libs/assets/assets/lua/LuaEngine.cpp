// Lua Engine Implementation
// Initializes sol2 Lua state and registers asset generation API bindings.

#include "assets/NamedFiles.h"
#include "assets/lua/LuaEngine.h"
#include "assets/lua/ScriptState.h"

#include <cedar/graphics/Color.h>
#include <cedar/math/Types.h>
#include <random/HashNoise.h>
#include <cedar/utils/Log.h>

#include <cmath>
#include <algorithm>
#include <cstdint>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <type_traits>

namespace assets {

	namespace {

		// foundation::gradientNoise2 with its lattice wrapped every `period` cells on both axes, so
		// the field repeats exactly every `period` units of x and y. In cells 0 to period - 2, where
		// no corner index changes, it equals gradientNoise2 bit for bit (same hash, gradients, fade).
		float periodicGradientNoise2(float x, float y, int32_t period, uint32_t seed) {
			int32_t ix = static_cast<int32_t>(x);
			if (static_cast<float>(ix) > x) {
				--ix;
			}
			int32_t iy = static_cast<int32_t>(y);
			if (static_cast<float>(iy) > y) {
				--iy;
			}

			const float fx = x - static_cast<float>(ix);
			const float fy = y - static_cast<float>(iy);
			const float ux = foundation::detail::quintic(fx);
			const float uy = foundation::detail::quintic(fy);

			// The remainder first, then period only when it's negative: i % period + period overflows int32 for periods near its max.
			const auto wrap = [period](int32_t i) {
				const int32_t r = i % period;
				return r < 0 ? r + period : r;
			};
			const int32_t x0 = wrap(ix);
			const int32_t x1 = wrap(ix + 1);
			const int32_t y0 = wrap(iy);
			const int32_t y1 = wrap(iy + 1);

			const auto corner = [seed](int32_t cx, int32_t cy, float dx, float dy) {
				float gx{}, gy{}, gz{};
				foundation::detail::gradient(foundation::hash3(cx, cy, 0, seed), gx, gy, gz);
				return gx * dx + gy * dy;
			};
			const float g00 = corner(x0, y0, fx, fy);
			const float g10 = corner(x1, y0, fx - 1.0F, fy);
			const float g01 = corner(x0, y1, fx, fy - 1.0F);
			const float g11 = corner(x1, y1, fx - 1.0F, fy - 1.0F);

			const float top	   = foundation::detail::lerp(g00, g10, ux);
			const float bottom = foundation::detail::lerp(g01, g11, ux);
			return foundation::detail::lerp(top, bottom, uy);
		}

		// Lua numbers reach us as doubles; a seed is whatever integer they hold, wrapped to 32 bits.
		uint32_t toSeed(double seed) {
			return static_cast<uint32_t>(static_cast<int64_t>(seed));
		}

		// How far a periodicNoise2 period may sit off a whole number: P / F in floating point lands a hair
		// off one (2.1 / 0.7 is 3.0000000000000004).
		constexpr double kPeriodTolerance = 1e-6;

		// The farthest from the origin a script may draw or collide, in metres. The tessellator's arithmetic overflows on
		// corners near a float's largest, and it has no guard against one that isn't finite.
		constexpr float kFarthestMeters = 1.0e6F;

		void checkMeters(const char* call, std::initializer_list<float> values) {
			for (const float value : values) {
				if (!(std::abs(value) <= kFarthestMeters)) { // a NaN too
					throw std::invalid_argument(std::string(call) + ": a number must be finite and within 1,000,000 m of 0");
				}
			}
		}

		// Lua runs no finalizer in the collection it makes when memory runs out, so an object with one outlives it. These have
		// nothing to destroy: without sol's destructor they are freed like a table. Before the first is made, since Lua looks
		// for the finalizer then.
		template <typename Value>
		void dropFinalizer(sol::state& lua) {
			static_assert(std::is_trivially_destructible_v<Value>);
			lua.registry().get<sol::table>(sol::usertype_traits<Value>::metatable()).raw_set("__gc", sol::lua_nil);
		}

	} // namespace

	LuaEngine::LuaEngine() = default;
	LuaEngine::~LuaEngine() = default;

	LuaEngine::LuaEngine(LuaEngine&&) noexcept = default;
	LuaEngine& LuaEngine::operator=(LuaEngine&&) noexcept = default;

	PreludeFiles LuaEngine::preludeFiles(const std::filesystem::path& dir) {
		namespace fs = std::filesystem;
		PreludeFiles	result;
		std::error_code ec;
		const auto		fail = [&result, &dir, &ec](const char* what) {
			   result.files.clear();
			   result.error = std::string("Failed to ") + what + " prelude folder " + dir.string() + ": " + ec.message();
			   return result;
		};
		if (dir.empty()) {
			return result;
		}
		const fs::file_status status = fs::status(dir, ec);
		// MSVC reports a missing path through ec as well as file_type::not_found; libstdc++ and libc++ only the type.
		if (status.type() == fs::file_type::not_found || ec == std::errc::no_such_file_or_directory) {
			return result;
		}
		if (ec) {
			return fail("check");
		}
		if (status.type() != fs::file_type::directory) {
			result.error = "Prelude path is not a folder: " + dir.string();
			return result;
		}
		fs::directory_iterator it(dir, ec);
		if (ec) {
			return fail("open");
		}
		for (; it != fs::directory_iterator(); it.increment(ec)) {
			if (ec) {
				break;
			}
			const bool regular = it->is_regular_file(ec);
			if (ec) {
				break;
			}
			if (regular && it->path().extension() == ".lua") {
				if (!systemEncodes(it->path())) {
					result.files.clear();
					result.error = "A script in the prelude folder " + dir.string() + " " + kUnencodableName;
					return result;
				}
				result.files.push_back(it->path());
			}
		}
		if (ec) {
			return fail("read");
		}
		std::sort(result.files.begin(), result.files.end(), [](const fs::path& a, const fs::path& b) { return a.filename() < b.filename(); });
		return result;
	}

	bool LuaEngine::initialize(std::filesystem::path preludeDir) {
		if (m_initialized) {
			return true;
		}
		m_preludeDir = std::move(preludeDir);

		try {
			m_script = std::make_unique<ScriptState>();
			registerBindings();

			m_initialized = true;
			LOG_INFO(Engine, "Lua scripting engine initialized");
			return true;

		} catch (const sol::error& e) {
			m_lastError = std::string("Lua initialization failed: ") + e.what();
			LOG_ERROR(Engine, "%s", m_lastError.c_str());
			return false;
		}
	}

	void LuaEngine::registerBindings() {
		using namespace cedar;
		sol::state&		   lua = m_script->lua();
		ScriptState* const script = m_script.get(); // the bindings that hold it live in its own state

		// What an object answers for a key it has no binding for. sol's own answer is the field of its metatable, and
		// __gc there is the C++ destructor, for a script to call a second time.
		const lua_CFunction nothing = [](lua_State* state) {
			lua_pushnil(state);
			return 1;
		};

		// Register Vec2 type
		// NOTE: Using sol::property with lambdas instead of direct member pointers
		// for cross-platform compatibility (clang on Linux has issues with direct binding)
		lua.new_usertype<Vec2>(
			"Vec2",
			sol::constructors<Vec2(), Vec2(float, float)>(),
			sol::meta_function::index,
			nothing,
			"x",
			sol::property([](Vec2& v) { return v.x; }, [](Vec2& v, float val) { v.x = val; }),
			"y",
			sol::property([](Vec2& v) { return v.y; }, [](Vec2& v, float val) { v.y = val; }),
			// Arithmetic operations
			sol::meta_function::addition,
			[](const Vec2& a, const Vec2& b) { return Vec2{a.x + b.x, a.y + b.y}; },
			sol::meta_function::subtraction,
			[](const Vec2& a, const Vec2& b) { return Vec2{a.x - b.x, a.y - b.y}; },
			sol::meta_function::multiplication,
			sol::overload(
				[](const Vec2& v, float s) { return Vec2{v.x * s, v.y * s}; }, [](float s, const Vec2& v) { return Vec2{v.x * s, v.y * s}; }
			),
			// Utility functions
			"length",
			[](const Vec2& v) { return std::sqrt(v.x * v.x + v.y * v.y); },
			"normalize",
			[](const Vec2& v) {
				float len = std::sqrt(v.x * v.x + v.y * v.y);
				if (len > 0.0001F) {
					return Vec2{v.x / len, v.y / len};
				}
				return v;
			},
			"dot",
			[](const Vec2& a, const Vec2& b) { return a.x * b.x + a.y * b.y; }
		);

		// Register Color type
		lua.new_usertype<Color>(
			"Color",
			sol::constructors<Color(), Color(float, float, float, float)>(),
			sol::meta_function::index,
			nothing,
			"r",
			sol::property([](Color& c) { return c.r; }, [](Color& c, float val) { c.r = val; }),
			"g",
			sol::property([](Color& c) { return c.g; }, [](Color& c, float val) { c.g = val; }),
			"b",
			sol::property([](Color& c) { return c.b; }, [](Color& c, float val) { c.b = val; }),
			"a",
			sol::property([](Color& c) { return c.a; }, [](Color& c, float val) { c.a = val; }),
			// Factory functions
			"rgb",
			[](float r, float g, float b) { return Color(r, g, b, 1.0F); },
			"rgba",
			[](float r, float g, float b, float a) { return Color(r, g, b, a); },
			// Utility
			"lerp",
			[](const Color& a, const Color& b, float t) {
				return Color(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t);
			}
		);

		dropFinalizer<Vec2>(lua);
		dropFinalizer<Color>(lua);

		// Register GeneratedPath type
		// NOTE: Using sol::property with lambdas instead of direct member pointers
		// for cross-platform compatibility (clang on Linux has issues with direct binding)
		lua.new_usertype<GeneratedPath>(
			"Path",
			sol::constructors<GeneratedPath()>(),
			sol::meta_function::index,
			nothing,
			"isClosed",
			sol::property([](GeneratedPath& p) { return p.isClosed; }, [](GeneratedPath& p, bool v) { p.isClosed = v; }),
			// Convenience methods
			"addVertex",
			[script](GeneratedPath& path, float x, float y) {
				checkMeters("addVertex", {x, y});
				script->spendVertices(1);
				path.vertices.push_back(Vec2{x, y});
			},
			"setColor",
			[](GeneratedPath& path, float r, float g, float b, float a) { path.fillColor = Color(r, g, b, a); },
			// Draw this path only where the screen shows at least n pixels per meter (ground tiles)
			"setLod",
			[](GeneratedPath& path, float minPixelsPerMeter) { path.minPixelsPerMeter = minPixelsPerMeter; },
			// This path's height in the ground tile bake, 0 to 1
			"setHeight",
			[](GeneratedPath& path, float height) {
				if (!(height >= 0.0F && height <= 1.0F)) {
					throw std::invalid_argument("setHeight: the height must be from 0 to 1");
				}
				path.height = height;
			},
			"close",
			[](GeneratedPath& path) { path.isClosed = true; },
			"clear",
			[](GeneratedPath& path) { path.clear(); }
		);

		// Register GeneratedAsset type
		lua.new_usertype<GeneratedAsset>(
			"Asset",
			sol::no_constructor,
			sol::meta_function::index,
			nothing,
			// Convenience methods
			"addPath",
			[script](GeneratedAsset& asset, const GeneratedPath& path) {
				script->spendVertices(path.vertices.size() + 1); // the one is the path itself, which an empty one holds too
				asset.addPath(path);
			},
			"clear",
			[](GeneratedAsset& asset) { asset.clear(); },
			// Declare a rectangular collision footprint (local meters). Center
			// defaults to the asset origin. Captured per age class at load so nav sees it.
			"setCollisionRect",
			[script, warnedRun = uint32_t{0}](
				GeneratedAsset& asset, float halfWidthMeters, float halfHeightMeters, float centerXMeters, float centerYMeters
			) mutable {
				checkMeters("setCollisionRect", {halfWidthMeters, halfHeightMeters, centerXMeters, centerYMeters});
				if (halfWidthMeters <= 0.0F || halfHeightMeters <= 0.0F) {
					if (warnedRun != script->runNumber()) {
						warnedRun = script->runNumber();
						LOG_WARNING(Engine, "setCollisionRect ignored: non-positive half-extents (%.3f, %.3f)", halfWidthMeters, halfHeightMeters);
					}
					return;
				}
				CollisionShape shape;
				shape.type			   = CollisionShapeType::Rect;
				shape.offsetMeters	   = {centerXMeters, centerYMeters};
				shape.halfExtentsMeters = {halfWidthMeters, halfHeightMeters};
				asset.emittedCollision = shape;
			}
		);

		// Register utility math functions
		lua["lerp"] = [](float a, float b, float t) {
			return a + (b - a) * t;
		};
		lua["clamp"] = [](float v, float min, float max) {
			return v < min ? min : (v > max ? max : v);
		};
		lua["smoothstep"] = [](float edge0, float edge1, float x) {
			float t = (x - edge0) / (edge1 - edge0);
			t = t < 0.0F ? 0.0F : (t > 1.0F ? 1.0F : t);
			return t * t * (3.0F - 2.0F * t);
		};

		// Seeded gradient noise, about -1 to 1, zero at integer lattice points. Same inputs, same
		// value on every platform. Scale x and y by 1/featureSize to pick the feature size.
		lua["noise2"] = [](float x, float y, double seed) {
			return foundation::gradientNoise2(x, y, toSeed(seed));
		};
		// noise2 whose lattice repeats every `period` cells (a whole number >= 1), so
		// periodicNoise2(x + period, y, period, seed) == periodicNoise2(x, y, period, seed), and the
		// same along y. Scale x and y into lattice cells first; a ground tile of P meters with
		// features of F meters calls it as periodicNoise2(x / F, y / F, P / F, seed). The period
		// arrives as a double because P / F is a float in Lua even when it divides evenly, and one
		// within kPeriodTolerance of a whole number is taken as that number.
		lua["periodicNoise2"] = [](float x, float y, double period, double seed) {
			const double whole = std::round(period);
			if (!(std::abs(period - whole) < kPeriodTolerance) || whole < 1.0 ||
				whole > static_cast<double>(std::numeric_limits<int32_t>::max())) {
				throw std::invalid_argument("periodicNoise2: period must be a whole number >= 1");
			}
			return periodicGradientNoise2(x, y, static_cast<int32_t>(whole), toSeed(seed));
		};

		// Factory function for creating paths - enables Path() syntax instead of Path.new()
		// NOTE: This is intentional. sol2's new_usertype registers types as tables callable
		// via Type.new(), but Path() is more intuitive for Lua scripts. Keep this factory.
		lua["Path"] = []() {
			return GeneratedPath{};
		};

		// A script gets a table of a type's functions in place of sol's, which is the type itself: through that one a script
		// could put a finalizer on every object of the type. A script is handed its asset, so it has no table to make one.
		const auto onlyFunctions = [&lua](const char* type, std::initializer_list<const char*> names) {
			const sol::table bound = lua[type];
			sol::table		 functions = lua.create_table();
			for (const char* name : names) {
				functions[name] = bound.get<sol::object>(name);
			}
			lua[type] = functions;
		};
		onlyFunctions("Vec2", {"new"});
		onlyFunctions("Color", {"new", "rgb", "rgba", "lerp"});
		lua["Asset"] = sol::lua_nil;

		// sol keeps what the bindings point into in a global a type, which a script could clear. The registry holds them.
		std::vector<std::string> storages;
		for (const auto& [key, value] : lua.globals()) {
			if (const std::string name = key.as<std::string>(); name.starts_with("sol.")) {
				storages.push_back(name);
			}
		}
		for (const std::string& name : storages) {
			lua.registry()[name] = lua[name];
			lua[name] = sol::lua_nil;
		}

		LOG_DEBUG(Engine, "Lua API bindings registered");
	}

	bool LuaEngine::fail(std::string error) {
		m_lastError = std::move(error);
		LOG_ERROR(Engine, "%s", m_lastError.c_str());
		return false;
	}

	bool LuaEngine::runPrelude() {
		const PreludeFiles prelude = preludeFiles(m_preludeDir);
		if (!prelude.error.empty()) {
			return fail(prelude.error);
		}
		for (const std::filesystem::path& file : prelude.files) {
			std::ifstream in(file, std::ios::binary);
			if (!in.is_open()) {
				return fail("Failed to open prelude file: " + file.string());
			}
			std::stringstream buffer;
			buffer << in.rdbuf();
			if (const std::optional<std::string> failure = m_script->run(buffer.str(), file.string())) {
				return fail("Prelude file " + file.string() + " failed: " + *failure);
			}
		}
		return true;
	}

	bool LuaEngine::executeGenerator(
		const std::string&		 scriptPath,
		const GenerationContext& ctx,
		const GeneratorParams&	 params,
		GeneratedAsset&			 outAsset
	) {
		// Seeded from the seed alone: it is already distinct per variant (AssetRegistry::generationSeed).
		const bool ran = executeScript(scriptPath, ctx.seed, params, [&](sol::state& lua) {
			lua["variantIndex"] = ctx.variantIndex;
			if (ctx.ageClass.has_value()) {
				lua["ageClass"] = *ctx.ageClass;
			} else {
				lua["ageClass"] = sol::lua_nil;
			}
			if (ctx.periodMeters.has_value()) {
				lua["period"] = *ctx.periodMeters;
			} else {
				lua["period"] = sol::lua_nil;
			}
			if (ctx.detailPxPerMeter.has_value()) {
				lua["detailPxPerMeter"] = *ctx.detailPxPerMeter;
			} else {
				lua["detailPxPerMeter"] = sol::lua_nil;
			}
			if (ctx.mark.has_value()) {
				lua["mark"] = *ctx.mark;
			} else {
				lua["mark"] = sol::lua_nil;
			}
			outAsset.clear();
			lua["asset"] = &outAsset;
		});
		if (!ran) {
			outAsset.clear(); // what it drew before it failed is not the asset
			return false;
		}
		// Not necessarily an error: a script might intentionally produce nothing.
		if (outAsset.paths.empty()) {
			m_lastError = "Script produced no paths";
			LOG_WARNING(Engine, "%s: %s", scriptPath.c_str(), m_lastError.c_str());
		}
		LOG_DEBUG(Engine, "Script executed successfully: %s (%zu paths)", scriptPath.c_str(), outAsset.paths.size());
		return true;
	}

	void LuaEngine::bindParams(const GeneratorParams& params) {
		sol::state& lua = m_script->lua();
		// These capture by reference: a script runs inside the call that bound them, or its owner keeps the params.
		lua["getFloat"] = [&params](const std::string& key, float defaultVal) {
			return params.getFloat(key.c_str(), defaultVal);
		};
		lua["getString"] = [&params](const std::string& key, const std::string& defaultVal) {
			return params.getString(key.c_str(), defaultVal);
		};
		lua["getInt"] = [&params](const std::string& key, int32_t defaultVal) {
			return params.getInt(key.c_str(), defaultVal);
		};
		lua["getFloatRange"] = [&params](const std::string& key, float defaultMin, float defaultMax) {
			float min = 0;
			float max = 0;
			params.getFloatRange(key.c_str(), min, max, defaultMin, defaultMax);
			return std::make_tuple(min, max);
		};
	}

	bool LuaEngine::executeScript(
		const std::string& scriptPath, uint32_t seed, const GeneratorParams& params, const std::function<void(sol::state&)>& bind
	) {
		if (!m_initialized) {
			return fail("Lua engine not initialized");
		}

		try {
			// Read the script file
			std::ifstream file(scriptPath);
			if (!file.is_open()) {
				return fail("Failed to open script: " + scriptPath);
			}

			std::stringstream buffer;
			buffer << file.rdbuf();

			const ScriptState::Run run(*m_script);
			sol::state&			   lua = m_script->lua();
			lua["seed"] = seed;
			m_script->seedRandom(seed);

			bindParams(params);

			bind(lua);

			if (!runPrelude()) {
				return false;
			}
			if (const std::optional<std::string> failure = m_script->run(buffer.str(), scriptPath)) {
				return fail("Script " + scriptPath + " failed: " + *failure);
			}
			return true;

		} catch (const std::exception& e) {
			return fail("Script " + scriptPath + " failed: " + e.what());
		}
	}

} // namespace assets
