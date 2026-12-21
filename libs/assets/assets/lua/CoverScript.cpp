// A <cover>'s script (skeleton-figures.md, section 5.16): runs once for a figure lying on the item and writes the
// cloth over it. It is an asset script like any generator: the prelude runs first, `seed` and math.random are seeded,
// and getFloat / getString read the <cover>'s attributes, which are also the table `params` so a script can refuse
// one it does not know. It reads two more tables, in metres in the sleeper's frame (FigureCover.h):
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

#include <cmath>
#include <stdexcept>
#include <string>

namespace assets {

	namespace {

		using luatables::field;
		using luatables::onlyKeys;
		using luatables::text;

		// A script that writes more than this has run away; a figure's whole mesh holds 65,535 vertices.
		constexpr size_t kMostPoints = 8192;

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

		struct Writer {
			CoverCloth& cloth;
			size_t		partCount = 0;
			size_t		points = 0;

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

		void bind(sol::state& lua, const UseCover& cover, const CoverSleeper& sleeper, Writer& writer) {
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
			lua["sleeper"] = lua.create_table_with(
				"hips", tableOf(lua, sleeper.hips), "neck", tableOf(lua, sleeper.neck), "head", tableOf(lua, sleeper.head), "parts", parts
			);

			sol::table outline = lua.create_table();
			for (const glm::vec2 point : cover.outline) {
				outline.add(lua.create_table_with("x", point.x, "y", point.y));
			}
			lua["surface"] = lua.create_table_with("top", sleeper.restTop, "outline", outline);

			sol::table params = lua.create_table();
			for (const auto& [name, value] : cover.params.sorted()) {
				params[name] = value;
			}
			lua["params"] = params;

			sol::table cloth = lua.create_named_table("cloth");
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
				CoverShape shape{.kind = CoverShapeKind::Loft};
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
		}

	} // namespace

	CoverSpread spreadCover(const UseCover& cover, const CoverSleeper& sleeper, uint32_t seed) {
		CoverSpread spread;
		// A state of its own a run: nothing one sleeper's script leaves behind reaches the next.
		LuaEngine engine;
		if (!engine.initialize(cover.preludeDir)) {
			spread.error = engine.getLastError();
			return spread;
		}
		Writer writer{.cloth = spread.cloth, .partCount = sleeper.parts.size()};
		if (!engine.executeScript(cover.script.string(), seed, cover.params, [&](sol::state& lua) { bind(lua, cover, sleeper, writer); })) {
			spread.cloth = {};
			spread.error = engine.getLastError();
		}
		return spread;
	}

} // namespace assets
