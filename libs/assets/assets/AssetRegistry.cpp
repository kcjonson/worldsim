// Asset Registry Implementation
// Handles XML parsing with pugixml and asset generation.

#include "assets/AssetRegistry.h"
#include "assets/AssetMarks.h"
#include "assets/CheckedSvg.h"
#include "assets/ConfigNumber.h"
#include "assets/CultivationSchema.h"
#include "assets/DetailLevels.h"
#include "assets/GroundSvg.h"
#include "assets/ItemView.h"
#include "assets/ViewConfig.h"
#include "assets/PartsAsset.h"
#include "assets/SimpleSvg.h"
#include "assets/SvgPathNodes.h"
#include "assets/TreeDefSchema.h"
#include "assets/VariantSeed.h"
#include "assets/figure/FigureLoader.h"
#include "assets/figure/FigureLook.h"
#include "assets/figure/FigureMesh.h"
#include "assets/figure/GarmentCut.h"
#include "assets/figure/GarmentPicture.h"
#include "assets/lua/LuaGenerator.h"
#include "assets/placement/FloraRouting.h"

#include <polygon/Polygon.h>
#include <silhouette/Silhouette.h>
#include <threading/TaskPool.h>
#include <cedar/utils/Log.h>
#include <cedar/vector/MeshBounds.h>
#include <cedar/vector/SVGLoader.h>
#include <world/Surface.h>

#include <pugixml.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <system_error>
#include <unordered_set>

namespace assets {

	namespace {
		/// Pack a definition's present capabilities into the bitmask the interning index stores.
		/// 16-bit: there are 11 capability types, and Storage (bit 8) and those after it overflow a uint8_t.
		[[nodiscard]] uint16_t computeCapabilityMask(const AssetDefinition& def) {
			uint16_t mask = 0;
			if (def.capabilities.edible.has_value()) {
				mask |= static_cast<uint16_t>(1U << static_cast<uint8_t>(CapabilityType::Edible));
			}
			if (def.capabilities.drinkable.has_value()) {
				mask |= static_cast<uint16_t>(1U << static_cast<uint8_t>(CapabilityType::Drinkable));
			}
			if (def.capabilities.sleepable.has_value()) {
				mask |= static_cast<uint16_t>(1U << static_cast<uint8_t>(CapabilityType::Sleepable));
			}
			if (def.capabilities.toilet.has_value()) {
				mask |= static_cast<uint16_t>(1U << static_cast<uint8_t>(CapabilityType::Toilet));
			}
			if (def.capabilities.waste.has_value()) {
				mask |= static_cast<uint16_t>(1U << static_cast<uint8_t>(CapabilityType::Waste));
			}
			if (def.capabilities.carryable.has_value()) {
				mask |= static_cast<uint16_t>(1U << static_cast<uint8_t>(CapabilityType::Carryable));
			}
			if (def.capabilities.harvestable.has_value()) {
				mask |= static_cast<uint16_t>(1U << static_cast<uint8_t>(CapabilityType::Harvestable));
			}
			if (def.capabilities.craftable.has_value()) {
				mask |= static_cast<uint16_t>(1U << static_cast<uint8_t>(CapabilityType::Craftable));
			}
			if (def.capabilities.storage.has_value()) {
				mask |= static_cast<uint16_t>(1U << static_cast<uint8_t>(CapabilityType::Storage));
			}
			if (def.capabilities.washable.has_value()) {
				mask |= static_cast<uint16_t>(1U << static_cast<uint8_t>(CapabilityType::Washable));
			}
			if (def.capabilities.sittable.has_value()) {
				mask |= static_cast<uint16_t>(1U << static_cast<uint8_t>(CapabilityType::Sittable));
			}
			if (def.capabilities.huntable.has_value()) {
				mask |= static_cast<uint16_t>(1U << static_cast<uint8_t>(CapabilityType::Huntable));
			}
			return mask;
		}
	} // namespace

	// ============================================================================
	// GeneratorParams Implementation
	// ============================================================================

	std::string GeneratorParams::getString(const char* key, const std::string& defaultVal) const {
		auto it = params.find(key);
		if (it != params.end()) {
			return it->second;
		}
		return defaultVal;
	}

	float GeneratorParams::getFloat(const char* key, float defaultVal) const {
		auto it = params.find(key);
		if (it != params.end()) {
			try {
				return std::stof(it->second);
			} catch (...) {
				return defaultVal;
			}
		}
		return defaultVal;
	}

	void GeneratorParams::getFloatRange(const char* key, float& outMin, float& outMax, float defaultMin, float defaultMax) const {
		outMin = defaultMin;
		outMax = defaultMax;

		auto it = params.find(key);
		if (it == params.end()) {
			return;
		}

		const auto& str = it->second;
		auto		commaPos = str.find(',');
		if (commaPos == std::string::npos) {
			// Single value - use for both min and max
			try {
				float val = std::stof(str);
				outMin = val;
				outMax = val;
			} catch (...) {
				// Keep defaults
			}
			return;
		}

		// Parse min,max format
		try {
			outMin = std::stof(str.substr(0, commaPos));
			outMax = std::stof(str.substr(commaPos + 1));
		} catch (...) {
			outMin = defaultMin;
			outMax = defaultMax;
		}
	}

	int32_t GeneratorParams::getInt(const char* key, int32_t defaultVal) const {
		auto it = params.find(key);
		if (it != params.end()) {
			try {
				return std::stoi(it->second);
			} catch (...) {
				return defaultVal;
			}
		}
		return defaultVal;
	}

	void GeneratorParams::setString(const char* key, const std::string& value) {
		params[key] = value;
	}

	void GeneratorParams::setFloat(const char* key, float value) {
		params[key] = std::to_string(value);
	}

	bool GeneratorParams::has(const char* key) const {
		return params.find(key) != params.end();
	}

	std::vector<std::pair<std::string, std::string>> GeneratorParams::sorted() const {
		std::vector<std::pair<std::string, std::string>> out(params.begin(), params.end());
		std::sort(out.begin(), out.end());
		return out;
	}

	// ============================================================================
	// GeneratorRegistry Implementation
	// ============================================================================

	GeneratorRegistry& GeneratorRegistry::Get() {
		static GeneratorRegistry instance;
		return instance;
	}

	void GeneratorRegistry::registerGenerator(const char* name, GeneratorFactory factory) {
		factories[name] = std::move(factory);
		LOG_DEBUG(Engine, "Registered generator: %s", name);
	}

	std::unique_ptr<IAssetGenerator> GeneratorRegistry::create(const char* name) {
		auto it = factories.find(name);
		if (it != factories.end()) {
			return it->second();
		}
		LOG_WARNING(Engine, "Generator not found: %s", name);
		return nullptr;
	}

	bool GeneratorRegistry::hasGenerator(const char* name) const {
		return factories.find(name) != factories.end();
	}

	// ============================================================================
	// AssetRegistry Implementation
	// ============================================================================

	AssetRegistry& AssetRegistry::Get() {
		static AssetRegistry instance;
		return instance;
	}

	namespace {

		AssetComplexity parseComplexity(const char* str) {
			if (str == nullptr) {
				return AssetComplexity::Simple;
			}
			std::string s(str);
			if (s == "complex" || s == "Complex") {
				return AssetComplexity::Complex;
			}
			return AssetComplexity::Simple;
		}

		AssetRole parseAssetRole(const char* str) {
			if (str == nullptr) {
				return AssetRole::WorldObject;
			}
			std::string s(str);
			if (s == "groundcover" || s == "Groundcover") {
				return AssetRole::Groundcover;
			}
			if (s == "ground" || s == "Ground") {
				return AssetRole::Ground;
			}
			return AssetRole::WorldObject;
		}

		AnimationType parseAnimationType(const char* str) {
			if (str == nullptr) {
				return AnimationType::None;
			}
			std::string s(str);
			if (s == "parametric" || s == "Parametric") {
				return AnimationType::Parametric;
			}
			if (s == "bezier" || s == "BezierDeform") {
				return AnimationType::BezierDeform;
			}
			return AnimationType::None;
		}

		Distribution parseDistribution(const char* str) {
			if (str == nullptr) {
				return Distribution::Uniform;
			}
			std::string s(str);
			if (s == "clumped" || s == "Clumped") {
				return Distribution::Clumped;
			}
			if (s == "spaced" || s == "Spaced") {
				return Distribution::Spaced;
			}
			return Distribution::Uniform;
		}

		RelationshipKind parseRelationshipKind(const char* name) {
			if (name == nullptr) {
				return RelationshipKind::Affinity;
			}
			std::string s(name);
			if (s == "requires") {
				return RelationshipKind::Requires;
			}
			if (s == "affinity") {
				return RelationshipKind::Affinity;
			}
			if (s == "avoids") {
				return RelationshipKind::Avoids;
			}
			return RelationshipKind::Affinity;
		}

		/// Parse "min,max" format into two integers
		void parseIntRange(const std::string& str, int32_t& outMin, int32_t& outMax, int32_t defaultMin, int32_t defaultMax) {
			outMin = defaultMin;
			outMax = defaultMax;
			if (str.empty()) {
				return;
			}
			auto commaPos = str.find(',');
			if (commaPos != std::string::npos) {
				try {
					outMin = std::stoi(str.substr(0, commaPos));
					outMax = std::stoi(str.substr(commaPos + 1));
				} catch (...) {
					// Keep defaults
				}
			} else {
				try {
					outMin = std::stoi(str);
					outMax = outMin;
				} catch (...) {
					// Keep defaults
				}
			}
			// A range is low to high, whichever order it was written in
			if (outMin > outMax) {
				std::swap(outMin, outMax);
			}
		}

		/// Parse "min,max" format into two floats
		void parseFloatRange(const std::string& str, float& outMin, float& outMax, float defaultMin, float defaultMax) {
			outMin = defaultMin;
			outMax = defaultMax;
			if (str.empty()) {
				return;
			}
			auto commaPos = str.find(',');
			if (commaPos != std::string::npos) {
				try {
					outMin = std::stof(str.substr(0, commaPos));
					outMax = std::stof(str.substr(commaPos + 1));
				} catch (...) {
					// Keep defaults
				}
			} else {
				try {
					outMin = std::stof(str);
					outMax = outMin;
				} catch (...) {
					// Keep defaults
				}
			}
			// A range is low to high, whichever order it was written in
			if (outMin > outMax) {
				std::swap(outMin, outMax);
			}
		}

		/// Parse a "x,y" pair into a glm::vec2. Returns false on malformed input.
		bool parseVec2(const std::string& str, glm::vec2& out) {
			auto commaPos = str.find(',');
			if (commaPos == std::string::npos) {
				return false;
			}
			try {
				out.x = std::stof(str.substr(0, commaPos));
				out.y = std::stof(str.substr(commaPos + 1));
			} catch (...) {
				return false;
			}
			return true;
		}

		constexpr uint32_t kGroundDefaultVariantCount = 8;

		/// Read a ground def's elements into def.ground. Missing or malformed ones keep their
		/// defaults (the validator reports them as issues; here they only log).
		void parseGroundParams(const pugi::xml_node& defNode, AssetDefinition& def) {
			GroundParams& ground = def.ground;

			const std::string surfaceName = defNode.child_value("surface");
			ground.surface				  = world::surfaceFromString(surfaceName);
			if (!ground.surface.has_value()) {
				LOG_WARNING(Engine, "Ground AssetDef '%s' has no valid <surface> ('%s')", def.defName.c_str(), surfaceName.c_str());
			}

			ground.periodMeters	  = defNode.child("period").text().as_float(ground.periodMeters);
			ground.pixelsPerMeter = defNode.child("pixelsPerMeter").text().as_uint(ground.pixelsPerMeter);
			ground.speedModifier  = defNode.child("speedModifier").text().as_float(ground.speedModifier);
			ground.seedGroup	  = defNode.child_value("seedGroup");
			if (ground.seedGroup.empty()) {
				ground.seedGroup = def.defName;
			}

			const std::string rotate = defNode.child_value("rotate");
			if (rotate == "free" || rotate == "Free") {
				ground.rotate = GroundRotate::Free;
			} else if (rotate == "quarter" || rotate == "Quarter") {
				ground.rotate = GroundRotate::Quarter;
			} else if (rotate == "none" || rotate == "None") {
				ground.rotate = GroundRotate::None;
			} else if (rotate == "mirror" || rotate == "Mirror") {
				ground.rotate = GroundRotate::Mirror;
			} else if (!rotate.empty()) {
				LOG_WARNING(Engine, "Ground AssetDef '%s' has unknown <rotate> '%s'; using free", def.defName.c_str(), rotate.c_str());
			}

			std::vector<GroundTransitionIssue> transitionIssues;
			ground.transitions = readGroundTransitions(defNode, ground.surface, transitionIssues);
			for (const GroundTransitionIssue& issue : transitionIssues) {
				LOG_WARNING(Engine, "Ground AssetDef '%s' <transition>: %s (%s)", def.defName.c_str(), issue.message.c_str(), issue.context.c_str());
			}

			std::vector<GroundMacroIssue> macroIssues;
			ground.macro = readGroundMacro(defNode, macroIssues);
			for (const GroundMacroIssue& issue : macroIssues) {
				LOG_WARNING(
					Engine,
					"Ground AssetDef '%s' <macro><%s> %s ('%s'); keeping the default",
					def.defName.c_str(),
					issue.field.c_str(),
					issue.message.c_str(),
					issue.value.c_str()
				);
			}
		}

		/// The one mesh in `meshes`, for callers that can only draw one. Logs and returns false when
		/// the asset needed several.
		bool takeSingleMesh(const std::string& defName, std::vector<cedar::TessellatedMesh>& meshes, cedar::TessellatedMesh& out) {
			if (meshes.size() != 1) {
				LOG_ERROR(
					Engine,
					"%s needs %zu meshes (a mesh holds at most %zu vertices); only buildMeshes can return it",
					defName.c_str(),
					meshes.size(),
					TessellatedPaths::kMaxMeshVertices
				);
				return false;
			}
			out = std::move(meshes.front());
			return true;
		}

		/// A ground path that set no height takes its paint-order rank, from 1 / n for the first of n paths
		/// to 1 for the last, so where only those paint, the topmost path at a texel is its height and
		/// a texel nothing covers, 0, is the lowest.
		void rankUnsetHeights(GeneratedAsset& asset) {
			const float n = static_cast<float>(asset.paths.size());
			for (size_t i = 0; i < asset.paths.size(); ++i) {
				GeneratedPath& path = asset.paths[i];
				if (!path.height.has_value()) {
					path.height = static_cast<float>(i + 1) / n;
				}
			}
		}

		/// Repeat every path of a ground tile that crosses an edge of its [0, period] square at the
		/// offsets it crosses into, right after the original. Paint order then holds across the
		/// seam, and the meshes clipped to the square are the seamless tile: drawn once, not 3x3.
		void wrapGroundPaths(GeneratedAsset& asset, float period) {
			// Shifts along one axis that bring a [low, high] span back across the square; [0] is the original.
			const auto shifts = [period](float low, float high, std::array<float, 3>& out) {
				size_t count = 1;
				if (low < 0.0F && high > 0.0F) {
					out[count++] = period;
				}
				if (low < period && high > period) {
					out[count++] = -period;
				}
				return count;
			};

			std::vector<GeneratedPath> wrapped;
			wrapped.reserve(asset.paths.size() + (asset.paths.size() / 4));
			std::vector<GeneratedPath> copies;
			for (GeneratedPath& path : asset.paths) {
				cedar::Vec2 lo{std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
				cedar::Vec2 hi{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};
				for (const cedar::Vec2& v : path.vertices) {
					lo = {std::min(lo.x, v.x), std::min(lo.y, v.y)};
					hi = {std::max(hi.x, v.x), std::max(hi.y, v.y)};
				}
				std::array<float, 3> dx{};
				std::array<float, 3> dy{};
				const size_t		 nx = shifts(lo.x, hi.x, dx);
				const size_t		 ny = shifts(lo.y, hi.y, dy);

				copies.clear();
				for (size_t ix = 0; ix < nx; ++ix) {
					for (size_t iy = 0; iy < ny; ++iy) {
						if (ix == 0 && iy == 0) {
							continue;
						}
						GeneratedPath& copy = copies.emplace_back(path);
						for (cedar::Vec2& v : copy.vertices) {
							v = {v.x + dx[ix], v.y + dy[iy]};
						}
					}
				}
				wrapped.push_back(std::move(path));
				std::move(copies.begin(), copies.end(), std::back_inserter(wrapped));
			}
			asset.paths = std::move(wrapped);
		}

		/// The SVG of an SVG ground def's variant that `seed` picks (seed modulo their count), read as the paths a
		/// generator draws. Logs and returns false when the file can't be read or breaks a ground SVG rule, which
		/// the validator reports too; `error`, when given, receives the first reason.
		bool readGroundSvgVariant(const AssetDefinition& def, uint32_t seed, GeneratedAsset& out, std::string* error) {
			const auto fail = [&def, error](const std::string& reason) {
				LOG_ERROR(Engine, "Ground AssetDef '%s' %s", def.defName.c_str(), reason.c_str());
				if (error != nullptr && error->empty()) {
					*error = reason;
				}
			};
			if (def.svgPaths.empty()) {
				fail("is an SVG def with no <svgPath>");
				return false;
			}
			const std::string file = def.resolvePath(def.svgPaths[seed % def.svgPaths.size()]).string();
			const std::optional<std::string> bytes = readSvgFile(file);
			if (!bytes.has_value()) {
				fail("can't read its SVG " + file);
				return false;
			}
			std::vector<std::string> issues;
			out = readGroundSvg(
				{.svg = std::as_bytes(std::span(*bytes)),
				 .periodMeters = def.ground.periodMeters,
				 .pixelsPerMeter = def.ground.pixelsPerMeter,
				 .name = file},
				issues
			);
			for (const std::string& issue : issues) {
				fail(file + ": " + issue);
			}
			return issues.empty();
		}

		// --- Motion (animation) parsing helpers -------------------------------------------------

		// An unknown channel or fn is warned of and read as the default (rotation, sine).
		MotionChannel parseMotionChannel(const std::string& channel, const std::string& path, const std::string& clipName) {
			if (channel == "posX") {
				return MotionChannel::PosX;
			}
			if (channel == "posY") {
				return MotionChannel::PosY;
			}
			if (channel == "scaleX") {
				return MotionChannel::ScaleX;
			}
			if (channel == "scaleY") {
				return MotionChannel::ScaleY;
			}
			if (channel != "rotation") {
				LOG_WARNING(Engine, "[Motion] %s clip '%s': unknown channel \"%s\"; using rotation", path.c_str(), clipName.c_str(), channel.c_str());
			}
			return MotionChannel::Rotation;
		}

		MotionWave parseMotionWave(const std::string& wave, const std::string& path, const std::string& clipName) {
			if (wave == "triangle") {
				return MotionWave::Triangle;
			}
			if (wave == "halfsine") {
				return MotionWave::HalfSine;
			}
			if (wave != "sine") {
				LOG_WARNING(Engine, "[Motion] %s clip '%s': unknown fn \"%s\"; using sine", path.c_str(), clipName.c_str(), wave.c_str());
			}
			return MotionWave::Sine;
		}

		// Parse a <Motion>/<clip>/<drive> file into unresolved drivers (pivots not yet bound). Returns why it holds no motion,
		// worded to follow the file's name; empty when it does.
		std::string parseMotionXml(const std::string& path, MotionDef& out) {
			pugi::xml_document			 doc;
			const pugi::xml_parse_result parsed = doc.load_file(path.c_str());
			if (!parsed) {
				return std::string("can't be read: ") + parsed.description();
			}
			pugi::xml_node root = doc.child("Motion");
			if (!root) {
				root = doc.first_child();
			}
			if (!root.child("clip")) {
				return "has no <clip>";
			}
			for (pugi::xml_node clipNode : root.children("clip")) {
				MotionClip clip;
				clip.name	= clipNode.attribute("name").as_string();
				clip.stride = clipNode.attribute("stride").as_float(1.0F);
				clip.period = clipNode.attribute("period").as_float(0.0F);
				if (!clip.timed() && clip.stride <= 0.0F) {
					LOG_WARNING(Engine, "[Motion] %s clip '%s': no period and stride %g; clip not loaded", path.c_str(), clip.name.c_str(), static_cast<double>(clip.stride));
					continue;
				}
				for (pugi::xml_node driveNode : clipNode.children("drive")) {
					MotionDriver driver;
					driver.part		   = driveNode.attribute("part").as_string();
					driver.pivotPart   = driveNode.attribute("pivotPart").as_string();
					driver.node		   = driveNode.attribute("node").as_int(0);
					driver.channel	   = parseMotionChannel(driveNode.attribute("channel").as_string("rotation"), path, clip.name);
					driver.wave		   = parseMotionWave(driveNode.attribute("fn").as_string("sine"), path, clip.name);
					driver.offset	   = driveNode.attribute("offset").as_float(0.0F);
					driver.amp		   = driveNode.attribute("amp").as_float(0.0F);
					driver.freq		   = driveNode.attribute("freq").as_float(1.0F);
					driver.phaseOffset = driveNode.attribute("phase").as_float(0.0F);
					clip.drivers.push_back(driver);
				}
				out.clips.push_back(std::move(clip));
			}
			return out.clips.empty() ? "has no clip that can play: each needs a period or a stride over 0" : "";
		}

		// First <path> in a subtree, in document order ("" if none).
		std::string firstPathInSubtree(const pugi::xml_node& node) {
			for (pugi::xml_node child : node.children()) {
				if (std::string(child.name()) == "path") {
					return child.attribute("d").value();
				}
				std::string d = firstPathInSubtree(child);
				if (!d.empty()) {
					return d;
				}
			}
			return {};
		}

		// The `d` of the part identified by `partId`: if a <g id=partId>, its first descendant
		// <path>'s d; if a <path id=partId>, its own d. "" when not found.
		std::string findPartFirstPathD(const pugi::xml_node& node, const std::string& partId) {
			for (pugi::xml_node child : node.children()) {
				const pugi::xml_attribute idAttr = child.attribute("id");
				if (idAttr && partId == idAttr.value()) {
					if (std::string(child.name()) == "path") {
						return child.attribute("d").value();
					}
					std::string d = firstPathInSubtree(child);
					if (!d.empty()) {
						return d;
					}
				}
				std::string d = findPartFirstPathD(child, partId);
				if (!d.empty()) {
					return d;
				}
			}
			return {};
		}

		struct SvgCollider {
			std::optional<CollisionShape> shape;
			std::string					  problem; ///< why what is authored is no shape, worded to follow the drawing's name
		};

		/// The collider a simple def's drawing authors in its <metadata><collision>, in SVG user units, moved into the def's
		/// pivot frame as its mesh is, so it lands on the art. Neither a shape nor a problem when there is no such metadata.
		SvgCollider collisionFromSvgMetadata(const SimpleSvg& svg) {
			const auto refuse = [](const std::string& problem) { return SvgCollider{.shape = std::nullopt, .problem = "has a <collision> " + problem}; };
			const std::string pastReach = "reaching past " + std::to_string(static_cast<int>(kFarthestSimpleSvgMeters)) + " m";

			const pugi::xml_node collisionNode = svg.document.child("svg").child("metadata").child("collision");
			if (!collisionNode) {
				return {};
			}

			pugi::xml_node shapeNode = collisionNode.child("shape");
			if (!shapeNode) {
				return refuse("with no <shape>");
			}

			const SvgMeterFrame& frame = svg.frame;
			if (!frame.valid) {
				return refuse("and no height to scale it by");
			}

			auto toLocalMeters = [&](const glm::vec2& p) -> glm::vec2 { return frame.toPivotMeters(p); };

			const std::string type = shapeNode.attribute("type").as_string();

			if (type == "aabb") {
				glm::vec2 svgMin;
				glm::vec2 svgMax;
				if (!parseVec2(shapeNode.attribute("min").as_string(), svgMin) ||
					!parseVec2(shapeNode.attribute("max").as_string(), svgMax)) {
					return refuse("aabb whose min or max isn't \"x,y\"");
				}

				const glm::vec2 localMin = toLocalMeters(svgMin);
				const glm::vec2 localMax = toLocalMeters(svgMax);
				if (!withinSimpleSvgReach(localMin) || !withinSimpleSvgReach(localMax)) {
					return refuse("aabb " + pastReach);
				}

				CollisionShape shape;
				shape.type			   = CollisionShapeType::Rect;
				shape.offsetMeters	   = (localMin + localMax) * 0.5F;
				shape.halfExtentsMeters = {std::abs(localMax.x - localMin.x) * 0.5F, std::abs(localMax.y - localMin.y) * 0.5F};

				if (shape.halfExtentsMeters.x <= 0.0F || shape.halfExtentsMeters.y <= 0.0F) {
					return refuse("aabb with no area");
				}
				return {.shape = std::move(shape), .problem = {}};
			}

			if (type == "polygon") {
				CollisionShape	  shape;
				std::stringstream ss(shapeNode.attribute("vertices").as_string());
				std::string		  token;
				while (ss >> token) {
					glm::vec2 pt;
					if (!parseVec2(token, pt)) {
						return refuse("polygon with the vertex '" + token + "', which isn't \"x,y\"");
					}
					shape.pointsMeters.push_back(toLocalMeters(pt));
					if (!withinSimpleSvgReach(shape.pointsMeters.back())) {
						return refuse("polygon " + pastReach);
					}
				}
				if (shape.pointsMeters.size() < 3) {
					return refuse("polygon of fewer than 3 points");
				}
				shape.type = CollisionShapeType::Polygon;
				return {.shape = std::move(shape), .problem = {}};
			}

			return refuse("<shape> of the type '" + type + "', which is neither aabb nor polygon");
		}

	} // namespace

	void AssetRegistry::checkMarks(AssetDefinition& def) {
		// Only a placed simple or procedural thing swaps its template for a mark. A ground tile, groundcover, an animated
		// asset, and a parts item draw their art some other way, so a mark group there would be drawn always.
		const char* drawsNoMarks = def.role == AssetRole::Ground		? "a ground tile"
								   : def.role == AssetRole::Groundcover ? "groundcover"
								   : !def.motionPath.empty()			? "an animated asset"
								   : def.parts != nullptr				? "a parts item"
																		: nullptr;
		if (drawsNoMarks != nullptr && !def.marks.empty()) {
			m_validationReport.add(
				Severity::Error, def.defName, "generator", std::string("<marks> on ") + drawsNoMarks + ", which draws no marks: remove it", ""
			);
			def.marks.clear();
		}
		for (const std::string& svgPath : def.svgPaths) {
			const std::string resolved = def.resolvePath(svgPath).string();
			SvgMarks		  marks = svgMarks(resolved);
			if (drawsNoMarks != nullptr) {
				for (const std::string& kind : marks.kinds) {
					m_validationReport.add(
						Severity::Warning,
						def.defName,
						"svgPath",
						std::string("a mark-") + kind + " group on " + drawsNoMarks + ", which draws no marks, so it is drawn always: remove it",
						resolved
					);
				}
				continue;
			}
			if (def.assetType != AssetType::Simple) {
				continue;
			}
			for (std::string& kind : marks.kinds) {
				if (!def.drawsMark(kind)) {
					def.marks.push_back(std::move(kind));
				}
			}
			for (const std::string& stray : marks.strayIds) {
				m_validationReport.add(
					Severity::Warning,
					def.defName,
					"svgPath",
					"an element inside a mark group has an id of its own, so it is drawn unmarked too: drop the id",
					stray
				);
			}
		}
		if (m_markKinds.has_value()) {
			for (const std::string& kind : def.marks) {
				if (std::ranges::find(*m_markKinds, kind) == m_markKinds->end()) {
					m_validationReport.add(
						Severity::Warning,
						def.defName,
						"marks",
						"it draws a mark \"" + kind + "\" that names no kind in assets/config/orders/marks.xml, so it is never drawn",
						""
					);
				}
			}
		}
	}

	void AssetRegistry::checkCovers() {
		// In name order, so the report reads the same whatever order the defs loaded in.
		std::vector<const AssetDefinition*> covered;
		std::vector<const AssetDefinition*> figures;
		for (const auto& [name, def] : definitions) {
			if (def.usePose.has_value() && def.usePose->cover.has_value()) {
				covered.push_back(&def);
			}
			if (def.figure != nullptr) {
				figures.push_back(&def);
			}
		}
		std::ranges::sort(covered, {}, &AssetDefinition::defName);
		std::ranges::sort(figures, {}, &AssetDefinition::defName);
		for (const AssetDefinition* def : covered) {
			const UsePose& pose = *def->usePose;
			CoverScript	   script(*pose.cover);
			for (const AssetDefinition* creature : figures) {
				const ClipDef*					clip = creature->figure->clip(pose.motion);
				const std::optional<FigureLook> look = clip != nullptr && clip->lying ? figureLook(*creature, *this) : std::nullopt;
				if (!look.has_value()) {
					continue;
				}
				const CoverSleeper sleeper = coverSleeper(*look->figure, look->body, look->outfit, *clip, {.restTop = pose.restTopMeters.value_or(0.0F)});
				if (const CoverSpread spread = script.spread(sleeper, 0); !spread.error.empty()) {
					m_validationReport.add(
						Severity::Error, def->defName, "cover", "its <cover>'s script fails over " + creature->defName + ": " + spread.error,
						pose.cover->scriptPath
					);
				}
			}
		}
	}

	void AssetRegistry::checkSeats() {
		std::vector<const AssetDefinition*> posed;
		std::vector<const AssetDefinition*> figures;
		for (const auto& [name, def] : definitions) {
			if (def.usePose.has_value() && !def.usePose->restTopMeters.has_value()) {
				posed.push_back(&def);
			}
			if (def.figure != nullptr) {
				figures.push_back(&def);
			}
		}
		std::ranges::sort(posed, {}, &AssetDefinition::defName);
		std::ranges::sort(figures, {}, &AssetDefinition::defName);
		for (const AssetDefinition* def : posed) {
			const std::string& motion = def->usePose->motion;
			const auto		   sits = std::ranges::find_if(figures, [&](const AssetDefinition* creature) {
				const ClipDef* clip = creature->figure->clip(motion);
				return clip != nullptr && clip->seated;
			});
			if (sits != figures.end()) {
				m_validationReport.add(
					Severity::Error, def->defName, "usePose",
					"<usePose> motion=\"" + motion + "\" seats " + (*sits)->defName + ", so it needs on, the part he sits on", ""
				);
			}
		}
	}

	void AssetRegistry::setSharedScriptsPath(const std::filesystem::path& path) {
		m_sharedScriptsPath = path;
		LOG_DEBUG(Engine, "Set shared scripts path: %s", path.string().c_str());
	}

	bool AssetRegistry::mayOpen(const std::string& defName, const char* field, const NamedFiles::Args& named) {
		const std::string problem = namedFiles.resolve(named).problem;
		if (problem.empty()) {
			return true;
		}
		m_validationReport.add(Severity::Error, defName, field, "'" + named.written + "' " + problem, named.folder.string());
		return false;
	}

	void AssetRegistry::loadParts(const pugi::xml_node& defNode, const std::filesystem::path& folder, AssetDefinition& def, AssetChecks checks) {
		for (const char* refused : kElementsPartsRefuses) {
			if (defNode.child(refused)) {
				m_validationReport.add(
					Severity::Error, def.defName, refused, std::string("a parts def has no <") + refused + ">; its parts are its art, size, and collider"
				);
			}
		}
		const GameViewConfig& view = GameViewConfig::Get();
		if (!view.loaded()) {
			m_validationReport.add(
				Severity::Error, def.defName, "parts", std::string("the view config (") + kViewConfigFile + ") isn't loaded, so a parts def can't be read"
			);
			return;
		}
		PartsAuthored authored = readPartsXml(defNode, def.defName, m_validationReport);
		if (!authored.scriptPath.empty() && mayOpen(def.defName, "partsScript", {.written = authored.scriptPath, .folder = folder, .shared = {}})) {
			const std::filesystem::path script = folder / authored.scriptPath;
			if (const std::optional<std::string> failure = runPartsScript(script, authored)) {
				m_validationReport.add(Severity::Error, def.defName, "partsScript", *failure, script.string());
				return;
			}
		}
		ResolvedParts resolved = resolveParts(authored, folder, def.defName, {.view = view.config()}, m_validationReport);
		partsSources.insert_or_assign(def.defName, PartsSource{.authored = std::move(authored), .folder = folder});
		def.parts = std::make_shared<const PartsAsset>(std::move(resolved.asset));
		def.partsColliders = std::move(resolved.colliders);
		def.usePose = std::move(resolved.usePose);
		const bool hasCover = def.usePose.has_value() && def.usePose->cover.has_value();
		if (hasCover && !def.usePose->cover->scriptPath.empty() &&
			!mayOpen(def.defName, "cover", {.written = def.usePose->cover->scriptPath, .folder = folder, .shared = m_sharedScriptsPath})) {
			def.usePose->cover.reset();
		} else if (hasCover) {
			UseCover& cover = *def.usePose->cover;
			cover.script = resolveScript(cover.scriptPath, folder);
			cover.preludeDir = preludeDir();
			std::error_code ignored;
			if (cover.script.empty() || !std::filesystem::is_regular_file(cover.script, ignored)) {
				m_validationReport.add(Severity::Error, def.defName, "cover", "the <cover>'s script does not exist", cover.scriptPath);
				def.usePose->cover.reset();
			}
		}
		// A placed item stands at its authored size.
		def.placement.scale = {.min = 1.0F, .max = 1.0F};

		// Rule 12: the view at every turn rule12Turns names, at the finest level, stays under three quarters of the 16-bit
		// index space, leaving room for the extra clipped vertices of the turns between. Rule 13 keeps every number a view is
		// built from finite and bounded, so its vertices are too. Its builds are the asset tools' and CI's to run; a game
		// builds a view when it first draws it, and one past the index space fails there with an error.
		if (checks != AssetChecks::Authoring) {
			return;
		}
		const auto finest = static_cast<uint8_t>(std::max<size_t>(def.detailLevels.size(), 1) - 1);
		size_t					failing = 0;
		size_t					failingStops = 0;
		size_t					refused = 0;
		std::optional<uint32_t> firstRefused;
		uint32_t				most = 0;
		uint32_t				mostTurn = 0;
		std::optional<std::string> lostShape; // a view refused for a shape that tessellated to nothing, the first
		for (const uint32_t turn : rule12Turns(*def.parts, view.config())) {
			const ItemView built = buildItemMesh(def, turn, finest, view.config());
			if (built.refusal == ViewRefusal::LostShape && !lostShape.has_value()) {
				lostShape = built.error;
			}
			if (built.vertexCount < kMaxStopViewVertices) {
				continue;
			}
			++failing;
			failingStops += turn % kRule12StopQuanta == 0 ? 1 : 0;
			// A refused build stops counting once past the view limit, so only the turns under it have a count to compare.
			if (!built.error.empty()) {
				++refused;
				firstRefused = firstRefused.value_or(turn);
			} else if (built.vertexCount > most) {
				most = built.vertexCount;
				mostTurn = turn;
			}
		}
		if (lostShape.has_value()) {
			m_validationReport.add(Severity::Error, def.defName, "parts", "a view of it doesn't build: " + *lostShape);
		}
		if (failing > 0) {
			const auto degrees = [](uint32_t turn) {
				std::array<char, 32> text{};
				std::snprintf(text.data(), text.size(), "%g degrees", static_cast<double>(turn) * kTurnQuantumDegrees);
				return std::string(text.data());
			};
			const std::string worst = refused > 0 ? std::to_string(refused) + " of them pass the " + std::to_string(kMaxViewVertices) +
														" a view holds, which a game draws nothing for, the first at " + degrees(*firstRefused)
												  : "the most " + std::to_string(most) + " at " + degrees(mostTurn);
			m_validationReport.add(
				Severity::Error,
				def.defName,
				"parts",
				"its view at its finest level, " + detailLevelName(def, finest) + ", reaches " + std::to_string(kMaxStopViewVertices) + " vertices at " +
					std::to_string(failing) + " of the turns checked (" + std::to_string(failingStops) + " of the 24 stops); " + worst +
					"; a view stays under " + std::to_string(kMaxStopViewVertices) +
					" at every 15 degree stop and between them, so cut detail from its drawings or lower that level's density"
			);
		}
	}

	bool AssetRegistry::loadDefinitions(const std::string& xmlPath, AssetChecks checks) {
		stopSilhouettePrewarm(); // it adds to what a build reads
		namedFiles = {};
		std::vector<std::string> loadedNames;
		const bool				 loaded = parseDefinitions(xmlPath, checks, loadedNames);
		prewarmTreeVariants(loadedNames);
		checkCrops(loadedNames);
		return loaded;
	}

	bool AssetRegistry::parseDefinitions(const std::string& xmlPath, AssetChecks checks, std::vector<std::string>& loadedNames) {
		namespace fs = std::filesystem;

		pugi::xml_document	   doc;
		pugi::xml_parse_result result = doc.load_file(xmlPath.c_str());

		// Extract base folder from XML path for relative path resolution
		// Use fs::absolute() to ensure baseFolder is always an absolute path
		fs::path baseFolder = fs::absolute(xmlPath).parent_path();

		if (!result) {
			LOG_ERROR(Engine, "Failed to load XML: %s - %s", xmlPath.c_str(), result.description());
			return false;
		}

		pugi::xml_node root = doc.child("AssetDefinitions");
		if (!root) {
			LOG_ERROR(Engine, "Missing <AssetDefinitions> root element in %s", xmlPath.c_str());
			return false;
		}

		int loadedCount = 0;
		const size_t firstNew = loadedNames.size();
		for (pugi::xml_node defNode : root.children("AssetDef")) {
			AssetDefinition def;

			// Required fields
			def.defName = defNode.child_value("defName");
			if (def.defName.empty()) {
				LOG_WARNING(Engine, "Skipping asset definition with empty defName");
				continue;
			}

			def.label = defNode.child_value("label");
			if (def.label.empty()) {
				def.label = def.defName;
			}
			if (const pugi::xml_node noun = defNode.child("noun")) {
				def.noun = {.one = noun.attribute("one").value(), .other = noun.attribute("other").value()};
			}
			def.note = defNode.child_value("note");

			// Asset type and render/placement category
			def.assetType = parseAssetType(defNode.child_value("assetType"));
			def.role = parseAssetRole(defNode.child_value("role"));

			// Generator (for procedural assets)
			pugi::xml_node genNode = defNode.child("generator");
			if (genNode) {
				def.generatorName = genNode.child_value("name");
				def.scriptPath = genNode.child_value("scriptPath");
				if (!def.scriptPath.empty() &&
					!mayOpen(def.defName, "scriptPath", {.written = def.scriptPath, .folder = baseFolder, .shared = m_sharedScriptsPath})) {
					def.scriptPath.clear();
					def.scriptRefused = true;
				}
				// The kinds of mark the generator draws when its `mark` global names one: "chop", or "chop, harvest".
				std::string_view marks = genNode.child_value("marks");
				while (!marks.empty()) {
					const size_t		   end = marks.find_first_of(", \t\r\n");
					const std::string_view kind = marks.substr(0, end);
					if (!kind.empty() && !def.drawsMark(kind)) {
						def.marks.emplace_back(kind);
					}
					marks = end == std::string_view::npos ? std::string_view{} : marks.substr(end + 1);
				}

				// Parse generator parameters
				pugi::xml_node paramsNode = genNode.child("params");
				if (paramsNode) {
					for (pugi::xml_node param : paramsNode.children()) {
						def.params.setString(param.name(), param.child_value());
					}
				}
			}

			// SVG paths and world height (for simple assets)
			for (const pugi::xml_node svgNode : defNode.children("svgPath")) {
				const std::string svgPath = svgNode.child_value();
				if (svgPath.empty() || mayOpen(def.defName, "svgPath", {.written = svgPath, .folder = baseFolder, .shared = {}})) {
					def.svgPaths.push_back(svgPath);
				}
			}
			def.motionPath = defNode.child_value("motion"); // optional animation clips file
			if (!def.motionPath.empty() &&
				!mayOpen(def.defName, "motion", {.written = def.motionPath, .folder = baseFolder, .shared = m_sharedScriptsPath.parent_path()})) {
				def.motionPath.clear();
			}
			def.worldHeight = static_cast<float>(defNode.child("worldHeight").text().as_double(1.0));

			// Random placement rotation (XML in degrees -> radians). Default 0 = upright.
			constexpr float kDegToRad = 0.01745329252F;
			def.maxRandomRotation =
				static_cast<float>(defNode.child("randomRotation").text().as_double(0.0)) * kDegToRad;

			// Rendering settings
			pugi::xml_node renderNode = defNode.child("rendering");
			if (renderNode) {
				def.complexity = parseComplexity(renderNode.child_value("complexity"));
			}

			// Animation settings
			pugi::xml_node animNode = defNode.child("animation");
			if (animNode) {
				def.animation.enabled = true;
				def.animation.type = parseAnimationType(animNode.child_value("type"));
				def.animation.windResponse = static_cast<float>(animNode.child("windResponse").text().as_double(0.3));

				// Parse sway frequency range
				std::string swayStr = animNode.child_value("swayFrequency");
				if (!swayStr.empty()) {
					auto commaPos = swayStr.find(',');
					if (commaPos != std::string::npos) {
						try {
							def.animation.swayFrequencyMin = std::stof(swayStr.substr(0, commaPos));
							def.animation.swayFrequencyMax = std::stof(swayStr.substr(commaPos + 1));
						} catch (...) {
							// Keep defaults
						}
					} else {
						try {
							def.animation.swayFrequencyMin = std::stof(swayStr);
							def.animation.swayFrequencyMax = def.animation.swayFrequencyMin;
						} catch (...) {
							// Keep defaults
						}
					}
				}
			}

			// Placement settings - per-biome configuration
			pugi::xml_node placementNode = defNode.child("placement");
			if (placementNode) {
				if (const std::string pole = placementNode.child_value("pole"); pole == "north") {
					def.placement.pole = Pole::North;
				} else if (pole == "south") {
					def.placement.pole = Pole::South;
				}

				// Parse per-biome placement configs
				for (pugi::xml_node biomeNode : placementNode.children("biome")) {
					BiomePlacement bp;

					// Biome name (required)
					bp.biomeName = biomeNode.attribute("name").as_string();
					if (bp.biomeName.empty()) {
						LOG_WARNING(Engine, "Skipping biome placement with empty name");
						continue;
					}

					// Spawn chance
					bp.spawnChance = static_cast<float>(biomeNode.child("spawnChance").text().as_double(0.3));

					// Distribution type
					bp.distribution = parseDistribution(biomeNode.child_value("distribution"));

					// Clumping parameters (for Distribution::Clumped)
					pugi::xml_node clumpingNode = biomeNode.child("clumping");
					if (clumpingNode) {
						parseIntRange(clumpingNode.child_value("clumpSize"), bp.clumping.clumpSizeMin, bp.clumping.clumpSizeMax, 3, 12);
						parseFloatRange(
							clumpingNode.child_value("clumpRadius"), bp.clumping.clumpRadiusMin, bp.clumping.clumpRadiusMax, 0.5F, 2.0F
						);
						parseFloatRange(
							clumpingNode.child_value("clumpSpacing"), bp.clumping.clumpSpacingMin, bp.clumping.clumpSpacingMax, 3.0F, 8.0F
						);
					}

					// Spacing parameters (for Distribution::Spaced)
					pugi::xml_node spacingNode = biomeNode.child("spacing");
					if (spacingNode) {
						bp.spacing.minDistance = static_cast<float>(spacingNode.child("minDistance").text().as_double(2.0));
					}

					// Surface proximity (e.g., <biome name="Wetland" near="Water" distance="2">)
					bp.nearSurface = biomeNode.attribute("near").as_string();
					bp.nearDistance = biomeNode.attribute("distance").as_float(0.0F);

					def.placement.biomes.push_back(std::move(bp));
				}

				// Parse groups (self-declared group membership)
				pugi::xml_node groupsNode = placementNode.child("groups");
				if (groupsNode) {
					for (pugi::xml_node groupNode : groupsNode.children("group")) {
						const char* groupName = groupNode.text().as_string();
						if (groupName != nullptr && groupName[0] != '\0') {
							def.placement.groups.push_back(groupName);
						}
					}
				}

				// Parse relationships (entity-to-entity spawn rules)
				pugi::xml_node relationshipsNode = placementNode.child("relationships");
				if (relationshipsNode) {
					for (pugi::xml_node relNode : relationshipsNode.children()) {
						PlacementRelationship rel;
						rel.kind = parseRelationshipKind(relNode.name());
						rel.distance = relNode.attribute("distance").as_float(5.0F);

						// Parse target (defName, group, or type="same")
						if (relNode.attribute("defName")) {
							rel.target.type = EntityRef::Type::DefName;
							rel.target.value = relNode.attribute("defName").as_string();
						} else if (relNode.attribute("group")) {
							rel.target.type = EntityRef::Type::Group;
							rel.target.value = relNode.attribute("group").as_string();
						} else if (std::string(relNode.attribute("type").as_string()) == "same") {
							rel.target.type = EntityRef::Type::Same;
						}

						// Kind-specific attributes
						if (rel.kind == RelationshipKind::Affinity) {
							rel.strength = relNode.attribute("strength").as_float(1.5F);
						} else if (rel.kind == RelationshipKind::Avoids) {
							// A penalty only lowers the chance; only affinities raise it, so PlantPlacement bounds a
							// spot's chance by the affinities alone
							rel.penalty = std::clamp(relNode.attribute("penalty").as_float(0.5F), 0.0F, 1.0F);
						} else if (rel.kind == RelationshipKind::Requires) {
							std::string effect = relNode.attribute("effect").as_string();
							rel.required = (effect == "required");
						}

						def.placement.relationships.push_back(rel);
					}
				}
			}

			// Variant count; an SVG ground def's SVG list is its variant list
			const bool isGround = def.role == AssetRole::Ground;
			def.variantCount = static_cast<uint32_t>(defNode.child("variantCount").text().as_uint(isGround ? kGroundDefaultVariantCount : 1));
			if (isGround && def.assetType == AssetType::Simple) {
				def.variantCount = static_cast<uint32_t>(def.svgPaths.size());
			}
			if (isGround) {
				parseGroundParams(defNode, def);
			}

			std::vector<TreeDefIssue> treeIssues;
			def.ageClasses = readAgeClasses(defNode, treeIssues);
			def.cultivation = readCultivation(defNode, def.ageClasses, treeIssues);
			if (const std::optional<PlacementScale> scale = readPlacementScale(defNode, treeIssues); scale.has_value()) {
				def.placement.scale = *scale;
			}
			if (const std::optional<uint16_t> pitch = readSamplePitch(defNode, treeIssues); pitch.has_value()) {
				def.placement.samplePitch = *pitch;
			}
			if (const std::optional<float> crown = readCrownSpacing(defNode, treeIssues); crown.has_value()) {
				def.placement.crownSpacing = *crown;
			}
			def.detailLevels = readDetailLevels(defNode, treeIssues);
			for (const TreeDefIssue& issue : treeIssues) {
				LOG_WARNING(
					Engine,
					"AssetDef '%s' <%s> %s ('%s'); ignoring the block",
					def.defName.c_str(),
					issue.field.c_str(),
					issue.message.c_str(),
					issue.value.c_str()
				);
			}

			// Item category (for storage matching and UI grouping)
			std::string categoryStr = defNode.child_value("category");
			if (!categoryStr.empty()) {
				if (const std::optional<ItemCategory> category = itemCategoryFromName(categoryStr)) {
					def.category = *category;
				} else {
					LOG_WARNING(Engine, "Unknown item category '%s' in %s", categoryStr.c_str(), def.defName.c_str());
				}
			}

			// Hands required to carry (default 1, use 2 for large items like furniture)
			def.handsRequired = static_cast<uint8_t>(defNode.child("handsRequired").text().as_uint(1));

			// Tool type this item provides (e.g. "Axe" enables chopping); empty = not a tool
			def.toolType = defNode.child_value("toolType");

			// A capability's quality (a sittable's `comfort`): a number from 0 to 100, kQualityDefault when left out. Anything else is a
			// load error and the capability is dropped, so a bad value never stands in as some other quality.
			const auto readQuality = [&](pugi::xml_node node, const char* name = "quality") -> std::optional<float> {
				const pugi::xml_attribute attribute = node.attribute(name);
				if (!attribute) {
					return kQualityDefault;
				}
				const std::optional<float> quality = parseConfigNumber(attribute.as_string());
				if (quality.has_value() && *quality >= kQualityLowest && *quality <= kQualityHighest) {
					return quality;
				}
				const std::string message = std::string("<") + node.name() + "> " + name + " must be a number from 0 to 100, got \"" +
											attribute.as_string() + "\"; the capability is dropped";
				LOG_ERROR(Engine, "AssetDef '%s' %s", def.defName.c_str(), message.c_str());
				m_validationReport.add(Severity::Error, def.defName, name, message, attribute.as_string());
				return std::nullopt;
			};

			// Item properties (for entities that can be carried/stored)
			pugi::xml_node itemNode = defNode.child("item");
			if (itemNode) {
				ItemProperties itemProps;
				itemProps.stackSize = itemNode.child("stackSize").text().as_uint(1);
				itemProps.massKg = itemNode.child("mass").text().as_float(1.0F);
				if (const pugi::xml_node colorNode = itemNode.child("color")) {
					const std::string				  written = colorNode.text().as_string();
					const std::string				  name = colorNode.attribute("name").as_string();
					const std::optional<cedar::Color> value = parseRgbHexColor(written);
					const auto						  refuseColor = [&](const std::string& message) {
						 LOG_ERROR(Engine, "AssetDef '%s' %s", def.defName.c_str(), message.c_str());
						 m_validationReport.add(Severity::Error, def.defName, "color", message, written);
					};
					if (!value.has_value()) {
						refuseColor("<item> <color> must be #RRGGBB, got \"" + written + "\", in " + xmlPath);
					} else if (name.find_first_not_of(" \t\r\n") == std::string::npos) {
						refuseColor("<item> <color> needs a 'name', what the colour is called, in " + xmlPath);
					} else {
						itemProps.color = ItemProperties::Color{.name = name, .value = *value};
						if (def.params.has("color")) {
							refuseColor("its script is given the <item>'s <color>, so <params> has no <color>, in " + xmlPath);
						}
						def.params.setString("color", written);
					}
				}

				for (const pugi::xml_node effectNode : itemNode.children("effect")) {
					const std::string		   name = effectNode.attribute("name").as_string();
					const std::string		   written = effectNode.attribute("factor").as_string();
					const std::optional<float> factor = parseConfigNumber(written);
					const bool isRepeated = std::ranges::find(itemProps.effectFactors, name, &ItemProperties::EffectFactor::name) != itemProps.effectFactors.end();
					if (name.empty() || !factor.has_value() || *factor < 0.0F || isRepeated) {
						const std::string message = "<item> <effect> needs a 'name' no other has and a 'factor' of 0 or more, in " + xmlPath;
						LOG_ERROR(Engine, "AssetDef '%s' %s", def.defName.c_str(), message.c_str());
						m_validationReport.add(Severity::Error, def.defName, "effect", message, written);
						continue;
					}
					itemProps.effectFactors.push_back({.name = name, .factor = *factor});
				}

				// Parse edible capability within item
				pugi::xml_node edibleNode = itemNode.child("edible");
				if (edibleNode) {
					if (const std::optional<float> quality = readQuality(edibleNode)) {
						EdibleCapability edible;
						edible.nutrition = edibleNode.attribute("nutrition").as_float(0.3F);
						edible.quality = *quality;
						edible.spoilable = edibleNode.attribute("spoilable").as_bool(false);
						itemProps.edible = edible;
					}
				}

				def.itemProperties = itemProps;
			}

			// Capabilities - what actions can be performed on/with this entity
			pugi::xml_node capabilitiesNode = defNode.child("capabilities");
			if (capabilitiesNode) {
				// Edible capability
				pugi::xml_node edibleNode = capabilitiesNode.child(capabilityName(CapabilityType::Edible));
				if (edibleNode) {
					if (const std::optional<float> quality = readQuality(edibleNode)) {
						EdibleCapability edible;
						edible.nutrition = edibleNode.attribute("nutrition").as_float(0.3F);
						edible.quality = *quality;
						edible.spoilable = edibleNode.attribute("spoilable").as_bool(false);
						def.capabilities.edible = edible;
					}
				}

				// Drinkable capability
				pugi::xml_node drinkableNode = capabilitiesNode.child(capabilityName(CapabilityType::Drinkable));
				if (drinkableNode) {
					if (const std::optional<float> quality = readQuality(drinkableNode)) {
						def.capabilities.drinkable = DrinkableCapability{.quality = *quality};
					}
				}

				// Sleepable capability
				pugi::xml_node sleepableNode = capabilitiesNode.child(capabilityName(CapabilityType::Sleepable));
				if (sleepableNode) {
					if (const std::optional<float> quality = readQuality(sleepableNode)) {
						SleepableCapability sleepable;
						sleepable.quality = *quality;
						sleepable.recoveryMultiplier = sleepableNode.attribute("recoveryMultiplier").as_float(1.0F);
						def.capabilities.sleepable = sleepable;
					}
				}

				// Toilet capability
				pugi::xml_node toiletNode = capabilitiesNode.child(capabilityName(CapabilityType::Toilet));
				if (toiletNode) {
					ToiletCapability toilet;
					toilet.hygieneBonus = toiletNode.attribute("hygieneBonus").as_bool(false);
					def.capabilities.toilet = toilet;
				}

				// Waste capability (marker for bio piles)
				pugi::xml_node wasteNode = capabilitiesNode.child(capabilityName(CapabilityType::Waste));
				if (wasteNode) {
					def.capabilities.waste = WasteCapability{};
				}

				// Carryable capability (ground items like stones)
				// In unified model, the entity's defName IS the item - no separate itemDefName needed
				pugi::xml_node carryableNode = capabilitiesNode.child(capabilityName(CapabilityType::Carryable));
				if (carryableNode) {
					CarryableCapability carryable;
					carryable.quantity = carryableNode.attribute("quantity").as_uint(1);
					def.capabilities.carryable = carryable;
				}

				// Harvestable capability (bushes, plants that yield resources)
				pugi::xml_node harvestableNode = capabilitiesNode.child(capabilityName(CapabilityType::Harvestable));
				if (harvestableNode) {
					std::string yieldName = harvestableNode.attribute("yield").as_string("");
					std::string becomes = harvestableNode.attribute("becomes").as_string("");
					if (yieldName.empty() && becomes.empty()) {
						LOG_WARNING(
							Engine,
							"AssetDef '%s' has <harvestable> with neither 'yield' nor 'becomes'; skipping capability",
							def.defName.c_str()
						);
					} else {
						HarvestableCapability harvestable;
						harvestable.becomes = std::move(becomes);
						harvestable.yieldDefName = yieldName;
						harvestable.amountMin = yieldName.empty() ? 0U : harvestableNode.attribute("amountMin").as_uint(1);
						harvestable.amountMax = yieldName.empty() ? 0U : harvestableNode.attribute("amountMax").as_uint(3);

						// Validate amountMax >= amountMin (swap if reversed to avoid invalid distribution)
						if (harvestable.amountMax < harvestable.amountMin) {
							LOG_WARNING(
								Engine,
								"AssetDef '%s' harvestable: amountMax (%u) < amountMin (%u); swapping values",
								def.defName.c_str(),
								harvestable.amountMax,
								harvestable.amountMin
							);
							std::swap(harvestable.amountMin, harvestable.amountMax);
						}

						harvestable.durability = harvestableNode.attribute("durability").as_float(40.0F);
						harvestable.destructive = harvestableNode.attribute("destructive").as_bool(true);
						harvestable.regrowthTime = harvestableNode.attribute("regrowthTime").as_float(0.0F);
						harvestable.totalResourceMin = harvestableNode.attribute("totalResourceMin").as_uint(0);
						harvestable.totalResourceMax = harvestableNode.attribute("totalResourceMax").as_uint(0);
						harvestable.requiredToolType = harvestableNode.attribute("requiresTool").as_string("");
						harvestable.orderKind = harvestableNode.attribute("order").as_string("");

						// Validate totalResourceMax >= totalResourceMin
						if (harvestable.totalResourceMax < harvestable.totalResourceMin) {
							LOG_WARNING(
								Engine,
								"AssetDef '%s' harvestable: totalResourceMax (%u) < totalResourceMin (%u); swapping",
								def.defName.c_str(),
								harvestable.totalResourceMax,
								harvestable.totalResourceMin
							);
							std::swap(harvestable.totalResourceMin, harvestable.totalResourceMax);
						}

						// Validate mutually exclusive harvesting modes:
						// - Resource pool: totalResourceMin/Max > 0
						// - Destructive: destructive = true
						// - Regrowth: regrowthTime > 0
						// Combinations are ambiguous - resource pool takes priority at runtime
						const bool hasResourcePool = (harvestable.totalResourceMin > 0U) || (harvestable.totalResourceMax > 0U);
						const bool hasDestructiveOrRegrowth = harvestable.destructive || (harvestable.regrowthTime > 0.0F);
						if (hasResourcePool && hasDestructiveOrRegrowth) {
							LOG_WARNING(
								Engine,
								"AssetDef '%s' harvestable: totalResourceMin/Max specified with destructive=true "
								"or regrowthTime>0; these modes are mutually exclusive (resource pool takes priority)",
								def.defName.c_str()
							);
						}

						def.capabilities.harvestable = harvestable;
					}
				}

				// Craftable capability (crafting stations)
				pugi::xml_node craftableNode = capabilitiesNode.child(capabilityName(CapabilityType::Craftable));
				if (craftableNode) {
					def.capabilities.craftable = CraftableCapability{};
				}

				if (capabilitiesNode.child(capabilityName(CapabilityType::Washable))) {
					def.capabilities.washable = WashableCapability{};
				}

				if (const pugi::xml_node sittableNode = capabilitiesNode.child(capabilityName(CapabilityType::Sittable))) {
					if (const std::optional<float> comfort = readQuality(sittableNode, "comfort")) {
						def.capabilities.sittable = SittableCapability{.comfort = *comfort};
					}
				}

				// Huntable capability (a creature a hunt kills)
				if (const pugi::xml_node huntableNode = capabilitiesNode.child(capabilityName(CapabilityType::Huntable))) {
					const std::string yieldName = huntableNode.attribute("yield").as_string("");
					if (yieldName.empty()) {
						LOG_WARNING(
							Engine, "AssetDef '%s' has <huntable> without valid 'yield' attribute; skipping capability", def.defName.c_str()
						);
					} else {
						def.capabilities.huntable = HuntableCapability{
							.yieldDefName = yieldName, .durability = huntableNode.attribute("durability").as_float(40.0F)
						};
					}
				}

				// Storage capability (containers)
				pugi::xml_node storageNode = capabilitiesNode.child(capabilityName(CapabilityType::Storage));
				if (storageNode) {
					StorageCapability storage;
					storage.maxCapacity = storageNode.child("capacity").text().as_uint(50);

					// Only a <storage> with no <acceptedCategories> holds every category. A list the loader can't read
					// whole is an error, never a shorter list, since an empty one would read as every category.
					const auto refuse = [&](const std::string& message, const std::string& written) {
						LOG_ERROR(Engine, "AssetDef '%s' %s", def.defName.c_str(), message.c_str());
						m_validationReport.add(Severity::Error, def.defName, "storage", message, written);
					};
					int lists = 0;
					for (const pugi::xml_node child : storageNode.children()) {
						if (child.type() != pugi::node_element) {
							continue;
						}
						const std::string name = child.name();
						if (name == "acceptedCategories") {
							++lists;
						} else if (name != "capacity") {
							refuse("<storage> has an unknown element <" + name + ">", name);
						}
					}
					if (lists > 1) {
						refuse("<storage> has more than one <acceptedCategories>", std::to_string(lists));
					}
					if (const pugi::xml_node listNode = storageNode.child("acceptedCategories")) {
						int listed = 0;
						for (const pugi::xml_node child : listNode.children()) {
							if (child.type() != pugi::node_element) {
								continue;
							}
							const std::string name = child.name();
							if (name != "category") {
								refuse("<acceptedCategories> has an unknown element <" + name + ">", name);
								continue;
							}
							++listed;
							const std::string categoryName = child.text().as_string();
							if (const std::optional<ItemCategory> category = itemCategoryFromName(categoryName)) {
								storage.acceptedCategories.push_back(*category);
							} else {
								refuse(
									"<storage> accepts an unknown category '" + categoryName + "' (" + itemCategoryNameList() + ")",
									categoryName
								);
							}
						}
						if (listed == 0) {
							refuse("<acceptedCategories> lists no <category>; a <storage> without the element holds every category", "");
						}
					}
					def.capabilities.storage = storage;
				}
			}

			// Collision shape - optional physical footprint for navmesh/collision
			pugi::xml_node collisionNode = defNode.child("collision");
			if (collisionNode) {
				pugi::xml_node rectNode = collisionNode.child("rect");
				pugi::xml_node polygonNode = collisionNode.child("polygon");

				if (rectNode) {
					const float minX = rectNode.attribute("minX").as_float(0.0F);
					const float minY = rectNode.attribute("minY").as_float(0.0F);
					const float maxX = rectNode.attribute("maxX").as_float(0.0F);
					const float maxY = rectNode.attribute("maxY").as_float(0.0F);
					if (maxX > minX && maxY > minY) {
						CollisionShape rect;
						rect.type			   = CollisionShapeType::Rect;
						rect.offsetMeters	   = {(minX + maxX) * 0.5F, (minY + maxY) * 0.5F};
						rect.halfExtentsMeters = {(maxX - minX) * 0.5F, (maxY - minY) * 0.5F};
						def.setCollisionAllClasses(rect);
					} else {
						LOG_WARNING(Engine, "AssetDef '%s' <collision><rect> is degenerate (max <= min); ignoring", def.defName.c_str());
					}
				} else if (polygonNode) {
					CollisionShape polygon;
					for (pugi::xml_node ptNode : polygonNode.children("point")) {
						polygon.pointsMeters.push_back({
							ptNode.attribute("x").as_float(0.0F),
							ptNode.attribute("y").as_float(0.0F),
						});
					}
					if (polygon.pointsMeters.size() < 3) {
						LOG_WARNING(
							Engine,
							"AssetDef '%s' <collision><polygon> has fewer than 3 points (%zu); ignoring",
							def.defName.c_str(),
							polygon.pointsMeters.size()
						);
					} else {
						polygon.type = CollisionShapeType::Polygon;
						def.setCollisionAllClasses(polygon);
					}
				} else {
					LOG_WARNING(Engine, "AssetDef '%s' has <collision> with no valid <rect> or <polygon>; ignoring", def.defName.c_str());
				}
			}

			if (def.assetType == AssetType::Parts) {
				loadParts(defNode, baseFolder, def, checks);
			} else {
				if (defNode.child("usePose")) {
					m_validationReport.add(
						Severity::Error, def.defName, "usePose", "<usePose> is for a parts def (<assetType>parts</assetType>), the items a creature uses"
					);
				}
				if (def.isPlacedItem()) {
					m_validationReport.add(
						Severity::Error, def.defName, "assetType",
						"a station, storage, or furniture is placed by the player, so it is a parts def (<assetType>parts</assetType>); it can't be placed"
					);
				}
			}

			if (def.assetType == AssetType::Garment) {
				def.garment = loadGarment(defNode, xmlPath, def.defName, m_validationReport);
			} else if (defNode.child("garment")) {
				m_validationReport.add(
					Severity::Error, def.defName, "garment", "<garment> is for a garment def (<assetType>garment</assetType>)", xmlPath
				);
			}
			if (def.assetType == AssetType::Figure) {
				if (const pugi::xml_node figureNode = defNode.child("figure")) {
					bool usable = true;
					for (const char* file : {"skeleton", "body", "clips", "face", "hair"}) {
						const std::string written = figureNode.attribute(file).value();
						usable = (written.empty() || mayOpen(def.defName, file, {.written = written, .folder = baseFolder, .shared = {}})) && usable;
					}
					if (usable) {
						def.figure = loadFigure(defNode, baseFolder, def.defName, m_validationReport);
					}
				} else {
					m_validationReport.add(Severity::Error, def.defName, "figure", "a figure def (<assetType>figure</assetType>) has a <figure>");
				}
			} else if (defNode.child("figure")) {
				m_validationReport.add(Severity::Error, def.defName, "figure", "<figure> is for a figure def (<assetType>figure</assetType>)");
			}

			// Store base folder for relative path resolution
			def.baseFolder = baseFolder;

			// Store definition
			loadedNames.push_back(def.defName);
			definitions[def.defName] = std::move(def);
			loadedCount++;
		}

		// Eager collision capture: procedural generators can emit their collision
		// footprint via asset:setCollisionRect, which only surfaces when the script
		// runs. Run each such script once now (generateAsset does NOT tessellate, so
		// this is cheap) so nav/collision see the rect at load instead of racing the
		// first lazy render. XML <collision> always wins; skip capture when set. Ground tiles
		// never collide, and their generators are the heaviest scripts, so they are skipped too.
		// A def with <ageClasses> is skipped as well: prewarmTreeVariants takes each class's rect
		// from the variant 0 it generates anyway, after the whole load has parsed.
		for (size_t n = firstNew; n < loadedNames.size(); ++n) {
			auto it = definitions.find(loadedNames[n]);
			if (it == definitions.end()) {
				continue;
			}
			const std::string& name = it->first;
			AssetDefinition& def = it->second;
			if (def.collisionFor(0).blocks() || def.assetType != AssetType::Procedural || def.role == AssetRole::Ground ||
				!def.ageClasses.empty()) {
				continue;
			}
			GeneratedAsset tmp;
			std::string	   scriptError;
			if (!generateAsset(name, 0, tmp, {}, &scriptError)) {
				if (scriptMissing(def)) {
					continue; // AssetValidator, or the parse, reports it
				}
				m_validationReport.add(Severity::Error, name, "generator", "its generator failed: " + scriptError, def.scriptPath);
				continue;
			}
			if (tmp.emittedCollision.has_value()) {
				def.setCollision(0, *tmp.emittedCollision);
			}
		}

		// Each simple asset's drawing is read here as its template will be, so one the game can't draw is an error of the
		// load. It may author its collider in <metadata>, which wins over any XML <collision> (documented precedence: SVG
		// metadata is the authoritative home for SVG assets), and nav reads collision without forcing a render. Ground
		// tiles never collide, and AssetValidator reads their drawings.
		for (size_t n = firstNew; n < loadedNames.size(); ++n) {
			auto it = definitions.find(loadedNames[n]);
			if (it == definitions.end()) {
				continue;
			}
			AssetDefinition& def = it->second;
			checkMarks(def);
			if (def.assetType != AssetType::Simple || def.svgPaths.empty() || def.role == AssetRole::Ground) {
				continue;
			}
			const std::filesystem::path file = def.resolvePath(def.svgPaths.front());
			if (std::error_code ignored; def.svgPaths.front().empty() || !std::filesystem::exists(file, ignored)) {
				continue; // AssetValidator reports it
			}
			const SimpleSvg svg = readSimpleSvg(file, def.worldHeight);
			if (!svg.problem.empty()) {
				m_validationReport.add(Severity::Error, def.defName, "svgPath", def.svgPaths.front() + " " + svg.problem, file.string());
				continue;
			}
			const SvgCollider collider = collisionFromSvgMetadata(svg);
			if (!collider.problem.empty()) {
				const bool hasOwn = def.collisionFor(0).blocks();
				m_validationReport.add(
					hasOwn ? Severity::Warning : Severity::Error,
					def.defName,
					"collision",
					def.svgPaths.front() + " " + collider.problem + (hasOwn ? "; the def's own <collision> is used" : ""),
					file.string()
				);
			}
			if (collider.shape.has_value()) {
				def.setCollisionAllClasses(*collider.shape);
			}
		}

		// Eager motion resolution (simple assets declaring a <motion> file): resolve and cache now, so the animation system
		// finds it ready and what is wrong in it is an error of the load.
		for (size_t n = firstNew; n < loadedNames.size(); ++n) {
			auto it = definitions.find(loadedNames[n]);
			if (it == definitions.end() || it->second.motionPath.empty()) {
				continue;
			}
			MotionDef					motion = resolveMotion(it->second, m_validationReport);
			std::lock_guard<std::mutex> lock(m_motionCacheMutex);
			m_motionCache.insert_or_assign(it->first, std::move(motion));
		}

		// Every shape set so far counts now, so no later early return in a load leaves the reach short;
		// prewarmTreeVariants records the aged defs' shapes it sets.
		admitCollisionShapes({loadedNames.begin() + static_cast<std::ptrdiff_t>(firstNew), loadedNames.end()});

		LOG_DEBUG(Engine, "Loaded %d asset definitions from %s", loadedCount, xmlPath.c_str());
		return loadedCount > 0;
	}

	size_t AssetRegistry::loadDefinitionsFromFolders(
		const std::vector<std::string>& folderPaths, AssetChecks checks, const std::function<void(int)>& onProgress
	) {
		stopSilhouettePrewarm(); // it adds to what a build reads
		namespace fs = std::filesystem;

		// Record load-blocking failures in the report too: in async mode the splash
		// observes done==true and then reads getValidationReport() to gate, so an
		// early return must leave the report reflecting the failure, not stale state.
		for (const std::string& folderPath : folderPaths) {
			if (!fs::exists(folderPath)) {
				LOG_ERROR(Engine, "Asset definitions folder not found: %s", folderPath.c_str());
				m_validationReport.issues.clear();
				m_validationReport.add(Severity::Error, "", "", "Asset definitions folder not found", folderPath);
				return 0;
			}

			if (!fs::is_directory(folderPath)) {
				LOG_ERROR(Engine, "Path is not a directory: %s", folderPath.c_str());
				m_validationReport.issues.clear();
				m_validationReport.add(Severity::Error, "", "", "Asset path is not a directory", folderPath);
				return 0;
			}
		}

		m_validationReport.issues.clear();
		// A load keeps the config that ran before a file it can't take, and says so beside the problem.
		const bool keptRunning = GameViewConfig::Get().loaded();
		for (const std::string& problem : GameViewConfig::Get().problems()) {
			m_validationReport.add(
				Severity::Error, "", "view", keptRunning ? problem + "; the running view config is kept" : problem, kViewConfigFile
			);
		}
		namedFiles = {};
		size_t totalLoaded = 0;
		size_t filesProcessed = 0;
		std::vector<std::string> loadedNames;

		for (const std::string& folderPath : folderPaths) {
			// Recursively iterate through all files in the folder
			// Only load "primary" XML files that match the FolderName/FolderName.xml pattern
			try {
				for (const auto& entry : fs::recursive_directory_iterator(folderPath)) {
					if (!entry.is_regular_file()) {
						continue;
					}

					// Only process .xml files
					if (entry.path().extension() != ".xml") {
						continue;
					}
					if (!systemEncodes(entry.path())) {
						continue; // AssetValidator reports it
					}

					// Check if this is a primary XML file (FolderName/FolderName.xml pattern)
					// This prevents loading helper XMLs or non-primary definition files
					std::string filename = entry.path().stem().string();
					std::string parentFolder = entry.path().parent_path().filename().string();
					if (filename != parentFolder) {
						LOG_DEBUG(
							Engine,
							"Skipping non-primary XML: %s (filename '%s' != parent '%s')",
							entry.path().string().c_str(),
							filename.c_str(),
							parentFolder.c_str()
						);
						continue;
					}

					filesProcessed++;
					size_t beforeCount = definitions.size();

					if (parseDefinitions(entry.path().string(), checks, loadedNames)) {
						size_t loaded = definitions.size() - beforeCount;
						totalLoaded += loaded;
						LOG_DEBUG(Engine, "Loaded %zu definitions from %s", loaded, entry.path().string().c_str());
						if (onProgress) {
							onProgress(static_cast<int>(definitions.size()));
						}
					}
				}
			} catch (const std::system_error& e) { // a filesystem_error, or a path the system's encoding can't hold
				LOG_ERROR(Engine, "Filesystem error scanning '%s': %s", folderPath.c_str(), e.what());
				m_validationReport.issues.clear();
				m_validationReport.add(Severity::Error, "", "", std::string("Filesystem error scanning assets: ") + e.what(), folderPath);
				return totalLoaded;
			}
		}

		LOG_INFO(
			Engine, "Asset folder scan complete: %zu definitions from %zu XML files in %zu folder(s)", totalLoaded, filesProcessed, folderPaths.size()
		);

		// Build group index from loaded definitions
		buildGroupIndex();

		// Build string interning index for memory-efficient storage
		buildDefNameIndex();

		checkFigureReferences(definitions, m_validationReport);
		cutGarments(definitions, m_validationReport);
		for (auto& [name, def] : definitions) {
			if (def.garment == nullptr) {
				continue;
			}
			// Its picture is cut for the levels of the figure it fits.
			if (const AssetDefinition* wearer = getDefinition(def.garment->fits); wearer != nullptr && wearer->figure != nullptr) {
				def.detailLevels = wearer->figure->detailLevels;
			}
		}
		checkCovers();
		checkSeats();

		// Validate on load so the game (at launch) and the Asset Manager share one
		// report, after what loading itself found (a collision polygon the nav mesh can't take).
		// No GL; safe on the load worker thread.
		const ValidationReport validated = AssetValidator::validate(std::vector<fs::path>(folderPaths.begin(), folderPaths.end()), m_sharedScriptsPath);
		m_validationReport.issues.insert(m_validationReport.issues.end(), validated.issues.begin(), validated.issues.end());
		prewarmTreeVariants(loadedNames);
		checkCrops(loadedNames);
		LOG_INFO(
			Engine, "Asset validation: %d error(s), %d warning(s)", m_validationReport.errorCount(), m_validationReport.warningCount()
		);

		return totalLoaded;
	}

	void AssetRegistry::beginLoadAsync(const std::vector<std::string>& folderPaths, AssetChecks checks, std::function<void()> afterDefinitions) {
		if (m_loadThread.joinable()) {
			m_loadThread.join();
		}
		m_loadProgress.defsLoaded.store(0);
		m_loadProgress.done.store(false);
		m_loadProgress.started.store(true, std::memory_order_release);

		m_loadThread = std::thread([this, folderPaths, checks, afterDefinitions = std::move(afterDefinitions)]() {
			loadDefinitionsFromFolders(folderPaths, checks, [this](int loaded) { m_loadProgress.defsLoaded.store(loaded); });
			if (afterDefinitions) {
				afterDefinitions();
			}
			// Release so a reader that observes done (acquire) sees all the writes the worker
			// made to definitions, indices, the validation report, and afterDefinitions' loads.
			m_loadProgress.done.store(true, std::memory_order_release);
		});
	}

	AssetRegistry::~AssetRegistry() {
		if (m_loadThread.joinable()) {
			m_loadThread.join();
		}
		stopSilhouettePrewarm();
	}

	std::string AssetRegistry::labelOf(const std::string& defName) const {
		const AssetDefinition* def = getDefinition(defName);
		return def != nullptr && !def->label.empty() ? def->label : defName;
	}

	const AssetDefinition* AssetRegistry::getDefinition(const std::string& defName) const {
#ifdef DEVELOPMENT_BUILD
		if (m_countingNameLookups.load(std::memory_order_relaxed)) {
			m_nameLookups.fetch_add(1, std::memory_order_relaxed);
		}
#endif
		auto it = definitions.find(defName);
		if (it != definitions.end()) {
			return &it->second;
		}
		return nullptr;
	}

	const AssetDefinition* AssetRegistry::getDefinitionById(uint32_t id) const {
		return id < m_idToDefinition.size() ? m_idToDefinition[id] : nullptr;
	}

	namespace {
		/// "Flora_TreeOak age class 'mature' variant 3", or "Flora_TreePine variant 3" without age classes.
		std::string describeTemplate(const AssetDefinition& def, TreeTraits traits, uint8_t level) {
			std::string out = def.defName;
			if (!def.ageClasses.empty()) {
				out += " age class '" + def.ageClasses[traits.ageClass].name + "'";
			}
			out += " variant " + std::to_string(traits.variant);
			if (level < def.detailLevels.size()) {
				char density[32];
				std::snprintf(density, sizeof(density), " at %g px/m", static_cast<double>(def.detailLevels[level]));
				out += density;
			}
			return out;
		}

		/// Farthest vertex from the template origin, in meters.
		float meshReach(const cedar::TessellatedMesh& mesh) {
			float reachSq = 0.0F;
			for (const auto& v : mesh.vertices) {
				reachSq = std::max(reachSq, (v.x * v.x) + (v.y * v.y));
			}
			return std::sqrt(reachSq);
		}

		float meshHeight(const cedar::TessellatedMesh& mesh) {
			if (mesh.vertices.empty()) {
				return 0.0F;
			}
			float minY = mesh.vertices.front().y;
			float maxY = minY;
			for (const auto& v : mesh.vertices) {
				minY = std::min(minY, v.y);
				maxY = std::max(maxY, v.y);
			}
			return maxY - minY;
		}

		// The smallest scale an instance of a def stands at: the low end of its placement range, or 1
		// (what the player places and dev spawn makes) when that is smaller.
		float smallestPlacedScale(const PlacementScale& range) {
			float smallest = 1.0F;
			for (const float bound : {std::abs(range.min), std::abs(range.max)}) {
				if (bound > 0.0F) {
					smallest = std::min(smallest, bound);
				}
			}
			return smallest;
		}

		// The floor, in mm, on a collision polygon's point spacing and on the gap between its edges,
		// checked on its points rounded to the mm. Rounding moves a point at most 0.71 mm (half a mm on
		// each axis), so 3 mm rounded is over 1.58 mm as authored, and an instance's own rounding (another
		// 0.71 mm a point) still leaves two points distinct and two edges uncrossed in the nav mesh.
		constexpr std::int64_t kMinCollisionPolygonGapMm = 3;

		geometry::Ring collisionPolygonMm(const CollisionShape& shape, float scale) {
			geometry::Ring ring;
			ring.reserve(shape.pointsMeters.size());
			const double toMm = static_cast<double>(scale) * static_cast<double>(geometry::kMillimetersPerMeter);
			for (const glm::vec2& point : shape.pointsMeters) {
				ring.push_back({std::llround(static_cast<double>(point.x) * toMm), std::llround(static_cast<double>(point.y) * toMm)});
			}
			return ring;
		}

		std::string formatted(const char* format, auto... values) {
			std::array<char, 256> buffer{};
			std::snprintf(buffer.data(), buffer.size(), format, values...);
			return buffer.data();
		}

		// Why a collision polygon can't be a nav mesh obstacle at `scale` (the smallest it is placed at),
		// empty when it can. The mesh takes a simple closed ring (no repeated closing point) with area
		// and no zero-length edge; its winding it normalises itself.
		std::string collisionPolygonProblem(const CollisionShape& shape, float scale) {
			const geometry::Ring ring = collisionPolygonMm(shape, scale);
			if (ring.size() < 3) {
				return formatted("has %zu points; it needs at least 3", ring.size());
			}
			if (const geometry::ConstraintResult spacing = geometry::minVertexSpacing(ring, kMinCollisionPolygonGapMm); !spacing.pass) {
				return formatted(
					"has points %zu and %zu %.1f mm apart at scale %.2f, under the %lld mm the nav mesh needs (a repeated closing point is one)",
					spacing.vertexIndex,
					spacing.otherIndex,
					spacing.measuredValue * 1000.0,
					static_cast<double>(scale),
					static_cast<long long>(kMinCollisionPolygonGapMm)
				);
			}
			if (const geometry::ConstraintResult simple = geometry::isSimple(ring); !simple.pass) {
				return formatted("crosses itself (edges %zu and %zu): it must be one simple outline", simple.vertexIndex, simple.otherIndex);
			}
			if (geometry::windingOrder(ring) == geometry::Winding::Degenerate) {
				return "has no area";
			}
			if (const geometry::ConstraintResult clearance = geometry::minEdgeClearance(ring, kMinCollisionPolygonGapMm); !clearance.pass) {
				return formatted(
					"has edges %zu and %zu %.1f mm apart at scale %.2f, under the %lld mm the nav mesh needs",
					clearance.vertexIndex,
					clearance.otherIndex,
					clearance.measuredValue * 1000.0,
					static_cast<double>(scale),
					static_cast<long long>(kMinCollisionPolygonGapMm)
				);
			}
			return {};
		}

		void raiseTo(std::atomic<float>& target, float value) {
			float current = target.load(std::memory_order_relaxed);
			while (value > current && !target.compare_exchange_weak(current, value, std::memory_order_relaxed)) {
			}
		}
	} // namespace

	size_t AssetRegistry::TemplateKeyHash::operator()(const TemplateKey& key) const {
		const size_t traits = (static_cast<size_t>(key.traits.ageClass) << 16U) | key.traits.variant;
		return (std::hash<std::string>{}(key.defName) ^ (traits * 0x9E3779B97F4A7C15ULL)) * 31U + std::hash<std::string>{}(key.mark) + std::hash<std::string>{}(key.material) * 17U;
	}

	std::optional<TreeTraits> AssetRegistry::templateTraits(const AssetDefinition& def, TreeTraits traits) {
		if (def.assetType != AssetType::Procedural || def.role == AssetRole::Groundcover) {
			return TreeTraits{};
		}
		if (def.ageClasses.empty()) {
			if (traits.ageClass != 0 || traits.variant >= std::max<uint32_t>(def.variantCount, 1U)) {
				return std::nullopt;
			}
			return traits;
		}
		if (traits.ageClass >= def.ageClasses.size() || traits.variant >= def.ageClasses[traits.ageClass].variants) {
			return std::nullopt;
		}
		return traits;
	}

	uint32_t AssetRegistry::generationSeed(const AssetDefinition& def, TreeTraits traits) {
		const bool singleVariant =
			def.ageClasses.empty() ? def.variantCount <= 1 : def.ageClasses.size() == 1 && def.ageClasses.front().variants <= 1;
		if (singleVariant) {
			return 0;
		}
		if (def.ageClasses.empty()) {
			return variantSeed(def.defName, traits.variant);
		}
		return variantSeed(def.defName + ":" + def.ageClasses[traits.ageClass].name, traits.variant);
	}

	TreeTraits AssetRegistry::matureTraits(const AssetDefinition& def) {
		if (def.cultivation.has_value()) {
			return {.ageClass = def.cultivation->ripe, .variant = 0};
		}
		for (size_t i = 0; i < def.ageClasses.size(); ++i) {
			if (def.ageClasses[i].name == "mature") {
				return {.ageClass = static_cast<uint8_t>(i), .variant = 0};
			}
		}
		return {};
	}

	AssetRegistry::BuiltTemplate AssetRegistry::buildTemplate(
		const AssetDefinition& def, TreeTraits traits, uint8_t level, std::string_view mark, const std::string& material
	) {
		BuiltTemplate			  out;
		cedar::TessellatedMesh mesh;

		// A parts def's template is its item view at turn 0, its strips joined (rotatable-placed-items 6.9).
		if (def.assetType == AssetType::Parts) {
			if (def.parts == nullptr) {
				out.error = def.defName + " has no parts";
				return out;
			}
			ItemView view = buildItemMesh(def, 0, level, GameViewConfig::Get().config());
			if (!view.error.empty()) {
				out.error = std::move(view.error);
				return out;
			}
			out.mesh = std::move(view.mesh);
			return out;
		}
		// A figure's mesh is one a pose (figure/FigureMesh.h): its template has no mesh and only names its def, which
		// is how the mover stream tells a figure with the one lookup it always made.
		if (def.assetType == AssetType::Figure) {
			return out;
		}
		if (def.assetType == AssetType::Garment) {
			const AssetDefinition* wearer = def.garment != nullptr ? getDefinition(def.garment->fits) : nullptr;
			if (wearer == nullptr || wearer->figure == nullptr || !GameViewConfig::Get().loaded()) {
				out.error = def.defName + " has no picture: " + (wearer == nullptr || wearer->figure == nullptr ? "the figure it fits did not load" : "no view config is loaded");
				return out;
			}
			mesh = buildGarmentPicture(*def.garment, garmentColors(*this, def.defName, material), *wearer->figure, level, GameViewConfig::Get().config());
			if (mesh.vertices.empty()) {
				out.error = def.defName + " draws nothing by itself";
				return out;
			}
			out.mesh = std::move(mesh);
			return out;
		}
		if (def.assetType == AssetType::Simple) {
			if (def.svgPaths.empty()) {
				LOG_ERROR(Engine, "Simple asset %s has no svgPath", def.defName.c_str());
				return out;
			}

			const SimpleSvg svg = readSimpleSvg(def.resolvePath(def.svgPaths.front()), def.worldHeight);
			if (!svg.problem.empty()) {
				out.error = def.defName + "'s " + def.svgPaths.front() + " " + svg.problem;
				return out;
			}
			LOG_INFO(Engine, "SVG '%s': worldHeight=%.2f, scaleFactor=%.4f", def.defName.c_str(), def.worldHeight, svg.frame.scaleFactor);

			// Tessellate each shape (baking solid/gradient per-vertex colors) in SVG space, then
			// move the whole mesh into the def's pivot frame. A mark group is drawn only in the template of its mark.
			for (const auto& shape : svg.shapes) {
				const std::string_view shapeMark = markKindOfId(shape.id);
				if (shapeMark.empty() || shapeMark == mark) {
					cedar::appendShapeMesh(shape, mesh);
				}
			}
			for (auto& v : mesh.vertices) {
				const glm::vec2 local = svg.frame.toPivotMeters({v.x, v.y});
				v.x					  = local.x;
				v.y					  = local.y;
			}

			if (mesh.vertices.empty()) {
				LOG_ERROR(Engine, "Failed to tessellate SVG asset: %s", def.defName.c_str());
				return out;
			}
		} else {
			GeneratedAsset asset;
			std::string scriptError;
			if (!generateAsset(def.defName, generationSeed(def, traits), asset, traits, &scriptError, level, mark)) {
				out.error = "Failed to generate " + describeTemplate(def, traits, level) + (scriptError.empty() ? "" : ": " + scriptError);
				LOG_ERROR(Engine, "%s", out.error.c_str());
				return out;
			}

			TessellatedPaths paths;
			paths.tessellate(asset, kFullDetail);
			std::vector<cedar::TessellatedMesh> meshes;
			const bool							   drawn = paths.meshesAt(kFullDetail, meshes);
			if (meshes.size() > 1 || paths.oversizeVertices > 0) {
				out.error = describeTemplate(def, traits, level) + " tessellates to " + std::to_string(paths.vertices.size() + paths.oversizeVertices) +
							" vertices; a template mesh holds at most " + std::to_string(TessellatedPaths::kMaxMeshVertices);
				LOG_ERROR(Engine, "%s", out.error.c_str());
				return out;
			}
			if (!drawn) {
				out.error = "Failed to tessellate " + describeTemplate(def, traits, level) + ": no geometry";
				LOG_ERROR(Engine, "%s", out.error.c_str());
				return out;
			}
			mesh		  = std::move(meshes.front());
			out.collision = std::move(asset.emittedCollision);
		}

		out.mesh = std::move(mesh);
		return out;
	}

	uint32_t AssetRegistry::insertTemplate(
		const AssetDefinition& def, TreeTraits traits, std::string_view mark, BuiltTemplate built, const std::string& material
	) {
		const bool groundcover = def.role == AssetRole::Groundcover;
		const bool isMature	   = traits == templateTraits(def, matureTraits(def));
		const bool defTall =
			isMature ? routesTall(built.mesh.has_value() ? meshHeight(*built.mesh) : 0.0F, groundcover) : isTallDef(def.defName);
		const float levelMargin = def.detailLevels.empty() ? 1.0F : kLevelReachMargin;
		// A parts item's reach covers every turn, not just the template's turn 0 (rotatable-placed-items 6.9).
		const float reach = def.parts != nullptr  ? itemReachMeters(def, GameViewConfig::Get().config())
							: built.mesh.has_value() ? meshReach(*built.mesh) * def.placement.scale.max * levelMargin
													 : 0.0F;

		uint32_t id = 0;
		{
			std::lock_guard<std::mutex> lock(templateCacheMutex);
			auto [it, inserted] = m_templateIds.try_emplace(TemplateKey{def.defName, traits, std::string(mark), material}, 0U);
			if (!inserted) {
				return it->second;
			}
			m_templates.push_back(std::make_unique<TemplateEntry>(
				TemplateEntry{
					.def = &def,
					.traits = traits,
					.mark = std::string(mark),
					.material = material,
					.mesh = built.mesh.has_value() ? std::make_unique<const cedar::TessellatedMesh>(std::move(*built.mesh)) : nullptr,
					.defTall = defTall,
				}
			));
			id			= static_cast<uint32_t>(m_templates.size());
			it->second = id;
		}
		if (!groundcover) {
			raiseTo(def.parts != nullptr ? partsReach : m_maxReach, reach);
		}
		return id;
	}

	uint32_t AssetRegistry::templateId(const std::string& defName, TreeTraits traits, std::string_view mark) {
		const AssetDefinition* def = getDefinition(defName);
		if (def == nullptr) {
			LOG_ERROR(Engine, "Definition not found: %s", defName.c_str());
			return 0;
		}
		if (def->garment != nullptr) {
			return garmentTemplate(defName, {});
		}
		const std::optional<TreeTraits> key = templateTraits(*def, traits);
		if (!key.has_value()) {
			LOG_ERROR(
				Engine, "%s has no age class %u variant %u", defName.c_str(), static_cast<unsigned>(traits.ageClass), static_cast<unsigned>(traits.variant)
			);
			return 0;
		}
		const std::string drawnMark = def->drawsMark(mark) ? std::string(mark) : std::string();
		{
			std::lock_guard<std::mutex> lock(templateCacheMutex);
			auto						it = m_templateIds.find(TemplateKey{defName, *key, drawnMark, {}});
			if (it != m_templateIds.end()) {
				return it->second;
			}
		}
		BuiltTemplate built = buildTemplate(*def, *key, referenceDetailLevel(def->detailLevels), drawnMark);
		// A template the build refused (a parts item's turn-0 view past the limit) is filed with no mesh, so it is built,
		// and this logged, once a load; what draws it draws nothing.
		if (!built.mesh.has_value() && !built.error.empty()) {
			LOG_ERROR(Engine, "%s", built.error.c_str());
		}
		return insertTemplate(*def, *key, drawnMark, std::move(built));
	}

	uint32_t AssetRegistry::garmentTemplate(const std::string& defName, const std::string& material) {
		const AssetDefinition* def = getDefinition(defName);
		if (def == nullptr || def->garment == nullptr) {
			return templateId(defName, {});
		}
		const auto keptAs = [&](const std::string& madeOf) -> uint32_t {
			std::lock_guard<std::mutex> lock(templateCacheMutex);
			const auto					kept = m_templateIds.find(TemplateKey{defName, TreeTraits{}, {}, madeOf});
			return kept != m_templateIds.end() ? kept->second : 0;
		};
		if (const uint32_t kept = keptAs(material); kept != 0) {
			return kept;
		}
		if (const std::string usualOne = material.empty() ? usualMaterial(*this, defName) : std::string(); !usualOne.empty()) {
			// Kept under no material too, so the usual one is looked for once.
			const uint32_t				usual = garmentTemplate(defName, usualOne);
			std::lock_guard<std::mutex> lock(templateCacheMutex);
			m_templateIds.try_emplace(TemplateKey{defName, TreeTraits{}, {}, {}}, usual);
			return usual;
		}
		BuiltTemplate built = buildTemplate(*def, TreeTraits{}, referenceDetailLevel(def->detailLevels), {}, material);
		if (!built.mesh.has_value() && !built.error.empty()) {
			LOG_ERROR(Engine, "%s", built.error.c_str());
		}
		return insertTemplate(*def, TreeTraits{}, {}, std::move(built), material);
	}

	uint32_t AssetRegistry::scaledPartsTemplate(const std::string& defName, uint32_t scalePermille) {
		if (scalePermille == 1000) {
			return templateId(defName, {});
		}
		// With no view config there is nothing to resolve under yet: not a failure of the def, so it is not kept.
		if (!GameViewConfig::Get().loaded()) {
			return 0;
		}
		const std::string name = defName + "@" + std::to_string(scalePermille);
		auto			  found = scaledPartsDefs.find(name);
		if (found == scaledPartsDefs.end()) {
			std::unique_ptr<AssetDefinition> scaled;
			const AssetDefinition*			 def = getDefinition(defName);
			const auto						 source = partsSources.find(defName);
			if (def == nullptr || def->parts == nullptr || source == partsSources.end() || scalePermille == 0) {
				LOG_ERROR(Engine, "%s has no template: %s", name.c_str(), scalePermille == 0 ? "no size" : "it is not a parts def");
			} else {
				const float	  scale = static_cast<float>(scalePermille) / 1000.0F;
				PartsAuthored authored = source->second.authored;
				for (AuthoredPart& part : authored.parts) {
					AuthoredFootprint& footprint = part.footprint;
					for (float* length : {&footprint.minX, &footprint.minY, &footprint.maxX, &footprint.maxY, &footprint.x, &footprint.y, &footprint.radius,
										  &part.bottom, &part.top}) {
						*length *= scale;
					}
				}
				for (AuthoredPlacement& placement : authored.placements) {
					placement.x *= scale;
					placement.y *= scale;
				}
				authored.useAreas.reset();
				authored.drawnOnly = true;
				authored.clearance.reset();
				authored.usePose.reset();
				ValidationReport report;
				ResolvedParts	 resolved = resolveParts(authored, source->second.folder, name, {.view = GameViewConfig::Get().config()}, report);
				if (report.hasErrors()) {
					const auto first = std::ranges::find(report.issues, Severity::Error, &ValidationIssue::severity);
					LOG_ERROR(Engine, "%s does not resolve: %s", name.c_str(), first->message.c_str());
				} else {
					// Wound as the nav mesh's admission leaves a def's own.
					for (CollisionShape& ring : resolved.colliders) {
						if (geometry::windingOrder(collisionPolygonMm(ring, 1.0F)) == geometry::Winding::Clockwise) {
							std::reverse(ring.pointsMeters.begin(), ring.pointsMeters.end());
						}
					}
					scaled = std::make_unique<AssetDefinition>(*def);
					scaled->defName = name;
					scaled->parts = std::make_shared<const PartsAsset>(std::move(resolved.asset));
					scaled->partsColliders = std::move(resolved.colliders);
					scaled->usePose.reset();
				}
			}
			found = scaledPartsDefs.emplace(name, std::move(scaled)).first;
		}
		if (found->second == nullptr) {
			return 0;
		}
		const AssetDefinition& scaled = *found->second;
		{
			std::lock_guard<std::mutex> lock(templateCacheMutex);
			if (const auto kept = m_templateIds.find(TemplateKey{name, TreeTraits{}, {}, {}}); kept != m_templateIds.end()) {
				return kept->second;
			}
		}
		BuiltTemplate built = buildTemplate(scaled, TreeTraits{}, referenceDetailLevel(scaled.detailLevels), {});
		if (!built.mesh.has_value() && !built.error.empty()) {
			LOG_ERROR(Engine, "%s", built.error.c_str());
		}
		return insertTemplate(scaled, TreeTraits{}, {}, std::move(built));
	}

	std::string AssetRegistry::templateMark(uint32_t templateId) const {
		std::lock_guard<std::mutex> lock(templateCacheMutex);
		if (templateId == 0 || templateId > m_templates.size()) {
			return {};
		}
		return m_templates[templateId - 1]->mark;
	}

	std::span<const float> AssetRegistry::detailLevels(uint32_t templateId) const {
		std::lock_guard<std::mutex> lock(templateCacheMutex);
		if (templateId == 0 || templateId > m_templates.size()) {
			return {};
		}
		return m_templates[templateId - 1]->def->detailLevels;
	}

	AssetRegistry::BuiltTemplate AssetRegistry::buildTemplateLevel(uint32_t templateId, uint8_t level) {
		const AssetDefinition* def = nullptr;
		TreeTraits			   traits;
		std::string			   mark;
		std::string			   material;
		{
			std::lock_guard<std::mutex> lock(templateCacheMutex);
			if (templateId == 0 || templateId > m_templates.size()) {
				return {.error = "no template " + std::to_string(templateId)};
			}
			def = m_templates[templateId - 1]->def;
			traits = m_templates[templateId - 1]->traits;
			mark = m_templates[templateId - 1]->mark;
			material = m_templates[templateId - 1]->material;
		}
		if (level >= std::max<size_t>(def->detailLevels.size(), 1)) {
			return {.error = def->defName + " has no detail level " + std::to_string(level)};
		}
		return buildTemplate(*def, traits, level, mark, material);
	}

	const cedar::TessellatedMesh* AssetRegistry::getTemplate(uint32_t templateId) const {
		if (templateId == 0) {
			return nullptr;
		}
		std::lock_guard<std::mutex> lock(templateCacheMutex);
		if (templateId > m_templates.size()) {
			return nullptr;
		}
		return m_templates[templateId - 1]->mesh.get();
	}

	uint32_t AssetRegistry::templateCount() const {
		std::lock_guard<std::mutex> lock(templateCacheMutex);
		return static_cast<uint32_t>(m_templates.size());
	}

	const cedar::TessellatedMesh* AssetRegistry::getTemplate(const std::string& defName, TreeTraits traits) {
		return getTemplate(templateId(defName, traits));
	}

	AssetRegistry::TemplateRecord AssetRegistry::templateRecord(uint32_t templateId) const {
		std::lock_guard<std::mutex> lock(templateCacheMutex);
		if (templateId == 0 || templateId > m_templates.size()) {
			return {};
		}
		const TemplateEntry& entry = *m_templates[templateId - 1];
		return {.mesh = entry.mesh.get(), .def = entry.def};
	}

	namespace {
		uint64_t layoutKey(uint32_t templateId, uint32_t turnQuanta) {
			return (static_cast<uint64_t>(templateId) << 32U) | turnQuanta;
		}

		/// Fills each job's `built` from `build`, in parallel. A def's jobs after its first failing one are left unbuilt: a
		/// script that runs away would in every one. One before it is always built, so which job is first doesn't follow the
		/// threads. The first failing job of each def, by its jobs' defIndex; jobs.size() for a def with none.
		template <typename Job, typename Build>
		std::vector<size_t> buildToFirstFailure(foundation::TaskPool& pool, std::vector<Job>& jobs, size_t defCount, const Build& build) {
			std::vector<std::atomic<size_t>> firstFailing(defCount);
			for (std::atomic<size_t>& failing : firstFailing) {
				failing.store(jobs.size());
			}
			pool.parallelFor(0, jobs.size(), 1, [&](size_t first, size_t last) {
				for (size_t i = first; i < last; ++i) {
					std::atomic<size_t>& failing = firstFailing[jobs[i].defIndex];
					if (i > failing.load()) {
						continue;
					}
					jobs[i].built = build(jobs[i]);
					if (!jobs[i].built.error.empty()) {
						size_t earliest = failing.load();
						while (i < earliest && !failing.compare_exchange_weak(earliest, i)) {
						}
					}
				}
			});
			return {firstFailing.begin(), firstFailing.end()};
		}
	} // namespace

	AssetRegistry::KeptLayout* AssetRegistry::keptLayout(uint32_t templateId, uint32_t turnQuanta) {
		const AssetDefinition* def = templateRecord(templateId).def;
		if (def == nullptr || def->parts == nullptr) {
			return nullptr;
		}
		const uint64_t				key = layoutKey(templateId, turnQuanta);
		std::lock_guard<std::mutex> lock(layoutMutex);
		if (const auto found = layoutIds.find(key); found != layoutIds.end()) {
			KeptLayout& kept = *layouts[found->second];
			kept.asked = true;
			return &kept;
		}
		uint32_t id = static_cast<uint32_t>(layouts.size());
		if (!freeLayoutIds.empty()) {
			id = freeLayoutIds.back();
			freeLayoutIds.pop_back();
		} else {
			layouts.emplace_back();
		}
		layouts[id] = std::make_unique<KeptLayout>(KeptLayout{
			.layout =
				{
					.templateId = templateId,
					.turnQuanta = turnQuanta,
					.id = id,
					.layout = assets::stripLayout(*def, turnQuanta, GameViewConfig::Get().config()),
				},
			.silhouette = nullptr,
			.asked = true,
		});
		layoutIds.emplace(key, id);
		++layoutsMade;
		return layouts[id].get();
	}

	const ItemLayout* AssetRegistry::stripLayout(uint32_t templateId, uint32_t turnQuanta) {
		const KeptLayout* kept = keptLayout(templateId, turnQuanta);
		return kept != nullptr ? &kept->layout : nullptr;
	}

	const ItemSilhouette* AssetRegistry::itemSilhouette(uint32_t templateId, uint32_t turnQuanta) {
		if (keptLayout(templateId, turnQuanta) == nullptr) {
			return nullptr;
		}
		// The layout is only ever read by key under the lock: a release on another thread may drop it at any point the
		// lock is not held.
		const uint64_t key = layoutKey(templateId, turnQuanta);
		{
			std::lock_guard<std::mutex> lock(layoutMutex);
			const auto					found = layoutIds.find(key);
			if (found == layoutIds.end()) {
				return nullptr;
			}
			if (layouts[found->second]->silhouette != nullptr) {
				return layouts[found->second]->silhouette.get();
			}
		}
		// Built off the lock; another thread that got there first keeps its own.
		auto silhouette =
			std::make_unique<ItemSilhouette>(buildItemSilhouette(*templateRecord(templateId).def, turnQuanta, GameViewConfig::Get().config()));
		std::lock_guard<std::mutex> lock(layoutMutex);
		const auto					found = layoutIds.find(key);
		if (found == layoutIds.end()) {
			return nullptr;
		}
		KeptLayout& current = *layouts[found->second];
		if (current.silhouette == nullptr) {
			current.silhouette = std::move(silhouette);
		}
		return current.silhouette.get();
	}

	void AssetRegistry::releaseUnaskedLayouts() {
		std::lock_guard<std::mutex> lock(layoutMutex);
		for (uint32_t id = 0; id < layouts.size(); ++id) {
			std::unique_ptr<KeptLayout>& kept = layouts[id];
			if (kept == nullptr) {
				continue;
			}
			if (kept->asked) {
				kept->asked = false;
				continue;
			}
			layoutIds.erase(layoutKey(kept->layout.templateId, kept->layout.turnQuanta));
			kept.reset();
			freeLayoutIds.push_back(id);
		}
	}

	bool AssetRegistry::keepsStripLayout(uint32_t templateId, uint32_t turnQuanta) const {
		std::lock_guard<std::mutex> lock(layoutMutex);
		return layoutIds.contains(layoutKey(templateId, turnQuanta));
	}

	void AssetRegistry::followViewConfig() {
		stopSilhouettePrewarm(); // it reads templates and their silhouettes, which this replaces
		const ViewConfig& config = GameViewConfig::Get().config();

		// What is built by the config: parts, and a garment's picture.
		struct ViewedTemplate {
			uint32_t			   id = 0;
			const AssetDefinition* def = nullptr;
			TreeTraits			   traits;
			std::string			   material;
		};
		std::vector<ViewedTemplate> viewedTemplates;
		{
			std::lock_guard<std::mutex> lock(templateCacheMutex);
			for (uint32_t index = 0; index < m_templates.size(); ++index) {
				const TemplateEntry& entry = *m_templates[index];
				if (entry.def->parts != nullptr || entry.def->garment != nullptr) {
					viewedTemplates.push_back({.id = index + 1, .def = entry.def, .traits = entry.traits, .material = entry.material});
				}
			}
		}
		// The parts reach is worked out again from nothing, so a height ratio turned up and back down gives the cull margin back.
		float reach = 0.0F;
		for (const ViewedTemplate& viewed : viewedTemplates) {
			BuiltTemplate built = buildTemplate(*viewed.def, viewed.traits, referenceDetailLevel(viewed.def->detailLevels), {}, viewed.material);
			if (!built.mesh.has_value() && !built.error.empty()) {
				LOG_ERROR(Engine, "%s", built.error.c_str());
			}
			if (viewed.def->parts != nullptr && viewed.def->role != AssetRole::Groundcover) {
				reach = std::max(reach, itemReachMeters(*viewed.def, config));
			}
			std::lock_guard<std::mutex> lock(templateCacheMutex);
			std::unique_ptr<const cedar::TessellatedMesh>& mesh = m_templates[viewed.id - 1]->mesh;
			if (mesh != nullptr) {
				retiredTemplateMeshes.push_back(std::move(mesh));
			}
			mesh = built.mesh.has_value() ? std::make_unique<const cedar::TessellatedMesh>(std::move(*built.mesh)) : nullptr;
		}
		partsReach.store(reach, std::memory_order_relaxed);
		{
			std::lock_guard<std::mutex> lock(m_silhouetteCacheMutex);
			for (const ViewedTemplate& viewed : viewedTemplates) {
				m_silhouetteCache.erase(viewed.id);
			}
		}

		struct Kept {
			uint32_t id = 0;
			uint32_t templateId = 0;
			uint32_t turnQuanta = 0;
		};
		std::vector<Kept> kept;
		{
			std::lock_guard<std::mutex> lock(layoutMutex);
			for (uint32_t id = 0; id < layouts.size(); ++id) {
				if (layouts[id] != nullptr) {
					kept.push_back({.id = id, .templateId = layouts[id]->layout.templateId, .turnQuanta = layouts[id]->layout.turnQuanta});
				}
			}
		}
		for (const Kept& layout : kept) {
			StripLayout fresh = assets::stripLayout(*templateRecord(layout.templateId).def, layout.turnQuanta, config);
			std::lock_guard<std::mutex> lock(layoutMutex);
			KeptLayout* current = layouts[layout.id].get();
			if (current == nullptr || current->layout.templateId != layout.templateId || current->layout.turnQuanta != layout.turnQuanta) {
				continue; // released meanwhile
			}
			current->layout.layout = std::move(fresh);
			current->silhouette.reset();
		}
	}

	bool AssetRegistry::isTallDef(const std::string& defName) {
		const AssetDefinition* def = getDefinition(defName);
		if (def == nullptr) {
			return false;
		}
		const uint32_t id = templateId(defName, matureTraits(*def));
		if (id == 0) {
			return false;
		}
		std::lock_guard<std::mutex> lock(templateCacheMutex);
		return m_templates[id - 1]->defTall;
	}

	void AssetRegistry::prewarmTreeVariants(const std::vector<std::string>& defNames) {
		struct Job {
			AssetDefinition* def = nullptr;
			TreeTraits		 traits;
			std::string		 mark; // empty: unmarked
			bool			 mature = false;
			size_t			 defIndex = 0; // among the defs with jobs
			BuiltTemplate	 built;
		};
		// A name parsed twice (two files defining one def) is prewarmed once.
		std::vector<std::string> names = defNames;
		std::sort(names.begin(), names.end());
		names.erase(std::unique(names.begin(), names.end()), names.end());

		std::vector<Job> jobs;
		size_t			 defCount = 0;
		for (const std::string& name : names) {
			const auto found = definitions.find(name);
			if (found == definitions.end()) {
				continue;
			}
			AssetDefinition& def = found->second;
			if (def.ageClasses.empty() || def.assetType != AssetType::Procedural) {
				continue;
			}
			const size_t defIndex = defCount++;
			const TreeTraits mature = matureTraits(def);
			for (size_t a = 0; a < def.ageClasses.size(); ++a) {
				for (uint16_t v = 0; v < def.ageClasses[a].variants; ++v) {
					const TreeTraits traits{.ageClass = static_cast<uint8_t>(a), .variant = v};
					jobs.push_back({.def = &def, .traits = traits, .mature = traits == mature, .defIndex = defIndex});
					for (const std::string& mark : def.marks) {
						jobs.push_back({.def = &def, .traits = traits, .mark = mark, .mature = traits == mature, .defIndex = defIndex});
					}
				}
			}
		}
		if (jobs.empty()) {
			admitCollisionShapes(names);
			return;
		}
		// The def's mature variant 0 first, so filing the rest finds its routing decided. Ordered by
		// name otherwise, so ids come out the same every load. The marked ones after every unmarked one: a mark that fails
		// to draw leaves the def's unmarked templates built, and their ids are the same whatever marks are drawn.
		std::sort(jobs.begin(), jobs.end(), [](const Job& a, const Job& b) {
			if (a.mark.empty() != b.mark.empty()) {
				return a.mark.empty();
			}
			if (a.def->defName != b.def->defName) {
				return a.def->defName < b.def->defName;
			}
			if (a.mature != b.mature) {
				return a.mature;
			}
			if (a.traits != b.traits) {
				return a.traits.ageClass != b.traits.ageClass ? a.traits.ageClass < b.traits.ageClass : a.traits.variant < b.traits.variant;
			}
			return a.mark < b.mark;
		});

		const auto			 start = std::chrono::steady_clock::now();
		foundation::TaskPool pool;
		const std::vector<size_t> firstFailing = buildToFirstFailure(pool, jobs, defCount, [this](const Job& job) {
			return buildTemplate(*job.def, job.traits, referenceDetailLevel(job.def->detailLevels), job.mark);
		});
		for (size_t i = 0; i < jobs.size(); ++i) {
			Job&		 job = jobs[i];
			const size_t failing = firstFailing[job.defIndex];
			if (i > failing) {
				continue; // some are built and some not, as the threads had it, so none is filed
			}
			// AssetValidator reports a missing script, the parse a refused one, and checkGeneratorRuns what fails under a mark.
			if (i == failing && job.mark.empty() && !scriptMissing(*job.def)) {
				m_validationReport.add(Severity::Error, job.def->defName, "ageClasses", job.built.error, "");
			}
			if (job.mark.empty() && job.traits.variant == 0 && job.built.collision.has_value() &&
				!job.def->collisionFor(job.traits.ageClass).blocks()) {
				job.def->setCollision(job.traits.ageClass, *job.built.collision);
			}
			insertTemplate(*job.def, job.traits, job.mark, std::move(job.built));
		}
		admitCollisionShapes(names);
		LOG_INFO(
			Engine,
			"Prewarmed %zu tree templates in %.1f ms",
			jobs.size(),
			std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count()
		);
	}

	void AssetRegistry::checkCrops(const std::vector<std::string>& defNames) {
		std::vector<std::string> names = defNames;
		std::ranges::sort(names);
		const auto repeated = std::ranges::unique(names);
		names.erase(repeated.begin(), repeated.end());
		for (const std::string& name : names) {
			const auto found = definitions.find(name);
			if (found == definitions.end() || !found->second.cultivation.has_value()) {
				continue;
			}
			AssetDefinition& def = found->second;
			Cultivation&	 crop = *def.cultivation;
			bool			 refused = false;
			const auto		 refuse = [&](const std::string& message, const std::string& value) {
				  LOG_ERROR(Engine, "AssetDef '%s' <cultivation>: %s ('%s')", name.c_str(), message.c_str(), value.c_str());
				  m_validationReport.add(Severity::Error, name, "cultivation", message, value);
				  refused = true;
			};

			const auto isItem = [&](const std::string& item) {
				const AssetDefinition* itemDef = getDefinition(item);
				return itemDef != nullptr && itemDef->itemProperties.has_value();
			};
			if (!isItem(crop.seed.itemDefName)) {
				refuse("its <seed> must name an item", crop.seed.itemDefName);
			}
			if (!isItem(crop.product.itemDefName)) {
				refuse("its <product> must name an item", crop.product.itemDefName);
			}
			if (std::ranges::any_of(def.collisions, &CollisionShape::blocks)) {
				refuse("a crop may not have a collision shape", "");
			}
			if (def.assetType != AssetType::Procedural) {
				refuse("a crop's stages are drawn by a generator, so it must be procedural", "");
			} else {
				float widest = 0.0F;
				bool  isDrawn = true;
				for (std::size_t ageClass = 0; ageClass < def.ageClasses.size() && isDrawn; ++ageClass) {
					float tallest = 0.0F;
					for (std::uint32_t variant = 0; variant < def.ageClasses[ageClass].variants; ++variant) {
						const cedar::TessellatedMesh* mesh =
							getTemplate(name, {.ageClass = static_cast<uint8_t>(ageClass), .variant = static_cast<uint16_t>(variant)});
						if (mesh == nullptr) { // the prewarm reported it; asking for another would run a failing script again
							isDrawn = false;
							refused = true;
							break;
						}
						tallest = std::max(tallest, meshHeight(*mesh));
						if (ageClass == crop.ripe) {
							widest = std::max(widest, cedar::computeBounds(*mesh).width);
						}
					}
					if (tallest >= kShortFloraMaxHeight) {
						refuse("a crop must be under 1 m tall at every stage", def.ageClasses[ageClass].name);
					}
				}
				crop.standWidthMeters = std::round(widest * 100.0F) / 100.0F;
			}
			if (refused) {
				def.cultivation.reset();
			}
		}
	}

	void AssetRegistry::prewarmSilhouettes(const std::vector<uint32_t>& firstTemplateIds) {
		// A job is a template id known now (the placed world's, first) or a def and traits whose template the job
		// resolves itself, so asking builds no template on this thread. Only what is missing is queued.
		struct Job {
			uint32_t	templateId = 0;
			std::string defName;
			TreeTraits	traits;
			int			rank = 0; // the order among the defs' templates: the mature class, then the oldest first
			std::string mark;	  // a marked template (AssetMarks.h), built after every unmarked one
		};
		std::vector<Job> jobs;
		for (const uint32_t id : firstTemplateIds) {
			if (id != 0 && !hasSilhouette(id)) {
				jobs.push_back({.templateId = id, .defName = {}, .traits = {}, .rank = 0, .mark = {}});
			}
		}
		const auto built = [this](const std::string& name, TreeTraits traits, const std::string& mark) {
			uint32_t id = 0;
			{
				std::lock_guard<std::mutex> lock(templateCacheMutex);
				const auto					found = m_templateIds.find(TemplateKey{name, traits, mark, {}});
				id = found != m_templateIds.end() ? found->second : 0;
			}
			return id != 0 && hasSilhouette(id);
		};
		constexpr int	 kMarkedRank = 1000;
		std::vector<Job> rest;
		for (const auto& [name, def] : definitions) {
			if (def.assetType != AssetType::Procedural || def.role == AssetRole::Groundcover || !def.capabilities.hasAny()) {
				continue;
			}
			if (def.ageClasses.empty()) {
				for (uint16_t variant = 0; variant < std::max<uint32_t>(def.variantCount, 1U); ++variant) {
					const TreeTraits traits{.ageClass = 0, .variant = variant};
					if (!built(name, traits, {})) {
						rest.push_back({.templateId = 0, .defName = name, .traits = traits, .rank = 0, .mark = {}});
					}
				}
				continue;
			}
			const uint8_t mature = matureTraits(def).ageClass;
			for (size_t ageClass = 0; ageClass < def.ageClasses.size(); ++ageClass) {
				const int rank = ageClass == mature ? 0 : 1 + static_cast<int>(def.ageClasses.size() - ageClass);
				for (uint16_t variant = 0; variant < def.ageClasses[ageClass].variants; ++variant) {
					const TreeTraits traits{.ageClass = static_cast<uint8_t>(ageClass), .variant = variant};
					if (!built(name, traits, {})) {
						rest.push_back({.templateId = 0, .defName = name, .traits = traits, .rank = rank, .mark = {}});
					}
					// Those of the marked templates a def draws, behind the silhouettes a click is likelier to want.
					for (const std::string& kind : def.marks) {
						if (!built(name, traits, kind)) {
							rest.push_back({.templateId = 0, .defName = name, .traits = traits, .rank = kMarkedRank + rank, .mark = kind});
						}
					}
				}
			}
		}
		// The mature class of every def first (the trees most of a world holds), then the older classes before the
		// younger, each by name and variant.
		std::sort(rest.begin(), rest.end(), [](const Job& left, const Job& right) {
			if (left.rank != right.rank) {
				return left.rank < right.rank;
			}
			if (left.defName != right.defName) {
				return left.defName < right.defName;
			}
			if (left.traits != right.traits) {
				return left.traits.ageClass != right.traits.ageClass ? left.traits.ageClass < right.traits.ageClass : left.traits.variant < right.traits.variant;
			}
			return left.mark < right.mark;
		});
		jobs.insert(jobs.end(), std::make_move_iterator(rest.begin()), std::make_move_iterator(rest.end()));
		if (jobs.empty()) {
			return; // nothing missing, so no thread
		}

		const uint64_t generation = cacheGeneration.load(std::memory_order_acquire);
		{
			std::lock_guard<std::mutex> lock(m_silhouettePrewarmMutex);
			if (m_silhouettePrewarm != nullptr && m_silhouettePrewarmGeneration == generation && !m_silhouettePrewarm->done()) {
				return; // a builder for these templates is still running; left to finish
			}
		}
		stopSilhouettePrewarm(); // a finished one, which joins at once

		// Lifetime: a job reads the definitions, the view config and the template meshes through the registry
		// (templateId, templateRecord, each under its own lock) and holds no pointer past its build. Every function
		// that frees, changes, or adds to them calls stopSilhouettePrewarm first, which stops the work and joins it:
		// clear, clearDefinitions, clearCaches, overrideGeneratorParams, loadDefinitions, loadDefinitionsFromFolder,
		// registerTestDefinition, and the destructor (a reload goes through clear). Callers that tear the game down
		// call it themselves first (world-sim's shutdown, the game scene's exit), so no build outlives them.
		auto ids = std::make_shared<std::vector<uint32_t>>(jobs.size(), 0U);
		std::function<void(const std::stop_token&)> hold;
		{
			std::lock_guard<std::mutex> lock(m_silhouettePrewarmMutex);
			hold = m_silhouettePrewarmHold;
		}
		auto prewarm = std::make_unique<SilhouettePrewarm>(
			jobs.size(),
			[this, jobs, ids, hold](size_t job, const std::stop_token& stop) -> std::optional<AssetSilhouette> {
				const uint32_t id = jobs[job].templateId != 0 ? jobs[job].templateId : templateId(jobs[job].defName, jobs[job].traits, jobs[job].mark);
				(*ids)[job] = id;
				if (hold) {
					hold(stop); // tests hold a build here, its template built and its silhouette not yet
				}
				if (id == 0 || hasSilhouette(id)) {
					return std::nullopt; // built meanwhile, by a click
				}
				return buildSilhouette(id);
			},
			[this, ids](size_t job, AssetSilhouette&& silhouette) {
				std::lock_guard<std::mutex> lock(m_silhouetteCacheMutex);
				// One built on the calling thread by getSilhouette meanwhile wins; it is the same silhouette.
				if (m_silhouetteCache.try_emplace((*ids)[job], std::move(silhouette)).second) {
					m_silhouettesFiledInBackground.fetch_add(1, std::memory_order_relaxed);
				}
			}
		);
		std::lock_guard<std::mutex> lock(m_silhouettePrewarmMutex);
		m_silhouettePrewarm = std::move(prewarm);
		m_silhouettePrewarmGeneration = generation;
	}
	bool AssetRegistry::silhouettePrewarmDone() const {
		std::lock_guard<std::mutex> lock(m_silhouettePrewarmMutex);
		return m_silhouettePrewarm == nullptr || m_silhouettePrewarm->done();
	}

	void AssetRegistry::setSilhouettePrewarmHold(std::function<void(const std::stop_token&)> hold) {
		std::lock_guard<std::mutex> lock(m_silhouettePrewarmMutex);
		m_silhouettePrewarmHold = std::move(hold);
	}

	void AssetRegistry::stopSilhouettePrewarm() {
		std::unique_ptr<SilhouettePrewarm> stopping;
		{
			std::lock_guard<std::mutex> lock(m_silhouettePrewarmMutex);
			stopping = std::move(m_silhouettePrewarm);
		}
		// Destroyed with no lock held: the destructor stops the work and joins it, and the work takes the cache locks.
		stopping.reset();
	}
	void AssetRegistry::admitCollisionShapes(const std::vector<std::string>& defNames) {
		for (const std::string& name : defNames) {
			const auto found = definitions.find(name);
			if (found == definitions.end()) {
				continue;
			}
			AssetDefinition& def = found->second;
			// At least 1: what the player places and what dev spawn makes stand at scale 1, whatever the
			// def's placement range.
			const float scale	 = std::max({1.0F, std::abs(def.placement.scale.min), std::abs(def.placement.scale.max)});
			const float smallest = smallestPlacedScale(def.placement.scale);
			// One error per def naming every failing age class, those with the same problem (an XML or
			// SVG collider is every class's polygon) listed together.
			std::vector<std::pair<std::string, std::vector<size_t>>> problems;
			for (size_t ageClass = 0; ageClass < def.collisions.size(); ++ageClass) {
				CollisionShape& shape = def.collisions[ageClass];
				if (shape.type != CollisionShapeType::Polygon) {
					continue;
				}
				const std::string problem = collisionPolygonProblem(shape, smallest);
				if (problem.empty()) {
					if (geometry::windingOrder(collisionPolygonMm(shape, 1.0F)) == geometry::Winding::Clockwise) {
						std::reverse(shape.pointsMeters.begin(), shape.pointsMeters.end());
					}
					continue;
				}
				const auto same = std::find_if(problems.begin(), problems.end(), [&](const auto& entry) { return entry.first == problem; });
				if (same != problems.end()) {
					same->second.push_back(ageClass);
				} else {
					problems.push_back({problem, {ageClass}});
				}
				shape = CollisionShape{};
			}
			if (!problems.empty()) {
				std::string described;
				for (const auto& [problem, ageClasses] : problems) {
					described += described.empty() ? "" : "; ";
					if (def.collisions.size() > 1) {
						described += ageClasses.size() > 1 ? "(age classes " : "(age class ";
						for (size_t i = 0; i < ageClasses.size(); ++i) {
							described += (i == 0 ? "" : ", ") + std::to_string(ageClasses[i]);
						}
						described += ") ";
					}
					described += problem;
				}
				const std::string message =
					"collision polygon " + described + "; the nav mesh can't take it, so it is dropped and the asset blocks nothing";
				LOG_ERROR(Engine, "AssetDef '%s' %s", name.c_str(), message.c_str());
				m_validationReport.add(Severity::Error, name, "collision", message);
			}
			// A parts def's derived collider, ring by ring (rotatable-placed-items rule 10).
			for (size_t ring = 0; ring < def.partsColliders.size(); ++ring) {
				CollisionShape&	  shape = def.partsColliders[ring];
				const std::string problem = collisionPolygonProblem(shape, smallest);
				if (problem.empty()) {
					if (geometry::windingOrder(collisionPolygonMm(shape, 1.0F)) == geometry::Winding::Clockwise) {
						std::reverse(shape.pointsMeters.begin(), shape.pointsMeters.end());
					}
					continue;
				}
				const std::string message = "collider ring " + std::to_string(ring) + ", the union of its parts with height, " + problem +
											"; the nav mesh can't take it, so it is dropped";
				LOG_ERROR(Engine, "AssetDef '%s' %s", name.c_str(), message.c_str());
				m_validationReport.add(Severity::Error, name, "parts", message);
				shape = CollisionShape{};
			}
			std::erase_if(def.partsColliders, [](const CollisionShape& shape) { return !shape.blocks(); });
			for (const CollisionShape& shape : def.partsColliders) {
				raiseTo(largestCollisionReach, shape.reachMeters() * scale);
				raiseTo(largestCollidingScale, scale);
			}
			for (const CollisionShape& shape : def.collisions) {
				if (shape.blocks()) {
					raiseTo(largestCollisionReach, shape.reachMeters() * scale);
					raiseTo(largestCollidingScale, scale);
				}
			}
		}
	}

	void AssetRegistry::checkCollisionVariantIndependence(ValidationReport& report, const DefFilter& isWanted) {
		std::vector<const AssetDefinition*> defs;
		for (const auto& [name, def] : definitions) {
			if (def.assetType == AssetType::Procedural && def.role != AssetRole::Ground && (!isWanted || isWanted(def))) {
				defs.push_back(&def);
			}
		}
		std::sort(defs.begin(), defs.end(), [](const AssetDefinition* a, const AssetDefinition* b) { return a->defName < b->defName; });

		for (const AssetDefinition* def : defs) {
			// A def without <ageClasses> is one implicit class 0 of variantCount variants.
			const size_t classCount = def->ageClasses.empty() ? 1 : def->ageClasses.size();
			for (size_t a = 0; a < classCount; ++a) {
				const uint32_t variants = def->ageClasses.empty() ? def->variantCount : def->ageClasses[a].variants;
				if (variants < 2) {
					continue;
				}
				std::optional<CollisionShape> first;
				bool						  differs = false;
				for (uint16_t v = 0; v < 2; ++v) {
					const TreeTraits traits{.ageClass = static_cast<uint8_t>(a), .variant = v};
					GeneratedAsset	 asset;
					if (!generateAsset(def->defName, generationSeed(*def, traits), asset, traits)) {
						break; // no rect to compare; a failed generation is the load's or checkDetailLevels' to report
					}
					if (v == 0) {
						first = std::move(asset.emittedCollision);
					} else {
						differs = first != asset.emittedCollision;
					}
				}
				if (differs) {
					const std::string className = def->ageClasses.empty() ? "0" : "'" + def->ageClasses[a].name + "'";
					report.add(
						Severity::Error,
						def->defName,
						"collision",
						"age class " + className + " emits a different collision rect for variants 0 and 1; the rect must not depend on the variant",
						""
					);
				}
			}
		}
	}

	void AssetRegistry::checkDetailLevels(ValidationReport& report, const DefFilter& isWanted) {
		struct Job {
			uint32_t	  templateId = 0;
			uint8_t		  level = 0;
			size_t		  defIndex = 0; // in names
			BuiltTemplate built;
		};
		std::vector<std::string> names;
		// A parts def's levels are its item views', not its template's.
		for (const auto& [name, def] : definitions) {
			if (!def.detailLevels.empty() && def.assetType != AssetType::Parts && (!isWanted || isWanted(def))) {
				names.push_back(name);
			}
		}
		std::sort(names.begin(), names.end());

		std::vector<Job>			 jobs;
		std::unordered_set<uint32_t> queued;
		for (size_t defIndex = 0; defIndex < names.size(); ++defIndex) {
			const std::string&	   name = names[defIndex];
			const AssetDefinition& def = definitions.at(name);
			if (std::find(def.detailLevels.begin(), def.detailLevels.end(), kReferencePixelsPerMeter) == def.detailLevels.end()) {
				report.add(
					Severity::Error,
					name,
					"detailLevels",
					"no level is cut at the reference density, " + std::to_string(static_cast<int>(kReferencePixelsPerMeter)) +
						" px/m, which the template's collision, reach, and silhouette are read at",
					""
				);
			}
			// A def without <ageClasses> is one implicit class 0 of variantCount variants.
			const size_t classCount = def.ageClasses.empty() ? 1 : def.ageClasses.size();
			bool		 drawn = true; // a template with no mesh fails again below, at its reference level, and is its def's last
			for (size_t a = 0; drawn && a < classCount; ++a) {
				const uint32_t variants = def.ageClasses.empty() ? def.variantCount : def.ageClasses[a].variants;
				for (uint16_t v = 0; drawn && v < variants; ++v) {
					const uint32_t id = templateId(name, {.ageClass = static_cast<uint8_t>(a), .variant = v});
					drawn = getTemplate(id) != nullptr;
					if (!queued.insert(id).second) {
						continue; // traits the def maps onto a template already queued
					}
					for (size_t level = 0; id != 0 && level < def.detailLevels.size(); ++level) {
						jobs.push_back({.templateId = id, .level = static_cast<uint8_t>(level), .defIndex = defIndex});
					}
				}
			}
		}
		foundation::TaskPool	  pool;
		const std::vector<size_t> firstFailing =
			buildToFirstFailure(pool, jobs, names.size(), [this](const Job& job) { return buildTemplateLevel(job.templateId, job.level); });

		// Each template's levels are consecutive jobs, so its reference level is found among them.
		for (size_t i = 0; i < jobs.size();) {
			const size_t		   end = i + detailLevels(jobs[i].templateId).size();
			const AssetDefinition& def = *m_templates[jobs[i].templateId - 1]->def;
			const TreeTraits	   traits = m_templates[jobs[i].templateId - 1]->traits;
			const size_t		   defIndex = jobs[i].defIndex;
			if (const size_t failing = firstFailing[defIndex]; failing < end) {
				report.add(Severity::Error, def.defName, "detailLevels", jobs[failing].built.error, "");
				while (i < jobs.size() && jobs[i].defIndex == defIndex) {
					++i;
				}
				continue;
			}
			const Job& reference = jobs[i + referenceDetailLevel(def.detailLevels)];
			for (; i < end; ++i) {
				if (reference.built.mesh.has_value() && jobs[i].built.mesh.has_value()) {
					const float levelReach = meshReach(*jobs[i].built.mesh);
					const float referenceReach = meshReach(*reference.built.mesh);
					if (levelReach > referenceReach * kLevelReachMargin) {
						report.add(
							Severity::Error,
							def.defName,
							"detailLevels",
							describeTemplate(def, traits, jobs[i].level) + " reaches " + std::to_string(levelReach) + " m, past " + std::to_string(kLevelReachMargin) +
								" times its reference level's " + std::to_string(referenceReach) + " m; the cull margin is read at the reference level",
							""
						);
					}
				}
				if (jobs[i].built.collision != reference.built.collision) {
					report.add(
						Severity::Error,
						def.defName,
						"detailLevels",
						describeTemplate(def, traits, jobs[i].level) + " emits a different collision rect than at its reference level; the rect must not depend on the level",
						""
					);
				}
			}
		}
	}

	void AssetRegistry::checkGeneratorRuns(ValidationReport& report, const DefFilter& isWanted) {
		struct Job {
			const AssetDefinition* def = nullptr;
			TreeTraits			   traits;
			uint8_t				   level = 0;
			std::string			   mark;
			size_t				   defIndex = 0; // in defs
			BuiltTemplate		   built;
		};
		std::vector<const AssetDefinition*> defs;
		for (const auto& [name, def] : definitions) {
			if (def.assetType == AssetType::Procedural && def.role != AssetRole::Ground && !scriptMissing(def) && (!isWanted || isWanted(def))) {
				defs.push_back(&def);
			}
		}
		std::sort(defs.begin(), defs.end(), [](const AssetDefinition* a, const AssetDefinition* b) { return a->defName < b->defName; });

		std::vector<Job> jobs;
		for (size_t defIndex = 0; defIndex < defs.size(); ++defIndex) {
			const AssetDefinition& def = *defs[defIndex];
			if (def.role == AssetRole::Groundcover) {
				for (uint16_t seed = 0; seed < std::max<uint32_t>(def.variantCount, 1U); ++seed) {
					jobs.push_back({.def = &def, .traits = {.ageClass = 0, .variant = seed}, .defIndex = defIndex});
				}
				continue;
			}
			std::vector<std::string> marks = def.marks;
			if (def.ageClasses.empty() && def.detailLevels.empty()) {
				marks.insert(marks.begin(), std::string());
			}
			for (const std::string& mark : marks) {
				for (size_t ageClass = 0; ageClass < std::max<size_t>(def.ageClasses.size(), 1); ++ageClass) {
					const uint32_t variants = def.ageClasses.empty() ? std::max<uint32_t>(def.variantCount, 1U) : def.ageClasses[ageClass].variants;
					for (uint16_t variant = 0; variant < variants; ++variant) {
						for (size_t level = 0; level < std::max<size_t>(def.detailLevels.size(), 1); ++level) {
							jobs.push_back(
								{.def = &def,
								 .traits = {.ageClass = static_cast<uint8_t>(ageClass), .variant = variant},
								 .level = static_cast<uint8_t>(level),
								 .mark = mark,
								 .defIndex = defIndex}
							);
						}
					}
				}
			}
		}
		foundation::TaskPool	  pool;
		const std::vector<size_t> firstFailing = buildToFirstFailure(pool, jobs, defs.size(), [this](const Job& job) {
			if (job.def->role != AssetRole::Groundcover) {
				return buildTemplate(*job.def, job.traits, job.level, job.mark);
			}
			// As GroundcoverRenderer builds a tuft: the variant is the seed.
			BuiltTemplate  tuft;
			GeneratedAsset drawn;
			std::string	   reason;
			if (!generateAsset(job.def->defName, job.traits.variant, drawn, {}, &reason)) {
				tuft.error = "Failed to generate " + describeTemplate(*job.def, job.traits, 0) + ": " + reason;
			}
			return tuft;
		});
		for (const size_t failing : firstFailing) {
			if (failing < jobs.size()) {
				const Job& job = jobs[failing];
				report.add(
					Severity::Error, job.def->defName, "generator", (job.mark.empty() ? "" : "Under the mark '" + job.mark + "': ") + job.built.error, ""
				);
			}
		}
	}

	void AssetRegistry::overrideGeneratorParams(const std::string& defName, const std::vector<std::pair<std::string, std::string>>& params) {
		const auto found = definitions.find(defName);
		if (found == definitions.end()) {
			LOG_ERROR(Engine, "Definition not found: %s", defName.c_str());
			return;
		}
		stopSilhouettePrewarm(); // it reads the params
		for (const auto& [name, value] : params) {
			found->second.params.setString(name.c_str(), value);
		}
		clearCaches();
	}

	const AssetSilhouette* AssetRegistry::getSilhouette(const std::string& defName, TreeTraits traits) {
		return getSilhouette(templateId(defName, traits));
	}

	AssetSilhouette AssetRegistry::buildSilhouette(uint32_t templateId) {
		// templateRecord guards itself with its own mutex. A parts template's silhouette is its item silhouette at
		// turn 0, so a packaged item and a placed one at turn 0 select alike.
		const TemplateRecord record = templateRecord(templateId);
		if (record.def != nullptr && record.def->parts != nullptr) {
			return buildItemSilhouette(*record.def, 0, GameViewConfig::Get().config()).silhouette;
		}
		return record.mesh != nullptr ? silhouetteOfMesh(*record.mesh) : AssetSilhouette{};
	}
	const AssetSilhouette* AssetRegistry::getSilhouette(uint32_t templateId) {
		{
			std::lock_guard<std::mutex> lk(m_silhouetteCacheMutex);
			auto						it = m_silhouetteCache.find(templateId);
			if (it != m_silhouetteCache.end()) {
				return &it->second;
			}
		}

		// Compute outside the silhouette lock (the union can be heavy), mirroring getMotion.
		const auto		start = std::chrono::steady_clock::now();
		AssetSilhouette sil = buildSilhouette(templateId);
		const AssetDefinition* def = templateRecord(templateId).def;
		LOG_DEBUG(
			Engine,
			"Built the silhouette of template %u (%s) on demand in %.1f ms, the silhouette alone",
			templateId,
			def != nullptr ? def->defName.c_str() : "none",
			std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count()
		);

		std::lock_guard<std::mutex> lk(m_silhouetteCacheMutex);
		auto [it, inserted] = m_silhouetteCache.emplace(templateId, std::move(sil));
		return &it->second;
	}

	bool AssetRegistry::hasSilhouette(uint32_t templateId) const {
		std::lock_guard<std::mutex> lock(m_silhouetteCacheMutex);
		return m_silhouetteCache.contains(templateId);
	}

	const MotionDef* AssetRegistry::getMotion(const std::string& defName) {
		{
			std::lock_guard<std::mutex> lk(m_motionCacheMutex);
			auto					   it = m_motionCache.find(defName);
			if (it != m_motionCache.end()) {
				return it->second.empty() ? nullptr : &it->second;
			}
		}

		// The load resolved it and reported what was wrong; this is after a cache clear.
		MotionDef		 resolved;
		ValidationReport reported;
		if (const AssetDefinition* def = getDefinition(defName); def != nullptr) {
			resolved = resolveMotion(*def, reported);
		}
		std::lock_guard<std::mutex> lk(m_motionCacheMutex);
		auto						emplaced = m_motionCache.emplace(defName, std::move(resolved));
		return emplaced.first->second.empty() ? nullptr : &emplaced.first->second;
	}

	MotionDef AssetRegistry::resolveMotion(const AssetDefinition& def, ValidationReport& report) const {
		if (def.motionPath.empty() || def.assetType != AssetType::Simple || def.svgPaths.empty()) {
			return {};
		}
		std::unordered_set<std::string> reported;
		const auto						problem = [&](Severity severity, const std::string& text) {
			 if (reported.insert(text).second) {
				 report.add(severity, def.defName, "motion", def.motionPath + " " + text);
			 }
		};
		// Resolve the motion file path (@shared/<...> or relative to the asset folder).
		std::filesystem::path	   motionFile;
		const std::string_view	   sharedPrefix = kSharedFilePrefix;
		if (def.motionPath.starts_with(sharedPrefix) && !m_sharedScriptsPath.empty()) {
			motionFile = m_sharedScriptsPath.parent_path() / def.motionPath.substr(sharedPrefix.size());
		} else {
			motionFile = def.resolvePath(def.motionPath);
		}

		MotionDef parsed;
		if (const std::string noMotion = parseMotionXml(motionFile.string(), parsed); !noMotion.empty()) {
			problem(Severity::Error, noMotion);
			return {};
		}
		// Load the SVG for the meter frame (scaleFactor) and the authored node coordinates.
		const SimpleSvg		 svg = readSimpleSvg(def.resolvePath(def.svgPaths.front()), def.worldHeight);
		const SvgMeterFrame& frame = svg.frame;
		if (!svg.problem.empty()) {
			return {};
		}
		if (!frame.valid) {
			problem(Severity::Error, "has no pivots: the drawing has no height to scale them by");
			return {};
		}
		const pugi::xml_node									svgRoot = svg.document.child("svg");
		std::unordered_map<std::string, std::vector<glm::vec2>> partNodes;
		auto nodesFor = [&](const std::string& part) -> const std::vector<glm::vec2>& {
			auto found = partNodes.find(part);
			if (found == partNodes.end()) {
				found = partNodes.emplace(part, parseSvgPathNodes(findPartFirstPathD(svgRoot, part))).first;
			}
			return found->second;
		};

		// A drive of part="*" is one drive of every part of the drawing, in the drawing's order.
		std::vector<std::string> everyPart;
		for (const cedar::LoadedSVGShape& shape : svg.shapes) {
			if (!shape.id.empty() && std::ranges::find(everyPart, shape.id) == everyPart.end()) {
				everyPart.push_back(shape.id);
			}
		}

		int count = 0;
		for (auto& clip : parsed.clips) {
			std::vector<MotionDriver> drivers;
			for (const MotionDriver& written : clip.drivers) {
				const bool moves = written.channel == MotionChannel::PosX || written.channel == MotionChannel::PosY;
				if (written.part == "*" && !moves && written.pivotPart.empty()) {
					LOG_WARNING(
						Engine,
						"[Motion] %s '%s': a part=\"*\" rotation or scale drive has no pivotPart, so each part turns about its own node",
						def.defName.c_str(),
						clip.name.c_str()
					);
				}
				const std::vector<std::string> targets = written.part == "*" ? everyPart : std::vector<std::string>{written.part};
				for (const std::string& target : targets) {
					// One motion file serves every facing of a creature, and a facing need not draw every part (a back view has no eyes).
					if (std::ranges::find(everyPart, target) == everyPart.end()) {
						LOG_DEBUG(Engine, "[Motion] %s '%s': no part '%s' in the drawing; drive skipped", def.defName.c_str(), clip.name.c_str(), target.c_str());
						continue;
					}
					MotionDriver driver = written;
					driver.wholeBody = written.part == "*";
					driver.part = target;
					const std::string& pivotPart = driver.pivotPart.empty() ? driver.part : driver.pivotPart;
					const auto&		   nodes = nodesFor(pivotPart);
					const bool		   hasNode = driver.node >= 0 && static_cast<size_t>(driver.node) < nodes.size();
					// The path's own numbers, before the transforms the drawing's limits are checked after.
					const glm::vec2 pivot = hasNode ? frame.toPivotMeters(nodes[static_cast<size_t>(driver.node)]) : glm::vec2{0.0F};
					if (hasNode && withinSimpleSvgReach(pivot)) {
						driver.pivot = pivot;
					} else if (!moves) {
						const std::string drive = "has a drive of '" + clip.name + "' about node " + std::to_string(driver.node) + " of the part '" + pivotPart + "', which ";
						if (hasNode) {
							problem(Severity::Error, drive + "is past " + std::to_string(static_cast<int>(kFarthestSimpleSvgMeters)) + " m");
						} else if (!nodes.empty()) {
							problem(Severity::Error, drive + "has " + std::to_string(nodes.size()) + " nodes");
						} else {
							problem(
								Severity::Warning,
								drive + "has no path, and only a path has nodes, so it turns about the def's pivot; name a part with a path in pivotPart"
							);
						}
					}
					// Bring values into runtime units: rotation -> radians, pos -> meters.
					constexpr float kDegToRad = 3.14159265358979323846F / 180.0F;
					if (driver.channel == MotionChannel::Rotation) {
						driver.offset *= kDegToRad;
						driver.amp *= kDegToRad;
					} else if (moves) {
						driver.offset *= frame.scaleFactor;
						driver.amp *= frame.scaleFactor;
					}
					++count;
					LOG_DEBUG(
						Engine,
						"[Motion] %s '%s' part=%s node=%d pivot=(%.4f,%.4f) offset=%.4f amp=%.4f freq=%.2f phase=%.2f",
						def.defName.c_str(),
						clip.name.c_str(),
						driver.part.c_str(),
						driver.node,
						driver.pivot.x,
						driver.pivot.y,
						driver.offset,
						driver.amp,
						driver.freq,
						driver.phaseOffset
					);
					drivers.push_back(std::move(driver));
				}
			}
			clip.drivers = std::move(drivers);
		}
		LOG_INFO(Engine, "[Motion] %s resolved %d driver(s), scaleFactor=%.5f", def.defName.c_str(), count, frame.scaleFactor);
		return parsed;
	}

	std::filesystem::path AssetRegistry::resolveScriptPath(const AssetDefinition& def) const {
		return resolveScript(def.scriptPath, def.baseFolder);
	}

	bool AssetRegistry::scriptMissing(const AssetDefinition& def) const {
		std::error_code ignored;
		return def.scriptRefused || (def.isLuaGenerator() && !std::filesystem::exists(resolveScriptPath(def), ignored));
	}

	std::filesystem::path AssetRegistry::resolveScript(const std::string& written, const std::filesystem::path& folder) const {
		constexpr std::string_view kSharedPrefix = kSharedFilePrefix;
		if (!written.starts_with(kSharedPrefix)) {
			const std::filesystem::path script(written);
			return written.empty() || script.is_absolute() ? script : folder / script;
		}
		if (m_sharedScriptsPath.empty()) {
			LOG_ERROR(Engine, "Shared scripts path not configured, but @shared/ prefix used in: %s", written.c_str());
			return {};
		}
		return m_sharedScriptsPath / written.substr(kSharedPrefix.size());
	}

	std::filesystem::path AssetRegistry::preludeDir() const {
		return m_sharedScriptsPath.empty() ? std::filesystem::path{} : m_sharedScriptsPath / "lib";
	}

	bool AssetRegistry::generateAsset(
		const std::string&	   defName,
		uint32_t			   seed,
		GeneratedAsset&		   outAsset,
		TreeTraits			   traits,
		std::string*		   error,
		std::optional<uint8_t> level,
		std::string_view	   mark
	) {
		const auto refuse = [&defName, error](std::string reason) {
			LOG_ERROR(Engine, "Can't generate %s: %s", defName.c_str(), reason.c_str());
			if (error != nullptr) {
				*error = std::move(reason);
			}
			return false;
		};
		const AssetDefinition* def = getDefinition(defName);
		if (def == nullptr) {
			return refuse("no def has the name");
		}

		if (def->assetType != AssetType::Procedural) {
			return refuse("it is not procedural");
		}
		if (!def->ageClasses.empty() && traits.ageClass >= def->ageClasses.size()) {
			return refuse("it has no age class " + std::to_string(traits.ageClass));
		}

		// Set up generation context
		GenerationContext ctx;
		ctx.seed = seed;
		ctx.variantIndex = traits.variant;
		if (!def->ageClasses.empty()) {
			ctx.ageClass = def->ageClasses[traits.ageClass].name;
		}
		if (def->role == AssetRole::Ground) {
			ctx.periodMeters = def->ground.periodMeters;
		}
		if (!def->detailLevels.empty()) {
			const uint8_t built = level.value_or(referenceDetailLevel(def->detailLevels));
			if (built >= def->detailLevels.size()) {
				return refuse("it has no detail level " + std::to_string(built));
			}
			ctx.detailPxPerMeter = def->detailLevels[built];
		}
		if (!mark.empty()) {
			ctx.mark = std::string(mark);
		}
		outAsset.clear();

		// Check if this is a Lua script generator
		if (def->isLuaGenerator()) {
			try {
				const std::string resolvedScriptPath = resolveScriptPath(*def).string();
				if (resolvedScriptPath.empty()) {
					return refuse(def->scriptPath + " is a shared script, and no shared scripts folder is set");
				}
				LOG_DEBUG(Engine, "Resolved script: %s -> %s", def->scriptPath.c_str(), resolvedScriptPath.c_str());

				LuaGenerator luaGen(resolvedScriptPath, preludeDir());
				const bool generated = luaGen.generate(ctx, def->params, outAsset);
				if (!generated && error != nullptr) {
					*error = luaGen.lastError();
				}
				return generated;
			} catch (const std::exception& e) {
				return refuse(e.what());
			}
		}

		if (def->generatorName.empty()) {
			return refuse("it has no <generator> with a <scriptPath> or a <name>");
		}
		// Create C++ generator from registry
		auto generator = GeneratorRegistry::Get().create(def->generatorName.c_str());
		if (!generator) {
			return refuse("no generator is named '" + def->generatorName + "'");
		}

		return generator->generate(ctx, def->params, outAsset) || refuse("the generator '" + def->generatorName + "' failed");
	}

	bool AssetRegistry::buildPaths(
		const std::string& defName, uint32_t seed, TessellatedPaths& outPaths, float maxPixelsPerMeter, std::string_view mark, std::string* error
	) {
		outPaths = {};
		if (error != nullptr) {
			error->clear();
		}
		const AssetDefinition* def = getDefinition(defName);
		if (def == nullptr) {
			LOG_ERROR(Engine, "buildPaths: definition not found: %s", defName.c_str());
			if (error != nullptr) {
				*error = "no def has the name";
			}
			return false;
		}
		const auto					 start = std::chrono::steady_clock::now();
		const std::optional<uint8_t> level =
			std::isinf(maxPixelsPerMeter) ? std::nullopt : std::optional<uint8_t>(detailLevelFor(def->detailLevels, maxPixelsPerMeter));
		GeneratedAsset asset;
		const bool drawn = def->role == AssetRole::Ground && def->assetType == AssetType::Simple
							   ? readGroundSvgVariant(*def, seed, asset, error)
							   : generateAsset(defName, seed, asset, {}, error, level, def->drawsMark(mark) ? mark : std::string_view{});
		if (!drawn) {
			return false;
		}
		outPaths.generateMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

		if (def->role == AssetRole::Ground) {
			rankUnsetHeights(asset); // before the wrap, so a copy keeps its original's rank
			wrapGroundPaths(asset, def->ground.periodMeters);
		}
		outPaths.tessellate(asset, maxPixelsPerMeter);
		return true;
	}

	bool AssetRegistry::buildMeshes(
		const std::string& defName, uint32_t seed, std::vector<cedar::TessellatedMesh>& outMeshes, float pixelsPerMeter, std::string_view mark
	) {
		outMeshes.clear();

		const AssetDefinition* def = getDefinition(defName);
		if (def == nullptr) {
			LOG_ERROR(Engine, "buildMeshes: definition not found: %s", defName.c_str());
			return false;
		}

		// A garment is its picture by itself, made of what it is when nothing says.
		if (def->assetType == AssetType::Garment) {
			BuiltTemplate picture = buildTemplate(*def, {}, detailLevelFor(def->detailLevels, pixelsPerMeter), {}, usualMaterial(*this, defName));
			if (!picture.mesh.has_value()) {
				LOG_ERROR(Engine, "%s", picture.error.c_str());
				return false;
			}
			outMeshes.push_back(std::move(*picture.mesh));
			return true;
		}

		// A figure has a mesh a pose and no template: it stands facing the viewer in its first outfit, seen from the
		// front.
		if (def->assetType == AssetType::Figure) {
			const std::optional<FigureLook> look = figureLook(*def, *this);
			const ClipDef*					stand = look.has_value() ? look->figure->clip("stand") : nullptr;
			if (stand == nullptr) {
				return false;
			}
			FigureMesh standing = buildFigureMesh({
				.figure = *look->figure,
				.body = look->body,
				.outfit = look->outfit,
				.clip = *stand,
				.level = detailLevelFor(look->figure->detailLevels, pixelsPerMeter),
				.viewpoint = Viewpoint::Front,
				.view = GameViewConfig::Get().config(),
			});
			if (!standing.error.empty() || standing.mesh.vertices.empty()) {
				return false;
			}
			outMeshes.push_back(std::move(standing.mesh));
			return true;
		}

		// A simple asset other than a ground tile, or a parts item, is one drawing; reuse the cached, normalized template.
		if (def->assetType != AssetType::Procedural && def->role != AssetRole::Ground) {
			const cedar::TessellatedMesh* tmpl = getTemplate(templateId(defName, TreeTraits{}, mark));
			if (tmpl == nullptr || tmpl->vertices.empty()) {
				return false;
			}
			outMeshes.push_back(*tmpl);
			return true;
		}

		// Procedural assets and ground tiles: this seed's form fresh (uncached), tessellated.
		TessellatedPaths paths;
		return buildPaths(defName, seed, paths, pixelsPerMeter, mark) && paths.meshesAt(pixelsPerMeter, outMeshes);
	}

	bool AssetRegistry::buildMesh(const std::string& defName, uint32_t seed, cedar::TessellatedMesh& outMesh, float pixelsPerMeter) {
		outMesh.clear();

		std::vector<cedar::TessellatedMesh> meshes;
		if (!buildMeshes(defName, seed, meshes, pixelsPerMeter)) {
			return false;
		}
		return takeSingleMesh(defName, meshes, outMesh);
	}

	void AssetRegistry::clear() {
		// Finish any in-flight async load before tearing down the data it writes.
		if (m_loadThread.joinable()) {
			m_loadThread.join();
		}
		stopSilhouettePrewarm();
		definitions.clear();
		partsSources.clear();
		scaledPartsDefs.clear();
		clearCaches();
		largestCollisionReach.store(0.0F, std::memory_order_relaxed);
		largestCollidingScale.store(0.0F, std::memory_order_relaxed);
		groupIndex.clear();
		// Reset the string-interning index too (mirrors clearDefinitions); otherwise name<->id
		// and capability lookups return stale mappings for now-destroyed defs until a reload.
		m_defNameToId.clear();
		m_idToDefName.clear();
		m_idToDefinition.clear();
		m_capabilityMasks.clear();
		m_edibleItemNames.clear();
		m_edibleItemIds.clear();
		m_harvestablesByYieldId.clear();
		m_harvestYieldIds.clear();
		m_validationReport.issues.clear();
		m_loadProgress.started.store(false);
		m_loadProgress.done.store(false);
		m_loadProgress.defsLoaded.store(0);
	}

	std::vector<std::string> AssetRegistry::getDefinitionNames() const {
		std::vector<std::string> names;
		names.reserve(definitions.size());
		for (const auto& [name, _] : definitions) {
			names.push_back(name);
		}
		return names;
	}

	// ============================================================================
	// Group Index Implementation
	// ============================================================================

	void AssetRegistry::buildGroupIndex() {
		groupIndex.clear();

		for (const auto& [defName, def] : definitions) {
			for (const auto& group : def.placement.groups) {
				groupIndex[group].push_back(defName);
			}
		}

		if (!groupIndex.empty()) {
			LOG_DEBUG(Engine, "Built group index: %zu groups", groupIndex.size());
		}
	}

	std::vector<std::string> AssetRegistry::getGroupMembers(const std::string& groupName) const {
		auto it = groupIndex.find(groupName);
		if (it != groupIndex.end()) {
			return it->second;
		}
		return {};
	}

	std::vector<std::string> AssetRegistry::getGroups() const {
		std::vector<std::string> groups;
		groups.reserve(groupIndex.size());
		for (const auto& [name, _] : groupIndex) {
			groups.push_back(name);
		}
		return groups;
	}

	bool AssetRegistry::hasGroup(const std::string& groupName) const {
		return groupIndex.find(groupName) != groupIndex.end();
	}

	// ============================================================================
	// String Interning Implementation
	// ============================================================================

	void AssetRegistry::buildDefNameIndex() {
		m_defNameToId.clear();
		m_idToDefName.clear();
		m_idToDefinition.clear();
		m_capabilityMasks.clear();
		m_edibleItemNames.clear();
		m_edibleItemIds.clear();
		m_harvestablesByYieldId.clear();
		m_harvestYieldIds.clear();

		// Build ID mapping for all definitions
		for (const auto& [defName, def] : definitions) {
			const uint32_t id = internName(defName);
			m_idToDefinition[id] = &def;
			m_capabilityMasks[id] = computeCapabilityMask(def);
			if (def.isEdible()) {
				m_edibleItemNames.push_back(defName);
				m_edibleItemIds.push_back(id);
			}
		}
		std::sort(m_edibleItemNames.begin(), m_edibleItemNames.end());
		std::sort(m_edibleItemIds.begin(), m_edibleItemIds.end());
		// Filed once every definition has its id, so a yield's id is its definition's.
		for (const auto& [defName, def] : definitions) {
			indexHarvestYield(def, m_defNameToId[defName]);
		}
		shoreDefNameId();

		LOG_DEBUG(Engine, "Built defName index: %zu definitions", definitions.size());
	}

	const AssetDefinition* AssetRegistry::siteOf(const std::string& defName) const {
		const auto site = std::ranges::find_if(definitions, [&defName](const auto& entry) {
			return entry.second.isSite() && entry.second.capabilities.harvestable->becomes == defName;
		});
		return site != definitions.end() ? &site->second : nullptr;
	}

	void AssetRegistry::indexHarvestYield(const AssetDefinition& def, uint32_t id) {
		if (id < m_harvestYieldIds.size()) {
			m_harvestYieldIds[id] = 0;
		}
		if (!def.capabilities.harvestable.has_value() || def.capabilities.harvestable->yieldDefName.empty()) {
			return;
		}
		const uint32_t yieldId = internName(def.capabilities.harvestable->yieldDefName);
		if (id >= m_harvestYieldIds.size()) {
			m_harvestYieldIds.resize(id + 1, 0);
		}
		m_harvestYieldIds[id] = yieldId;
		if (yieldId >= m_harvestablesByYieldId.size()) {
			m_harvestablesByYieldId.resize(yieldId + 1);
		}
		auto&	   ids = m_harvestablesByYieldId[yieldId];
		const auto at = std::lower_bound(ids.begin(), ids.end(), id);
		if (at == ids.end() || *at != id) {
			ids.insert(at, id);
		}
	}

	uint32_t AssetRegistry::internName(const std::string& defName) {
		if (const auto it = m_defNameToId.find(defName); it != m_defNameToId.end()) {
			return it->second;
		}
		if (m_idToDefName.empty()) {
			// The first name into an empty table: seat the reserved invalid id 0 before it.
			m_idToDefName.push_back("");
			m_idToDefinition.push_back(nullptr);
			m_capabilityMasks.push_back(0);
		}
		const auto id = static_cast<uint32_t>(m_idToDefName.size());
		if (id == kMostDefNames + 1) { // said once, not for each name after it
			LOG_ERROR(Engine, "More than %u names: '%s' can't be numbered", kMostDefNames, defName.c_str());
			m_validationReport.add(Severity::Error, defName, "defName", "More names than can be numbered", std::to_string(kMostDefNames));
		}
		m_defNameToId[defName] = id;
		m_idToDefName.push_back(defName);
		m_idToDefinition.push_back(nullptr);
		m_capabilityMasks.push_back(0);
		return id;
	}

	const std::vector<uint32_t>& AssetRegistry::harvestablesYielding(uint32_t yieldDefNameId) const {
		if (yieldDefNameId < m_harvestablesByYieldId.size()) {
			return m_harvestablesByYieldId[yieldDefNameId];
		}
		static const std::vector<uint32_t> kNone;
		return kNone;
	}

	uint32_t AssetRegistry::getDefNameId(const std::string& defName) const {
#ifdef DEVELOPMENT_BUILD
		if (m_countingNameLookups.load(std::memory_order_relaxed)) {
			m_nameLookups.fetch_add(1, std::memory_order_relaxed);
		}
#endif
		auto it = m_defNameToId.find(defName);
		if (it != m_defNameToId.end()) {
			return it->second;
		}
		return 0; // Invalid ID
	}

	const std::string& AssetRegistry::getDefName(uint32_t id) const {
		if (id < m_idToDefName.size()) {
			return m_idToDefName[id];
		}
		static const std::string kEmptyString;
		return kEmptyString;
	}

	uint16_t AssetRegistry::getCapabilityMask(uint32_t id) const {
		if (id < m_capabilityMasks.size()) {
			return m_capabilityMasks[id];
		}
		return 0;
	}

	bool AssetRegistry::hasCapability(uint32_t id, CapabilityType capability) const {
		uint16_t mask = getCapabilityMask(id);
		return (mask & static_cast<uint16_t>(1U << static_cast<uint8_t>(capability))) != 0;
	}

	float AssetRegistry::getItemMassKg(const std::string& defName) const {
		const auto* def = getDefinition(defName);
		if (def != nullptr && def->itemProperties.has_value()) {
			return def->itemProperties->massKg;
		}
		return 1.0F;
	}

	float AssetRegistry::itemMassKg(uint32_t id) const {
		const auto* def = getDefinitionById(id);
		return def != nullptr && def->itemProperties.has_value() ? def->itemProperties->massKg : 1.0F;
	}

	uint32_t AssetRegistry::harvestYieldId(uint32_t id) const {
		return id < m_harvestYieldIds.size() ? m_harvestYieldIds[id] : 0U;
	}

	bool AssetRegistry::yieldsEdible(uint32_t id) const {
		const auto* yield = getDefinitionById(harvestYieldId(id));
		return yield != nullptr && yield->isEdible();
	}

	const std::string& AssetRegistry::getToolType(uint32_t id) const {
		const auto* def = getDefinitionById(id);
		if (def != nullptr) {
			return def->toolType;
		}
		static const std::string kEmptyString;
		return kEmptyString;
	}

	uint32_t AssetRegistry::registerSyntheticDefinition(const std::string& defName, uint16_t capabilityMask) {
		// Check if already registered
		auto it = m_defNameToId.find(defName);
		if (it != m_defNameToId.end()) {
			// A name first interned as an undefined harvest yield has an id but no definition and no
			// capabilities; the synthetic definition gives it its capabilities. A real definition keeps its own.
			if (m_idToDefinition[it->second] == nullptr) {
				m_capabilityMasks[it->second] = capabilityMask;
			}
			return it->second;
		}

		const uint32_t newId = internName(defName);
		m_capabilityMasks[newId] = capabilityMask;

		LOG_DEBUG(Engine, "Registered synthetic definition '%s' with ID %u, capabilities 0x%04X", defName.c_str(), newId, capabilityMask);

		return newId;
	}

	uint32_t AssetRegistry::shoreDefNameId() {
		static const std::string kShoreDefName = "Terrain_Shore";
		if (const uint32_t id = getDefNameId(kShoreDefName); id != 0) {
			return id;
		}
		return registerSyntheticDefinition(
			kShoreDefName,
			static_cast<uint16_t>(
				(1U << static_cast<unsigned>(CapabilityType::Drinkable)) | (1U << static_cast<unsigned>(CapabilityType::Washable))
			)
		);
	}

	// ============================================================================
	// Testing API
	// ============================================================================

	void AssetRegistry::registerTestDefinition(AssetDefinition def) {
		stopSilhouettePrewarm(); // it adds to what a build reads
		std::string defName = def.defName;
		const uint16_t mask = computeCapabilityMask(def);
		const bool edible = def.isEdible();
		if (const auto previous = definitions.find(defName);
			previous != definitions.end() && previous->second.capabilities.harvestable.has_value()) {
			const uint32_t previousYieldId = getDefNameId(previous->second.capabilities.harvestable->yieldDefName);
			if (previousYieldId < m_harvestablesByYieldId.size()) {
				std::erase(m_harvestablesByYieldId[previousYieldId], getDefNameId(defName));
			}
		}
		for (auto& [group, members] : groupIndex) {
			std::erase(members, defName);
		}
		for (const std::string& group : def.placement.groups) {
			groupIndex[group].push_back(defName);
		}
		definitions[defName] = std::move(def);

		const auto edibleAt = std::lower_bound(m_edibleItemNames.begin(), m_edibleItemNames.end(), defName);
		const bool listed = edibleAt != m_edibleItemNames.end() && *edibleAt == defName;
		if (edible && !listed) {
			m_edibleItemNames.insert(edibleAt, defName);
		} else if (!edible && listed) {
			m_edibleItemNames.erase(edibleAt);
		}

		// Assign the interning id by APPENDING, never by rebuilding the whole index. A full rebuild
		// iterates the unordered definitions map, so every prior id could be reshuffled when the map
		// rehashes -- making a defNameId captured between two registrations silently come to name a
		// different definition (it stayed put on MSVC, reordered on libstdc++, surfacing as a CI-only
		// AIDecisionSystem failure). Appending keeps already-issued ids stable across registrations.
		const AssetDefinition& stored = definitions[defName];
		// Re-registering a name keeps its id.
		const uint32_t id = internName(defName);
		m_capabilityMasks[id] = mask;
		m_idToDefinition[id] = &stored;
		indexHarvestYield(stored, id);
		const auto edibleIdAt = std::lower_bound(m_edibleItemIds.begin(), m_edibleItemIds.end(), id);
		const bool idListed = edibleIdAt != m_edibleItemIds.end() && *edibleIdAt == id;
		if (edible && !idListed) {
			m_edibleItemIds.insert(edibleIdAt, id);
		} else if (!edible && idListed) {
			m_edibleItemIds.erase(edibleIdAt);
		}

		admitCollisionShapes({defName});
		LOG_DEBUG(Engine, "Registered test definition: %s", defName.c_str());
	}

	void AssetRegistry::clearCaches() {
		stopSilhouettePrewarm();
		{
			std::lock_guard<std::mutex> lk(templateCacheMutex);
			m_templateIds.clear();
			m_templates.clear();
			retiredTemplateMeshes.clear();
		}
		m_maxReach.store(0.0F, std::memory_order_relaxed);
		partsReach.store(0.0F, std::memory_order_relaxed);
		{
			std::lock_guard<std::mutex> lk(layoutMutex);
			layoutIds.clear();
			layouts.clear();
			freeLayoutIds.clear();
		}
		cacheGeneration.fetch_add(1, std::memory_order_acq_rel);
		{
			std::lock_guard<std::mutex> lk(m_motionCacheMutex);
			m_motionCache.clear();
		}
		{
			std::lock_guard<std::mutex> lk(m_silhouetteCacheMutex);
			m_silhouetteCache.clear();
		}
	}

	void AssetRegistry::clearDefinitions() {
		stopSilhouettePrewarm();
		definitions.clear();
		partsSources.clear();
		scaledPartsDefs.clear();
		clearCaches();
		largestCollisionReach.store(0.0F, std::memory_order_relaxed);
		largestCollidingScale.store(0.0F, std::memory_order_relaxed);
		groupIndex.clear();
		m_defNameToId.clear();
		m_idToDefName.clear();
		m_idToDefinition.clear();
		m_capabilityMasks.clear();
		m_edibleItemNames.clear();
		m_edibleItemIds.clear();
		m_harvestablesByYieldId.clear();
		m_harvestYieldIds.clear();
		LOG_DEBUG(Engine, "Cleared all definitions");
	}

} // namespace assets
