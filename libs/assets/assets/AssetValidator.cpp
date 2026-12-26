#include "assets/AssetValidator.h"

#include "assets/AssetDefinition.h"
#include "assets/CheckedSvg.h"
#include "assets/CreatureConfigFiles.h"
#include "assets/GroundLayer.h"
#include "assets/GroundSvg.h"
#include "assets/GroundTint.h"
#include "assets/NamedFiles.h"
#include "assets/TreeDefSchema.h"

#include <world/Surface.h>

#include <pugixml.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <unordered_map>

namespace assets {

	namespace fs = std::filesystem;

	void ValidationReport::add(
		Severity severity, std::string defName, std::string field, std::string message, std::string context, std::vector<std::string> parts
	) {
		issues.push_back({severity, std::move(defName), std::move(field), std::move(message), std::move(context), std::move(parts)});
	}

	int ValidationReport::errorCount() const {
		return static_cast<int>(std::count_if(issues.begin(), issues.end(), [](const ValidationIssue& i) { return i.severity == Severity::Error; }));
	}

	int ValidationReport::warningCount() const {
		return static_cast<int>(std::count_if(issues.begin(), issues.end(), [](const ValidationIssue& i) { return i.severity == Severity::Warning; }));
	}

	bool ValidationReport::hasErrors() const {
		return errorCount() > 0;
	}

	namespace {

		// The ground's pictures are laid again from the start every so many metres.
		constexpr double kGroundWrapMeters = 512.0;

		bool isKnownAssetType(const std::string& s) {
			return s == "simple" || s == "Simple" || s == "procedural" || s == "Procedural" || s == "parts" || s == "Parts" || s == "figure" ||
				   s == "garment";
		}

		// Every file a parts def's drawings name (its parts' tops and sides, and its area drawings), so they
		// count as referenced. Whether each exists and reads is checked where the def loads (PartsAsset.h).
		void collectPartsDrawings(const pugi::xml_node& node, const fs::path& assetFolder, NamedFiles& files, std::set<std::string>& referenced) {
			for (const char* attribute : {"drawing", "file"}) {
				if (const pugi::xml_attribute named = node.attribute(attribute); named && named.value()[0] != '\0') {
					if (const NamedFiles::Resolved file = files.resolve({.written = named.value(), .folder = assetFolder, .shared = {}}); file.problem.empty()) {
						referenced.insert(file.path.lexically_normal().string());
					}
				}
			}
			for (const pugi::xml_node child : node.children()) {
				collectPartsDrawings(child, assetFolder, files, referenced);
			}
		}

		bool isSimpleAssetType(const std::string& s) {
			return s == "simple" || s == "Simple";
		}

		bool isGroundRole(const std::string& s) {
			return s == "ground" || s == "Ground";
		}

		bool isKnownRole(const std::string& s) {
			return s == "groundcover" || s == "Groundcover" || s == "worldobject" || s == "WorldObject" || isGroundRole(s);
		}

		bool isWholeNumber(double v) {
			return std::abs(v - std::round(v)) < 1e-6;
		}

		constexpr int	 kMinGroundPixelsPerMeter = 16;
		constexpr int	 kMaxGroundPixelsPerMeter = 512;

		struct GroundSvgsArgs {
			pugi::xml_node	   assetDef;
			const std::string& defName;
			const fs::path&	   assetFolder;
			float			   periodMeters = 0.0F;
			uint32_t		   pixelsPerMeter = 0;
		};

		// An SVG ground def's SVGs, each read the way the bake reads it (GroundSvg.h). A name the game may not open or a
		// file that can't be read is left to the svgPath check.
		void validateGroundSvgs(const GroundSvgsArgs& args, NamedFiles& files, ValidationReport& report) {
			for (const pugi::xml_node svgNode : args.assetDef.children("svgPath")) {
				const std::string svgPath = svgNode.text().as_string();
				if (svgPath.empty()) {
					continue;
				}
				const NamedFiles::Resolved named = files.resolve({.written = svgPath, .folder = args.assetFolder, .shared = {}});
				if (!named.problem.empty()) {
					continue;
				}
				const fs::path&					 file = named.path;
				const std::optional<std::string> bytes = readSvgFile(file);
				if (!bytes.has_value()) {
					continue;
				}
				std::vector<std::string> issues;
				static_cast<void>(readGroundSvg(
					{.svg = std::as_bytes(std::span(*bytes)),
					 .periodMeters = args.periodMeters,
					 .pixelsPerMeter = args.pixelsPerMeter,
					 .name = file.string()},
					issues
				));
				for (const std::string& issue : issues) {
					report.add(Severity::Error, args.defName, "svgPath", svgPath + ": " + issue, file.string());
				}
			}
		}

		// Ground defs are baked into texture arrays, so their settings have hard limits (GroundLayer.h).
		// `surfaceToDef` carries the surfaces already claimed across files, to catch two defs painting one,
		// and `layerSizes` each layer size in use and the first def using it, for the bank's array count.
		void validateGroundDef(
			const pugi::xml_node&						  assetDef,
			const std::string&							  defName,
			const fs::path&								  assetFolder,
			const std::string&							  file,
			std::unordered_map<std::string, std::string>& surfaceToDef,
			std::map<int, std::vector<std::string>>&	  layerSizes,
			NamedFiles&									  files,
			ValidationReport&							  report
		) {
			const std::string defInFile = defName + " in " + file;
			const std::string surfaceName = assetDef.child("surface").text().as_string();
			const auto		  surface = world::surfaceFromString(surfaceName);
			if (!surface.has_value()) {
				report.add(Severity::Error, defName, "surface", "Ground def needs a <surface> naming a world surface", surfaceName);
			} else if (*surface == world::Surface::Water) {
				report.add(Severity::Error, defName, "surface", "Water is not a land surface; ground tiles paint land only", surfaceName);
			} else if (const auto claimed = surfaceToDef.emplace(surfaceName, defInFile); !claimed.second) {
				report.add(Severity::Error, defName, "surface", "Another ground def already paints this surface", claimed.first->second + " and " + defInFile);
			}

			if (const pugi::xml_node speedNode = assetDef.child("speedModifier")) {
				const double speedModifier = speedNode.text().as_double(0.0);
				if (!std::isfinite(speedModifier) || speedModifier <= 0.0) {
					report.add(
						Severity::Error, defName, "speedModifier", "speedModifier must be positive (1.0 = no change)", speedNode.text().as_string()
					);
				}
			}

			const bool	 svgDef = isSimpleAssetType(assetDef.child("assetType").text().as_string());
			const auto	 svgNodes = assetDef.children("svgPath");
			const size_t svgCount = static_cast<size_t>(std::distance(svgNodes.begin(), svgNodes.end()));

			const GroundParams defaults;

			const pugi::xml_node pixelsNode = assetDef.child("pixelsPerMeter");
			const int			 pixelsPerMeter = pixelsNode ? pixelsNode.text().as_int(0) : static_cast<int>(defaults.pixelsPerMeter);
			const bool			 pixelsValid = pixelsPerMeter >= kMinGroundPixelsPerMeter && pixelsPerMeter <= kMaxGroundPixelsPerMeter &&
									   (pixelsPerMeter & (pixelsPerMeter - 1)) == 0;
			if (!pixelsValid) {
				report.add(
					Severity::Error, defName, "pixelsPerMeter", "pixelsPerMeter must be a power of two from 16 to 512", pixelsNode.text().as_string()
				);
			}

			const pugi::xml_node periodNode = assetDef.child("period");
			const double		 period = periodNode ? periodNode.text().as_double(0.0) : static_cast<double>(defaults.periodMeters);
			const bool			 periodValid = period > 0.0 && isWholeNumber(kGroundWrapMeters / period);
			if (!periodValid) {
				report.add(Severity::Error, defName, "period", "period must divide 512 (meters) exactly so tiles line up where the ground is laid again", periodNode.text().as_string());
			} else if (pixelsValid) {
				const GroundLayer layer = groundLayer(period, pixelsPerMeter);
				if (!layer.whole) {
					report.add(
						Severity::Error,
						defName,
						"period",
						"period x pixelsPerMeter must be a whole number of pixels",
						periodNode.text().as_string()
					);
				} else if (!layer.inRange) {
					report.add(
						Severity::Error,
						defName,
						"period",
						"period x pixelsPerMeter must be from 1 to " + std::to_string(kMaxGroundLayerSize) +
							" pixels; the baker takes no bigger layer",
						std::to_string(layer.texels) + " px at " + std::to_string(pixelsPerMeter) + " px/m"
					);
				} else {
					layerSizes[layer.texels].push_back(defInFile);
				}
			}

			const pugi::xml_node variantNode = assetDef.child("variantCount");
			if (svgDef) {
				// The SVG list is the variant list.
				if (svgCount == 0) {
					report.add(
						Severity::Error,
						defName,
						"svgPath",
						"An SVG ground def (assetType simple) needs one or more <svgPath>s, one a variant"
					);
				} else if (!groundVariantCountSupported(static_cast<int64_t>(svgCount))) {
					report.add(
						Severity::Error,
						defName,
						"variantCount",
						"An SVG ground def bakes 1 to " + std::to_string(kMaxGroundVariants) + " variants, one an <svgPath>",
						std::to_string(svgCount) + " <svgPath>s"
					);
				}
				if (variantNode && variantNode.text().as_llong(-1) != static_cast<long long>(svgCount)) {
					report.add(
						Severity::Error,
						defName,
						"variantCount",
						"An SVG ground def's variants are its <svgPath>s; leave <variantCount> out or make it their count (" +
							std::to_string(svgCount) + ")",
						variantNode.text().as_string()
					);
				}
				if (periodValid) {
					validateGroundSvgs(
						{.assetDef = assetDef,
						 .defName = defName,
						 .assetFolder = assetFolder,
						 .periodMeters = static_cast<float>(period),
						 .pixelsPerMeter = pixelsValid ? static_cast<uint32_t>(pixelsPerMeter) : defaults.pixelsPerMeter},
						files,
						report
					);
				}
			} else if (variantNode && !groundVariantCountSupported(variantNode.text().as_llong(0))) {
				report.add(
					Severity::Error,
					defName,
					"variantCount",
					"variantCount must be from 1 to " + std::to_string(kMaxGroundVariants) + " for a ground def",
					variantNode.text().as_string()
				);
			}

			const std::string rotate = assetDef.child("rotate").text().as_string();
			if (!rotate.empty() && rotate != "free" && rotate != "Free" && rotate != "quarter" && rotate != "Quarter" && rotate != "none" &&
				rotate != "None" && rotate != "mirror" && rotate != "Mirror") {
				report.add(Severity::Warning, defName, "rotate", "Unknown rotate; the loader treats it as free", rotate);
			}

			if (assetDef.child("placement").child("biome")) {
				report.add(Severity::Error, defName, "placement", "Ground defs are never placed in the world; remove the <biome> rules");
			}

			std::vector<GroundMacroIssue> macroIssues;
			readGroundMacro(assetDef, macroIssues);
			for (GroundMacroIssue& issue : macroIssues) {
				report.add(Severity::Error, defName, "macro", "<" + issue.field + "> " + issue.message, std::move(issue.value));
			}

			const bool						   landSurface = surface.has_value() && *surface != world::Surface::Water;
			std::vector<GroundTransitionIssue> transitionIssues;
			readGroundTransitions(assetDef, landSurface ? surface : std::nullopt, transitionIssues);
			for (GroundTransitionIssue& issue : transitionIssues) {
				report.add(issue.error ? Severity::Error : Severity::Warning, defName, "transition", std::move(issue.message), std::move(issue.context));
			}
		}

		// True when the folder's own def XML (<folder>/<folder>.xml) names xmlFile in a <motion>
		// element, which is how the loader finds a motion clips file; it is not an orphan.
		bool isReferencedMotionFile(const fs::path& xmlFile, NamedFiles& files) {
			const fs::path	   folder = xmlFile.parent_path();
			pugi::xml_document doc;
			if (!doc.load_file((folder / (folder.filename().string() + ".xml")).string().c_str())) {
				return false;
			}
			for (const pugi::xml_node assetDef : doc.child("AssetDefinitions").children("AssetDef")) {
				const std::string motion = assetDef.child_value("motion");
				if (!motion.empty() && files.resolve({.written = motion, .folder = folder, .shared = {}}).path.lexically_normal() == xmlFile.lexically_normal()) {
					return true;
				}
			}
			return false;
		}

		// True when `folder` holds a file named exactly <folder>.xml, the way the registry's walk matches a
		// definition; the filesystem is not asked, since it ignores case on Windows.
		bool hasDefinitionNamedForFolder(const fs::path& folder) {
			const fs::path		   expected = folder.filename().string() + ".xml";
			std::error_code		   ec;
			fs::directory_iterator entries(folder, ec);
			for (const fs::directory_iterator end; !ec && entries != end; entries.increment(ec)) {
				std::error_code entryEc;
				if (entries->path().filename() == expected && entries->is_regular_file(entryEc)) {
					return true;
				}
			}
			return false;
		}

		bool isSlash(char character) {
			return character == '/' || character == '\\';
		}

		// Every "<root>/" in `text` becomes `shown`, whichever slashes either is written with. True when there was one.
		bool replaceRoot(std::string& text, const fs::path& root, std::string_view shown) {
			std::string folder = root.string();
			while (!folder.empty() && isSlash(folder.back())) {
				folder.pop_back();
			}
			if (folder.empty()) {
				return false;
			}
			const auto sameCharacter = [](char left, char right) { return left == right || (isSlash(left) && isSlash(right)); };
			bool	   replaced = false;
			auto	   from = text.begin();
			while (true) {
				const auto found = std::search(from, text.end(), folder.begin(), folder.end(), sameCharacter);
				if (found == text.end()) {
					return replaced;
				}
				const auto at = static_cast<size_t>(found - text.begin());
				const auto after = at + folder.size();
				if (after < text.size() && isSlash(text[after])) {
					text.replace(at, folder.size() + 1, shown);
					from = text.begin() + static_cast<std::ptrdiff_t>(at + shown.size());
					replaced = true;
				} else {
					from = text.begin() + static_cast<std::ptrdiff_t>(at + 1);
				}
			}
		}

		std::string shownFromRoots(std::string text, const IssueRoots& roots) {
			const bool fromDefinitions = replaceRoot(text, roots.definitions, "");
			const bool fromShared = replaceRoot(text, roots.sharedScripts, kSharedFilePrefix);
			if (fromDefinitions || fromShared) {
				std::ranges::replace(text, '\\', '/');
			}
			return text;
		}

	} // namespace

	bool messageNames(std::string_view message, std::string_view context) {
		if (context.empty()) {
			return true;
		}
		const auto isLetterOrDigit = [&message](size_t index) {
			return index < message.size() && std::isalnum(static_cast<unsigned char>(message[index])) != 0;
		};
		// Whether the character there runs on into a word or a path beside it. A dot does only between two
		// letters or digits ("2.5", "tree.xml"), so one that ends a sentence does not.
		const auto joins = [&message, &isLetterOrDigit](size_t index) {
			const char character = message[index];
			if (character == '.') {
				return index > 0 && isLetterOrDigit(index - 1) && isLetterOrDigit(index + 1);
			}
			return isLetterOrDigit(index) || character == '_' || character == '-' || isSlash(character);
		};
		for (size_t at = message.find(context); at != std::string_view::npos; at = message.find(context, at + 1)) {
			const size_t end = at + context.size();
			if ((at == 0 || !joins(at - 1)) && (end == message.size() || !joins(end))) {
				return true;
			}
		}
		return false;
	}

	std::string describeIssue(const ValidationIssue& issue, const IssueRoots& roots) {
		const std::string message = shownFromRoots(issue.message, roots);
		const std::string context = shownFromRoots(issue.context, roots);
		if (issue.defName.empty()) {
			return messageNames(message, context) ? message : context + ": " + message;
		}
		return issue.defName + ": " + message + (messageNames(message, context) ? "" : " (" + context + ")");
	}

	namespace {

		// What is checked over every folder of a load together.
		struct Library {
			// defName -> file it was first declared in, for duplicate detection.
			std::unordered_map<std::string, std::string> defNameToFile;

			// Surface name -> the ground def that paints it, and its file.
			std::unordered_map<std::string, std::string> groundSurfaceToDef;

			// Ground layer size -> the defs baking layers of it, and their files.
			std::map<int, std::vector<std::string>> groundLayerSizes;
		};

	} // namespace

	static void validateFolder(const fs::path& assetsRoot, const fs::path& sharedScriptsPath, Library& library, ValidationReport& report) {
		// Each filesystem probe gets its own error_code so a transient failure on
		// one path can't poison traversal or later checks.
		const auto pathExists = [](const fs::path& p) {
			std::error_code e;
			return fs::exists(p, e);
		};

		std::error_code rootEc;
		if (!fs::is_directory(assetsRoot, rootEc)) {
			report.add(Severity::Error, "", "", "Assets root not found or not a directory", assetsRoot.string());
			return;
		}

		// What each def names is checked here only if the game may open it: AssetRegistry, which drops a name it may not,
		// reports those as it reads the def.
		NamedFiles files;

		// A file whose name can't be opened or shown is one error of the nearest folder whose name can.
		std::set<fs::path> foldersWithUnencodable;
		const auto		   reportUnencodable = [&](const fs::path& file) {
			fs::path folder = file.parent_path();
			while (!systemEncodes(folder)) {
				folder = folder.parent_path();
			}
			if (foldersWithUnencodable.insert(folder).second) {
				report.add(Severity::Error, "", "", std::string("A file or folder in this folder ") + kUnencodableName, folder.string());
			}
		};

		// Each creature folder (<root>/creatures/<Name>) with its definition holds its config beside it, checked by the
		// finder the game's config loading uses, so a structural fault is an error here as it is in the game. A folder
		// with no definition is walked as any other folder. One whose definition this walk itself flags (unreadable,
		// no <AssetDefinitions>) gets that one message: the finder adds nothing, and its other files no warning.
		std::vector<fs::path> creatureFolders;
		std::error_code		  creaturesEc;
		const fs::path		  creaturesRoot = assetsRoot / "creatures";
		if (fs::is_directory(creaturesRoot, creaturesEc)) {
			fs::directory_iterator creatures(creaturesRoot, creaturesEc);
			for (const fs::directory_iterator creaturesEnd; !creaturesEc && creatures != creaturesEnd; creatures.increment(creaturesEc)) {
				const fs::path folder = creatures->path().lexically_normal();
				if (!systemEncodes(folder)) {
					continue; // the walk below reports its definition
				}
				std::error_code folderEc;
				const bool		isFolder = creatures->is_directory(folderEc);
				if (folderEc) {
					report.add(Severity::Warning, "", "", "Could not read a creature folder: " + folderEc.message(), folder.string());
					continue;
				}
				if (!isFolder || !hasDefinitionNamedForFolder(folder)) {
					continue;
				}
				creatureFolders.push_back(folder);
				pugi::xml_document definition;
				if (!definition.load_file((folder / (folder.filename().string() + ".xml")).string().c_str()) ||
					!definition.child("AssetDefinitions")) {
					continue;
				}
				for (const std::string& error : creatureConfigFiles(folder).errors) {
					report.add(Severity::Error, folder.filename().string(), "", error, folder.string());
				}
			}
			if (creaturesEc) {
				report.add(
					Severity::Warning, "", "", "Stopped scanning the creature folders after a filesystem error", creaturesEc.message()
				);
			}
		}
		const auto isUnderCreatureFolder = [&creatureFolders](const fs::path& file) {
			const fs::path normal = file.lexically_normal();
			return std::ranges::any_of(creatureFolders, [&normal](const fs::path& folder) {
				const fs::path relative = normal.lexically_relative(folder);
				return !relative.empty() && *relative.begin() != "..";
			});
		};

		std::error_code						   iterEc;
		fs::recursive_directory_iterator	   it(assetsRoot, iterEc);
		const fs::recursive_directory_iterator end;
		for (; it != end; it.increment(iterEc)) {
			if (iterEc) {
				report.add(Severity::Warning, "", "", "Stopped scanning after a filesystem error", iterEc.message());
				break;
			}

			const fs::directory_entry& entry = *it;
			std::error_code			   entryEc;
			if (!entry.is_regular_file(entryEc) || entry.path().extension() != ".xml") {
				continue;
			}

			if (!systemEncodes(entry.path())) {
				// A creature folder's own were reported above, by the config loading's finder.
				if (!isUnderCreatureFolder(entry.path())) {
					reportUnencodable(entry.path());
				}
				continue;
			}

			const std::string stem = entry.path().stem().string();
			const std::string parentFolder = entry.path().parent_path().filename().string();
			if (stem != parentFolder) {
				// A creature folder's other files were checked above, by the config loading's own finder.
				if (isReferencedMotionFile(entry.path(), files) || isUnderCreatureFolder(entry.path())) {
					continue;
				}
				report.add(Severity::Warning, "", "", "XML filename does not match its folder; the loader skips it", entry.path().string());
				continue;
			}

			const fs::path	  assetFolder = entry.path().parent_path();
			const std::string fileCtx = entry.path().string();

			pugi::xml_document	   doc;
			pugi::xml_parse_result parsed = doc.load_file(entry.path().string().c_str());
			if (!parsed) {
				report.add(Severity::Error, "", "", std::string("XML parse error: ") + parsed.description(), fileCtx);
				continue;
			}
			pugi::xml_node root = doc.child("AssetDefinitions");
			if (!root) {
				report.add(Severity::Error, "", "", "Missing <AssetDefinitions> root element", fileCtx);
				continue;
			}

			// SVGs referenced by this folder's defs, to find orphans afterward. A garment's are named for their slots, and
			// its loader reports the rest.
			std::set<std::string> referencedSvgs;
			bool				  garmentFolder = false;

			for (pugi::xml_node assetDef : root.children("AssetDef")) {
				const std::string defName = assetDef.child("defName").text().as_string();
				if (defName.empty()) {
					report.add(Severity::Error, "", "defName", "AssetDef is missing a defName", fileCtx);
					continue;
				}

				// Duplicate defName: the loader silently overwrites (last wins).
				auto existing = library.defNameToFile.find(defName);
				if (existing != library.defNameToFile.end()) {
					report.add(Severity::Error, defName, "defName", "Duplicate defName (loader silently overwrites)", existing->second + " and " + fileCtx);
				} else {
					library.defNameToFile.emplace(defName, fileCtx);
				}

				// Unknown assetType silently becomes Procedural.
				const std::string assetType = assetDef.child("assetType").text().as_string();
				garmentFolder = garmentFolder || assetDef.child("garment");
				if (!assetType.empty() && !isKnownAssetType(assetType)) {
					report.add(Severity::Warning, defName, "assetType", "Unknown assetType; the loader treats it as Procedural", assetType);
				}

				// Unknown role silently becomes WorldObject. (Distinct from <category>,
				// which is the inventory ItemCategory.)
				const std::string role = assetDef.child("role").text().as_string();
				if (!role.empty() && !isKnownRole(role)) {
					report.add(Severity::Warning, defName, "role", "Unknown role; the loader treats it as WorldObject", role);
				}

				if (const pugi::xml_node item = assetDef.child("item")) {
					const uint32_t stackSize = item.child("stackSize").text().as_uint(1);
					const bool	   isTool = std::string(assetDef.child("category").text().as_string()) == "Tool" ||
										*assetDef.child("toolType").text().as_string() != '\0';
					if (stackSize != 1 && isTool) {
						report.add(
							Severity::Error, defName, "stackSize", "A tool stacks to 1, so that each has its own owner",
							fileCtx + ": " + std::to_string(stackSize)
						);
					}
					// A crate is the furniture's own entity, so a unique item of the same furniture would be a second one.
					if (stackSize == 1 && std::string(assetDef.child("category").text().as_string()) == "Furniture") {
						report.add(
							Severity::Error, defName, "stackSize", "Furniture is never an item that stacks to 1; leave out its <item>", fileCtx
						);
					}
				}

				if (isGroundRole(role)) {
					validateGroundDef(assetDef, defName, assetFolder, fileCtx, library.groundSurfaceToDef, library.groundLayerSizes, files, report);
				} else {
					for (const char* field : {"surface", "period", "pixelsPerMeter", "rotate", "macro", "seedGroup", "transition", "speedModifier"}) {
						if (assetDef.child(field)) {
							report.add(Severity::Warning, defName, field, std::string("<") + field + "> is only read for role ground; it has no effect", fileCtx);
						}
					}
				}

				// Each svgPath must resolve to a real file. Only a ground def's are a list (its variants).
				int svgCount = 0;
				for (const pugi::xml_node svgNode : assetDef.children("svgPath")) {
					const std::string svgPath = svgNode.text().as_string();
					if (++svgCount == 2 && !isGroundRole(role)) {
						report.add(
							Severity::Warning,
							defName,
							"svgPath",
							"Only a ground def reads more than one <svgPath>; the loader draws the first",
							svgPath
						);
					}
					if (svgPath.empty()) {
						report.add(Severity::Error, defName, "svgPath", "An empty <svgPath> names no file", assetFolder.string());
						continue;
					}
					const NamedFiles::Resolved named = files.resolve({.written = svgPath, .folder = assetFolder, .shared = {}});
					if (!named.problem.empty()) {
						continue;
					}
					referencedSvgs.insert(named.path.lexically_normal().string());
					if (!pathExists(named.path)) {
						report.add(Severity::Error, defName, "svgPath", "Referenced SVG does not exist", named.path.string());
					}
				}

				for (const char* section : {"parts", "useAreas", "clearance"}) {
					collectPartsDrawings(assetDef.child(section), assetFolder, files, referencedSvgs);
				}

				// Generator script must resolve to a real file.
				const std::string scriptPath = assetDef.child("generator").child("scriptPath").text().as_string();
				if (!scriptPath.empty()) {
					const NamedFiles::Resolved named = files.resolve({.written = scriptPath, .folder = assetFolder, .shared = sharedScriptsPath});
					if (named.problem.empty() && !pathExists(named.path)) {
						report.add(Severity::Error, defName, "scriptPath", "Generator script does not exist", named.path.string());
					}
				}

				// Documented-but-ignored fields (the parser never reads these).
				if (assetDef.child("variation")) {
					report.add(Severity::Warning, defName, "variation", "<variation> is documented but unimplemented; it has no effect", fileCtx);
				}
				if (assetDef.attribute("ParentDef") || assetDef.child("ParentDef")) {
					report.add(Severity::Warning, defName, "ParentDef", "Definition inheritance is documented but unimplemented; it has no effect", fileCtx);
				}
				if (assetDef.child("components") || assetDef.child("variant")) {
					report.add(Severity::Warning, defName, "components", "Component/variant SVG references are documented but unimplemented; they have no effect", fileCtx);
				}

				// variantCount nested in <rendering> is ignored (parser reads only a
				// top-level <variantCount>).
				if (assetDef.child("rendering").child("variantCount")) {
					report.add(Severity::Warning, defName, "variantCount", "variantCount inside <rendering> is ignored; move it to a top-level <variantCount>", fileCtx);
				}

				if (const pugi::xml_node poleNode = assetDef.child("placement").child("pole")) {
					if (const std::string pole = poleNode.text().as_string(); pole != "north" && pole != "south") {
						report.add(Severity::Error, defName, "pole", "<pole> is north or south", pole);
					}
				}

				std::vector<TreeDefIssue> treeIssues;
				readAgeClasses(assetDef, treeIssues);
				readPlacementScale(assetDef, treeIssues);
				readSamplePitch(assetDef, treeIssues);
				readCrownSpacing(assetDef, treeIssues);
				readDetailLevels(assetDef, treeIssues);
				for (TreeDefIssue& issue : treeIssues) {
					report.add(Severity::Error, defName, issue.field, std::move(issue.message), std::move(issue.value));
				}
			}

			// Orphan SVGs: .svg files in the folder that no definition references.
			std::error_code				 dirEc;
			fs::directory_iterator		 dit(assetFolder, dirEc);
			const fs::directory_iterator dend;
			for (; dit != dend; dit.increment(dirEc)) {
				if (dirEc) {
					break;
				}
				const fs::directory_entry& f = *dit;
				std::error_code			   fEc;
				if (garmentFolder || !f.is_regular_file(fEc) || f.path().extension() != ".svg") {
					continue;
				}
				if (!systemEncodes(f.path())) {
					reportUnencodable(f.path());
					continue;
				}
				const std::string canon = f.path().lexically_normal().string();
				if (referencedSvgs.find(canon) == referencedSvgs.end()) {
					report.add(Severity::Warning, "", "", "SVG file is not referenced by any definition (orphan)", f.path().string());
				}
			}
		}

	}

	ValidationReport AssetValidator::validate(const std::vector<fs::path>& assetsRoots, const fs::path& sharedScriptsPath) {
		ValidationReport report;
		Library			 library;
		for (const fs::path& assetsRoot : assetsRoots) {
			validateFolder(assetsRoot, sharedScriptsPath, library, report);
		}

		// Every land surface needs a ground def: the tile shader has nothing else to paint it with.
		// Only checked once there is any ground content, so a library (or a test tree) with no
		// ground tiles at all stays quiet.
		if (!library.groundSurfaceToDef.empty()) {
			for (uint8_t i = 0; i < static_cast<uint8_t>(world::Surface::Count); ++i) {
				const auto surface = static_cast<world::Surface>(i);
				const std::string name = world::surfaceToString(surface);
				if (surface != world::Surface::Water && !library.groundSurfaceToDef.contains(name)) {
					report.add(Severity::Error, "", "surface", "No ground def paints this land surface", name);
				}
			}
		}

		// The bank keeps one texture array per layer size, and the tile shader samples at most kMaxGroundArrays.
		if (library.groundLayerSizes.size() > static_cast<size_t>(kMaxGroundArrays)) {
			std::string sizes;
			for (auto& [texels, defs] : library.groundLayerSizes) {
				std::ranges::sort(defs); // the walk's order is each system's own
				std::string listed;
				for (const std::string& def : defs) {
					listed += (listed.empty() ? "" : ", ") + def;
				}
				sizes += (sizes.empty() ? "" : "; ") + std::to_string(texels) + " px: " + listed;
			}
			report.add(
				Severity::Error,
				"",
				"pixelsPerMeter",
				"The ground defs bake " + std::to_string(library.groundLayerSizes.size()) + " layer sizes; the tile shader holds " +
					std::to_string(kMaxGroundArrays) + ", one texture array each",
				sizes
			);
		}

		return report;
	}

} // namespace assets
