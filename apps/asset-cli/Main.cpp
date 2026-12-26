// asset-cli: headless command-line surface for the asset library.
//
// Commands: list, search, inspect (with triangle and vertex counts for the
// def's template and each variant), validate, render. Everything is
// machine-readable with --json. No window and no debug server, so many
// invocations can run in parallel (agent loops, CI matrices).

#include "assets/AssetBootstrap.h"
#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"
#include "assets/AssetRenderer.h"
#include "assets/AssetValidator.h"
#include "assets/GroundLayer.h"
#include "assets/IAssetGenerator.h"
#include "assets/SourceAssets.h"
#include "assets/ViewConfig.h"

#include "BaseShader.h"
#include <cedar/backend/gl/GLBackend.h>
#include <cedar/graphics/Color.h>
#include <cedar/PngEncoder.h>
#include <cedar/primitives/Primitives.h>
#include <cedar/utils/Log.h>
#include <cedar/utils/ResourcePath.h>
#include <cedar/vector/Types.h>
#include "world/rendering/GlVersion.h"
#include "world/rendering/GroundTileBaker.h"

#include <threading/TaskPool.h>

#include <GL/glew.h>
#include <GLFW/glfw3.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

using assets::AssetDefinition;
using assets::AssetRegistry;
using assets::AssetType;
using assets::Severity;
using assets::ValidationReport;
using json = nlohmann::json;

namespace {

	enum ExitCode { kOk = 0, kUsage = 1, kNotFound = 2, kFailure = 3 };

	const char* kUsageText =
		"Usage: asset-cli <command> [options]\n"
		"\n"
		"Commands:\n"
		"  list [--type simple|procedural] [--group <name>] [--json]\n"
		"  search <query> [--json]\n"
		"  inspect <defName> [--level <px/m>] [--param name=value ...] [--json]\n"
		"  validate [folder ...] [--json] [--render-smoke]\n"
		"  render <defName> --out <file.png> [--size WxH] [--bg r,g,b,a] [--seed N] [--samples N] [--param name=value ...]\n"
		"  render <defName> --out <file.png> (--grid | --age a,b,... [--seed s,t,...] [--pairs N]) [--level <px/m>] [--silhouette]\n"
		"         [--ppm N] [--bg r,g,b,a] [--param name=value ...]\n"
		"\n"
		"render with --seed alone fits one generator run to --size. --grid draws every template the game\n"
		"draws (age classes as rows, variants as columns); --age runs the generator at each age from 0 to 1\n"
		"(columns) for each seed (rows, default 0), or with --pairs N the i-th age with the i-th seed, N to a\n"
		"row. Both draw at one scale, --ppm pixels a metre (default\n"
		"48). --silhouette fills what the selection silhouette keeps in one flat grey, on white unless --bg\n"
		"is given.\n"
		"\n"
		"--level <px/m> picks one of a def's <detailLevels> by its density: a sheet draws its meshes cut for\n"
		"that level, inspect counts only that level (it counts every level without it). Left out, a sheet\n"
		"draws the reference level, the default view's (24). A single --seed render is the reference level.\n"
		"\n"
		"--param name=value (repeatable) sets one of the def's generator params for this run of inspect or\n"
		"render, as if its XML said so.\n"
		"\n"
		"Assets are read from the source tree the executable is in, else the one the working directory is in,\n"
		"not the copy staged beside the executable.\n"
		"\n"
		"validate with no folder checks the game's own definitions, assets/world. Any other folder, a mod's say,\n"
		"is read on top of them, so its defs may refer to the game's, and only the problems it brings are\n"
		"reported. A defName the game has already is one of them. A folder inside assets/world gets the problems\n"
		"of its own defs and files. One elsewhere in assets/, such as sandbox, is a library of its own and is\n"
		"read without the game's. In another copy of the game's assets, a folder is checked the same way with\n"
		"that copy. Each folder given is checked apart from the others. The figure a garment fits\n"
		"and the garments a figure's outfits name are checked, but not every reference is, what a harvest or a\n"
		"hunt yields among them, so a pass doesn't mean every reference resolves.\n"
		"\n"
		"Results go to stdout, log lines and errors to stderr.\n";

	// --- output ---

	// What std::cout writes through once standard output has been given to the logs.
	class FileBuffer : public std::streambuf {
	  public:
		explicit FileBuffer(std::FILE* target)
			: file(target) {}

	  protected:
		int_type overflow(int_type character) override {
			if (traits_type::eq_int_type(character, traits_type::eof())) {
				return traits_type::not_eof(character);
			}
			return std::fputc(character, file);
		}
		std::streamsize xsputn(const char* text, std::streamsize count) override {
			return static_cast<std::streamsize>(std::fwrite(text, 1, static_cast<std::size_t>(count), file));
		}
		int sync() override { return std::fflush(file); }

	  private:
		std::FILE* file;
	};

	// While it lives, whatever prints to stdout goes to stderr and std::cout alone reaches the real one: cedar's logger
	// prints there, which would put a broken def's errors in front of the JSON.
	class ResultsOnStdout {
	  public:
		ResultsOnStdout() {
#ifdef _WIN32
			const int copy = _dup(_fileno(stdout));
			results = copy < 0 ? nullptr : _fdopen(copy, "w");
			if (results != nullptr) {
				_dup2(_fileno(stderr), _fileno(stdout));
			}
#else
			const int copy = dup(fileno(stdout));
			results = copy < 0 ? nullptr : fdopen(copy, "w");
			if (results != nullptr) {
				dup2(fileno(stderr), fileno(stdout));
			}
#endif
			if (results != nullptr) {
				buffer = std::make_unique<FileBuffer>(results);
				original = std::cout.rdbuf(buffer.get());
			}
		}
		~ResultsOnStdout() {
			if (results != nullptr) {
				std::cout.rdbuf(original);
				std::fclose(results);
			}
		}
		ResultsOnStdout(const ResultsOnStdout&) = delete;
		ResultsOnStdout& operator=(const ResultsOnStdout&) = delete;

	  private:
		std::FILE*					results = nullptr;
		std::unique_ptr<FileBuffer> buffer;
		std::streambuf*				original = nullptr;
	};

	// Text in a def that isn't UTF-8 prints with U+FFFD in place of the bad bytes, where dump() alone would throw.
	void printJson(const json& value) {
		std::cout << value.dump(2, ' ', false, json::error_handler_t::replace) << "\n";
	}

	// --- argument helpers ---

	bool hasFlag(const std::vector<std::string>& args, const std::string& flag) {
		return std::find(args.begin(), args.end(), flag) != args.end();
	}

	std::optional<std::string> flagValue(const std::vector<std::string>& args, const std::string& flag) {
		for (size_t i = 0; i + 1 < args.size(); ++i) {
			if (args[i] == flag) {
				return args[i + 1];
			}
		}
		return std::nullopt;
	}

	// Flags that consume the following argument as their value.
	bool flagTakesValue(const std::string& flag) {
		static const char* kValueFlags[] = {"--type", "--group", "--out", "--size", "--bg", "--seed", "--samples", "--age", "--ppm", "--pairs", "--param", "--level"};
		for (const char* vf : kValueFlags) {
			if (flag == vf) {
				return true;
			}
		}
		return false;
	}

	// Every positional argument, skipping flags and the values of value-taking
	// flags. Boolean flags (--json, --render-smoke) consume no value.
	std::vector<std::string> positionals(const std::vector<std::string>& args) {
		std::vector<std::string> found;
		for (size_t i = 0; i < args.size(); ++i) {
			if (args[i].rfind("--", 0) == 0) {
				if (flagTakesValue(args[i])) {
					++i; // also skip this flag's value
				}
				continue;
			}
			found.push_back(args[i]);
		}
		return found;
	}

	std::optional<std::string> positional(const std::vector<std::string>& args) {
		const std::vector<std::string> found = positionals(args);
		return found.empty() ? std::nullopt : std::optional<std::string>(found.front());
	}

	std::string toLower(std::string s) {
		std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return s;
	}

	const char* typeName(AssetType t) {
		return t == AssetType::Simple ? "simple" : t == AssetType::Parts ? "parts" : "procedural";
	}

	const char* severityName(Severity s) {
		return s == Severity::Error ? "error" : "warning";
	}

	// --- library loading (no GL) ---

	// The assets/ folder everything is read from: the source tree's, so an edit is seen without a rebuild. Outside a
	// source tree it is the copy beside the executable, and stderr says so. Empty (reported) when there is neither.
	std::filesystem::path assetsRoot() {
		if (std::filesystem::path source = assets::findSourceAssetsRoot(); !source.empty()) {
			return source;
		}
		std::filesystem::path shipped = cedar::findResourceString("assets");
		if (shipped.empty()) {
			std::cerr << "error: could not locate assets/ (run from a source tree, or next to the staged exe)\n";
		} else {
			std::cerr << "warning: no source tree here, reading the assets beside the executable: " << shipped.generic_string() << "\n";
		}
		return shipped;
	}

	// The game's own load, so the view config parts defs are read with loads too and its problems are reported, with the
	// authoring checks a game load leaves out. `definitions` is the folder of defs, `added` one read on top of it unless
	// empty, and `root` supplies the rest.
	void loadFolder(const std::filesystem::path& root, const std::filesystem::path& definitions, const std::filesystem::path& added = {}) {
		assets::loadAssetSystem(
			{.definitions = definitions.string(),
			 .addedDefinitions = added.empty() ? std::vector<std::string>{} : std::vector<std::string>{added.string()},
			 .sharedScripts = (root / "shared" / "scripts").string(),
			 .recipes = {},
			 .config = (root / "config").string()},
			false,
			assets::AssetChecks::Authoring
		);
	}

	bool loadLibrary() {
		const std::filesystem::path root = assetsRoot();
		if (root.empty()) {
			return false;
		}
		loadFolder(root, root / "world");
		return true;
	}

	using ParamSets = std::vector<std::pair<std::string, std::string>>;

	// One number of type T filling the whole of `text` but for surrounding spaces; nullopt for anything
	// else: trailing text, a sign an unsigned type has no room for, out of range, or not finite.
	template <typename T> std::optional<T> parseWhole(std::string_view text) {
		while (!text.empty() && text.front() == ' ') {
			text.remove_prefix(1);
		}
		while (!text.empty() && text.back() == ' ') {
			text.remove_suffix(1);
		}
		T value{};
		const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
		if (text.empty() || error != std::errc{} || end != text.data() + text.size()) {
			return std::nullopt;
		}
		if constexpr (std::is_floating_point_v<T>) {
			if (!std::isfinite(value)) {
				return std::nullopt;
			}
		}
		return value;
	}

	// A comma-separated list of parseWhole<T> values; nullopt when any item isn't one.
	template <typename T> std::optional<std::vector<T>> parseList(const std::string& list) {
		std::vector<T> out;
		size_t		   start = 0;
		while (start <= list.size()) {
			const size_t		   comma = std::min(list.find(',', start), list.size());
			const std::optional<T> value = parseWhole<T>(std::string_view(list).substr(start, comma - start));
			if (!value) {
				return std::nullopt;
			}
			out.push_back(*value);
			start = comma + 1;
		}
		return out;
	}

	// Every --param name=value, in order; nullopt (reported) when one has no value, no name, or no '='.
	std::optional<ParamSets> paramSets(const std::vector<std::string>& args) {
		ParamSets sets;
		for (size_t i = 0; i < args.size(); ++i) {
			if (args[i] != "--param") {
				continue;
			}
			if (i + 1 == args.size()) {
				std::cerr << "error: --param needs name=value after it\n";
				return std::nullopt;
			}
			const std::string& pair = args[++i];
			const size_t	   eq = pair.find('=');
			if (eq == std::string::npos || eq == 0) {
				std::cerr << "error: --param takes name=value, got '" << pair << "'\n";
				return std::nullopt;
			}
			sets.emplace_back(pair.substr(0, eq), pair.substr(eq + 1));
		}
		return sets;
	}

	void applyParams(const std::string& defName, const ParamSets& sets) {
		if (!sets.empty()) {
			AssetRegistry::Get().overrideGeneratorParams(defName, sets);
		}
	}

	// The level --level names by its density: nullopt when the flag is left out; an error (reported)
	// when it isn't one of the def's <detailLevels>.
	struct LevelArg {
		std::optional<uint8_t> level;
		bool				   valid = true;
	};
	LevelArg levelArg(const std::vector<std::string>& args, const AssetDefinition& def) {
		const auto arg = flagValue(args, "--level");
		if (!arg) {
			return {};
		}
		const float density = parseWhole<float>(*arg).value_or(0.0F);
		const auto	found = std::find(def.detailLevels.begin(), def.detailLevels.end(), density);
		if (found == def.detailLevels.end()) {
			std::cerr << "error: " << def.defName << " has no detail level " << *arg << "; its <detailLevels> are";
			for (const float level : def.detailLevels) {
				std::cerr << " " << level;
			}
			std::cerr << (def.detailLevels.empty() ? " none" : "") << "\n";
			return {.valid = false};
		}
		return {.level = static_cast<uint8_t>(found - def.detailLevels.begin())};
	}

	std::vector<std::string> sortedDefNames() {
		auto names = AssetRegistry::Get().getDefinitionNames();
		std::sort(names.begin(), names.end());
		return names;
	}

	// --- GL context for `render` (hidden window, no debug server) ---

	GLFWwindow* g_window = nullptr;

	bool initGl() {
		if (glfwInit() != GLFW_TRUE) {
			return false;
		}
		glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
		glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, worldview::kGlMajor);
		glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, worldview::kGlMinor);
		glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
		glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
		g_window = glfwCreateWindow(16, 16, "asset-cli", nullptr, nullptr);
		if (g_window == nullptr) {
			glfwTerminate();
			return false;
		}
		glfwMakeContextCurrent(g_window);
		// The renderer's GL backend initializes GLEW on this context
		std::unique_ptr<cedar::backend::gl::GLBackend> backend = cedar::backend::gl::GLBackend::create();
		if (backend == nullptr) {
			glfwDestroyWindow(g_window);
			glfwTerminate();
			g_window = nullptr;
			return false;
		}
		cedar::Primitives::init(std::move(backend), base_shader::source());
		return true;
	}

	void shutdownGl() {
		if (g_window != nullptr) {
			cedar::Primitives::shutdown();
			glfwDestroyWindow(g_window);
			glfwTerminate();
			g_window = nullptr;
		}
	}

	bool parseSize(const std::string& s, int& w, int& h) {
		return std::sscanf(s.c_str(), "%dx%d", &w, &h) == 2 && w > 0 && h > 0;
	}

	cedar::Color parseColor(const std::optional<std::string>& s) {
		float r = 0.0F;
		float g = 0.0F;
		float b = 0.0F;
		float a = 0.0F; // default: transparent
		if (s) {
			std::sscanf(s->c_str(), "%f,%f,%f,%f", &r, &g, &b, &a);
		}
		return {r, g, b, a};
	}

	std::string insertSuffix(const std::string& path, int index) {
		const size_t dot = path.find_last_of('.');
		const std::string suffix = "_" + std::to_string(index);
		if (dot == std::string::npos) {
			return path + suffix;
		}
		return path.substr(0, dot) + suffix + path.substr(dot);
	}

	// --- mesh counts for inspect ---

	// Ground tiles and groundcover build their variants by seed in their own renderers; every
	// other def draws through the registry's templates.
	bool drawsTemplates(const AssetDefinition& def) {
		return def.role != assets::AssetRole::Ground && def.role != assets::AssetRole::Groundcover;
	}

	json meshCounts(const cedar::TessellatedMesh* mesh) {
		json counts{{"triangles", nullptr}, {"vertices", nullptr}};
		if (mesh != nullptr) {
			counts["triangles"] = mesh->getTriangleCount();
			counts["vertices"] = mesh->getVertexCount();
		}
		return counts;
	}

	// The template the game draws for one (age class, variant) of the def, by the same key
	// placement resolves (AssetRegistry::templateId). A simple asset is one drawing, so it
	// lists one row. Its counts are the reference level's; a def with <detailLevels> also counts
	// each level (`onlyLevel` alone when given) under "levels".
	json templateCounts(const AssetDefinition& def, assets::TreeTraits traits, std::optional<uint8_t> onlyLevel) {
		AssetRegistry& registry = AssetRegistry::Get();
		const uint32_t id = registry.templateId(def.defName, traits);
		json		   row{
			  {"ageClass", def.ageClasses.empty() ? json(nullptr) : json(def.ageClasses[traits.ageClass].name)},
			  {"variant", traits.variant},
			  {"seed", AssetRegistry::generationSeed(def, traits)},
		  };
		row.update(meshCounts(registry.getTemplate(id)));
		if (!def.detailLevels.empty()) {
			json levels = json::array();
			for (size_t level = 0; level < def.detailLevels.size(); ++level) {
				if (onlyLevel.has_value() && *onlyLevel != level) {
					continue;
				}
				const AssetRegistry::BuiltTemplate built = registry.buildTemplateLevel(id, static_cast<uint8_t>(level));
				json							   counts = meshCounts(built.mesh.has_value() ? &*built.mesh : nullptr);
				counts["pxPerMeter"] = def.detailLevels[level];
				levels.push_back(counts);
			}
			row["levels"] = levels;
		}
		return row;
	}

	json templateTable(const AssetDefinition& def, std::optional<uint8_t> onlyLevel) {
		json rows = json::array();
		if (def.assetType == AssetType::Simple) {
			rows.push_back(templateCounts(def, {}, onlyLevel));
		} else if (def.ageClasses.empty()) {
			for (uint32_t v = 0; v < std::max<uint32_t>(def.variantCount, 1U); ++v) {
				rows.push_back(templateCounts(def, {.ageClass = 0, .variant = static_cast<uint16_t>(v)}, onlyLevel));
			}
		} else {
			for (size_t a = 0; a < def.ageClasses.size(); ++a) {
				for (uint16_t v = 0; v < def.ageClasses[a].variants; ++v) {
					rows.push_back(templateCounts(def, {.ageClass = static_cast<uint8_t>(a), .variant = v}, onlyLevel));
				}
			}
		}
		return rows;
	}

	// One of a ground or groundcover def's variants at the seed its renderer builds it with:
	// the ground tile baker's variantSeed for a ground def, the variant index for groundcover.
	json variantCounts(const AssetDefinition& def, uint32_t variant) {
		const uint32_t seed = def.role == assets::AssetRole::Ground ? worldview::GroundTileBaker::variantSeed(def, variant) : variant;
		std::vector<cedar::TessellatedMesh> meshes;
		json								   row{{"seed", seed}, {"triangles", nullptr}, {"vertices", nullptr}};
		if (AssetRegistry::Get().buildMeshes(def.defName, seed, meshes)) {
			size_t triangles = 0;
			size_t vertices = 0;
			for (const auto& m : meshes) {
				triangles += m.getTriangleCount();
				vertices += m.getVertexCount();
			}
			row["triangles"] = triangles;
			row["vertices"] = vertices;
		}
		return row;
	}

	std::string countsText(const json& counts) {
		if (counts["triangles"].is_null()) {
			return "no geometry";
		}
		return std::to_string(counts["triangles"].get<size_t>()) + " triangles, " + std::to_string(counts["vertices"].get<size_t>()) +
			   " vertices";
	}

	// --- commands ---

	int cmdList(const std::vector<std::string>& args) {
		if (!loadLibrary()) {
			return kFailure;
		}
		const auto typeFilter = flagValue(args, "--type");
		const auto groupFilter = flagValue(args, "--group");
		const bool asJson = hasFlag(args, "--json");

		std::vector<std::string> groupMembers;
		if (groupFilter) {
			groupMembers = AssetRegistry::Get().getGroupMembers(*groupFilter);
		}

		json arr = json::array();
		for (const auto& name : sortedDefNames()) {
			const AssetDefinition* d = AssetRegistry::Get().getDefinition(name);
			if (d == nullptr) {
				continue;
			}
			if (typeFilter) {
				const bool simple = d->assetType == AssetType::Simple;
				if ((*typeFilter == "simple") != simple) {
					continue;
				}
			}
			if (groupFilter && std::find(groupMembers.begin(), groupMembers.end(), name) == groupMembers.end()) {
				continue;
			}
			if (asJson) {
				arr.push_back({{"defName", name}, {"label", d->label}, {"type", typeName(d->assetType)}});
			} else {
				std::cout << name << "\t" << typeName(d->assetType) << "\t" << d->label << "\n";
			}
		}
		if (asJson) {
			printJson(arr);
		}
		return kOk;
	}

	int cmdSearch(const std::vector<std::string>& args) {
		const auto query = positional(args);
		if (!query) {
			std::cerr << "error: search needs a query\n";
			return kUsage;
		}
		if (!loadLibrary()) {
			return kFailure;
		}
		const bool asJson = hasFlag(args, "--json");
		const std::string needle = toLower(*query);

		json arr = json::array();
		for (const auto& name : sortedDefNames()) {
			const AssetDefinition* d = AssetRegistry::Get().getDefinition(name);
			if (d == nullptr) {
				continue;
			}
			if (toLower(name).find(needle) == std::string::npos && toLower(d->label).find(needle) == std::string::npos) {
				continue;
			}
			if (asJson) {
				arr.push_back({{"defName", name}, {"label", d->label}, {"type", typeName(d->assetType)}});
			} else {
				std::cout << name << "\t" << typeName(d->assetType) << "\t" << d->label << "\n";
			}
		}
		if (asJson) {
			printJson(arr);
		}
		return kOk;
	}

	int cmdInspect(const std::vector<std::string>& args) {
		const auto defName = positional(args);
		if (!defName) {
			std::cerr << "error: inspect needs a defName\n";
			return kUsage;
		}
		const auto sets = paramSets(args);
		if (!sets) {
			return kUsage;
		}
		if (!loadLibrary()) {
			return kFailure;
		}
		const AssetDefinition* d = AssetRegistry::Get().getDefinition(*defName);
		if (d == nullptr) {
			std::cerr << "error: no such defName: " << *defName << "\n";
			return kNotFound;
		}
		const bool asJson = hasFlag(args, "--json");
		const LevelArg level = levelArg(args, *d);
		if (!level.valid) {
			return kUsage;
		}

		json warnings = json::array();
		for (const auto& issue : AssetRegistry::Get().getValidationReport().issues) {
			if (issue.defName == *defName) {
				warnings.push_back({{"severity", severityName(issue.severity)}, {"field", issue.field}, {"message", issue.message}});
			}
		}
		applyParams(*defName, *sets);

		std::vector<std::string> resolvedSvgs;
		for (const std::string& svgPath : d->svgPaths) {
			resolvedSvgs.push_back(d->resolvePath(svgPath).string());
		}

		json out;
		out["defName"] = d->defName;
		out["label"] = d->label;
		out["type"] = typeName(d->assetType);
		out["worldHeight"] = d->worldHeight;
		out["svgPaths"] = d->svgPaths;
		out["resolvedSvgPaths"] = resolvedSvgs;
		out["scriptPath"] = d->scriptPath;
		out["generatorName"] = d->generatorName;
		out["groups"] = d->placement.groups;
		if (drawsTemplates(*d)) {
			out["templates"] = templateTable(*d, level.level);
		} else {
			json variants = json::array();
			for (uint32_t v = 0; v < std::max<uint32_t>(d->variantCount, 1U); ++v) {
				json row = variantCounts(*d, v);
				row["variant"] = v;
				variants.push_back(row);
			}
			out["variants"] = variants;
		}
		out["issues"] = warnings;

		if (asJson) {
			printJson(out);
		} else {
			std::cout << "defName:       " << d->defName << "\n";
			std::cout << "label:         " << d->label << "\n";
			std::cout << "type:          " << typeName(d->assetType) << "\n";
			std::cout << "worldHeight:   " << d->worldHeight << "\n";
			for (size_t i = 0; i < d->svgPaths.size(); ++i) {
				std::cout << "svgPath:       " << d->svgPaths[i] << "  ->  " << resolvedSvgs[i] << "\n";
			}
			if (!d->scriptPath.empty()) {
				std::cout << "scriptPath:    " << d->scriptPath << "\n";
			}
			if (!d->generatorName.empty()) {
				std::cout << "generatorName: " << d->generatorName << "\n";
			}
			if (!d->placement.groups.empty()) {
				std::cout << "groups:        ";
				for (const auto& g : d->placement.groups) {
					std::cout << g << " ";
				}
				std::cout << "\n";
			}
			if (out.contains("templates")) {
				std::cout << "templates:\n";
				for (const auto& row : out["templates"]) {
					std::cout << "  ";
					if (!row["ageClass"].is_null()) {
						std::cout << row["ageClass"].get<std::string>() << " ";
					}
					std::cout << "variant " << row["variant"].get<uint32_t>() << " (seed " << row["seed"].get<uint32_t>()
							  << "): " << countsText(row) << "\n";
					if (row.contains("levels")) {
						for (const auto& counts : row["levels"]) {
							std::cout << "    " << counts["pxPerMeter"].get<float>() << " px/m: " << countsText(counts) << "\n";
						}
					}
				}
			}
			if (out.contains("variants")) {
				for (const auto& row : out["variants"]) {
					std::cout << "  variant " << row["variant"].get<uint32_t>() << " (seed " << row["seed"].get<uint32_t>()
							  << "): " << countsText(row) << "\n";
				}
			}
			for (const auto& w : warnings) {
				std::cout << "[" << w["severity"].get<std::string>() << "] " << w["field"].get<std::string>() << ": "
						  << w["message"].get<std::string>() << "\n";
			}
		}
		return kOk;
	}

	// Runs the script of each ground def among `names` at the seeds the game's ground bake gives its variants: the first, or
	// every one. The load runs none: the bake does, after it, and stops the game at one that fails.
	void checkGroundScripts(ValidationReport& report, const std::vector<std::string>& names, bool everyVariant) {
		struct Run {
			std::string defName;
			uint32_t	variant = 0;
			std::string error;
		};
		AssetRegistry&	 registry = AssetRegistry::Get();
		std::vector<Run> runs;
		for (const std::string& name : names) {
			const AssetDefinition* def = registry.getDefinition(name);
			// The load has reported a script that isn't there, and a variant count the bake refuses.
			if (def->role != assets::AssetRole::Ground || def->assetType != AssetType::Procedural || registry.scriptMissing(*def) ||
				!assets::groundVariantCountSupported(def->variantCount)) {
				continue;
			}
			for (uint32_t variant = 0; variant < (everyVariant ? def->variantCount : 1U); ++variant) {
				runs.push_back({.defName = name, .variant = variant, .error = {}});
			}
		}
		foundation::TaskPool pool;
		pool.parallelFor(0, runs.size(), 1, [&](size_t first, size_t last) {
			for (size_t i = first; i < last; ++i) {
				const AssetDefinition& def = *registry.getDefinition(runs[i].defName);
				assets::GeneratedAsset drawn;
				registry.generateAsset(def.defName, worldview::GroundTileBaker::variantSeed(def, runs[i].variant), drawn, {}, &runs[i].error);
			}
		});
		std::string failed; // each def's first failure is enough
		for (const Run& run : runs) {
			if (!run.error.empty() && run.defName != failed) {
				report.add(Severity::Error, run.defName, "generator", "variant " + std::to_string(run.variant) + ": " + run.error, "");
				failed = run.defName;
			}
		}
	}

	// Whether a folder is, or holds, a path. Both are canonical, or made from one that is.
	bool holds(const std::filesystem::path& folder, const std::filesystem::path& path) {
		const std::filesystem::path relative = path.lexically_relative(folder);
		return !relative.empty() && *relative.begin() != "..";
	}

	// Checks folders one at a time, each with what it is read with (see kUsageText).
	class FolderChecker {
	  public:
		struct Checked {
			ValidationReport report;
			std::size_t		 definitions = 0; // the folder's own
		};

		explicit FolderChecker(std::filesystem::path assets)
			: ownRoot(std::move(assets)) {}

		Checked check(const std::filesystem::path& folder, bool renderSmoke) {
			root = assetsOf(folder);
			game = std::filesystem::weakly_canonical(root / "world");
			const With				 with = readWith(folder);
			const auto				 isOwn = [&](const AssetDefinition& def) { return with == With::Itself || holds(folder, def.baseFolder); };
			ValidationReport		 own; // what the load doesn't check
			std::string				 stopped;
			const auto				 attempt = [&stopped](const auto& step) {
				try {
					step();
				} catch (const std::exception& error) {
					stopped = error.what();
				}
			};
			attempt([&] { load(with == With::Itself ? folder : game, with == With::GameUnder ? folder : std::filesystem::path{}); });
			std::vector<std::string> names = sortedDefNames();
			std::erase_if(names, [&](const std::string& name) { return !isOwn(*AssetRegistry::Get().getDefinition(name)); });
			if (stopped.empty()) {
				attempt([&] {
					checkGroundScripts(own, names, renderSmoke);
					if (renderSmoke) {
						checkDrawing(own, names, isOwn);
					}
				});
			}

			// A load that stopped leaves what it had found in the registry.
			ValidationReport report = AssetRegistry::Get().getValidationReport();
			if (with == With::GameUnder && stopped.empty()) {
				dropGames(report);
			} else if (with != With::Itself) {
				keepFolders(report, folder, names);
			}
			if (names.empty() && report.errorCount() == 0 && stopped.empty()) {
				report.add(Severity::Error, "", "", "No asset definitions (<Name>/<Name>.xml) in the folder", folder.generic_string());
			}
			report.issues.insert(report.issues.end(), own.issues.begin(), own.issues.end());
			if (!stopped.empty()) {
				report.add(
					Severity::Error, "", "", "The check of this folder stopped partway, so the rest of it wasn't checked: " + stopped,
					folder.generic_string()
				);
			}
			return {.report = std::move(report), .definitions = names.size()};
		}

	  private:
		// What a folder's defs are read with.
		enum class With {
			Itself,	   // nothing else: the game's own definitions, a folder that holds them, or another library of the game's
			Game,	   // it is part of the game's definitions
			GameUnder, // the game's definitions, and it on top
		};

		// The assets/ folder a folder is checked with: the one it is or lies in, whichever copy of the game's that is, else the
		// tool's own. The view config tells one from a mod with a world folder: only the game has it.
		std::filesystem::path assetsOf(const std::filesystem::path& folder) const {
			std::error_code error;
			for (std::filesystem::path each = folder; each != each.parent_path(); each = each.parent_path()) {
				if (std::filesystem::is_directory(each / "world", error) &&
					std::filesystem::is_regular_file(each / "config" / assets::kViewConfigFile, error)) {
					return each;
				}
			}
			return ownRoot;
		}

		With readWith(const std::filesystem::path& folder) const {
			if (holds(folder, game)) {
				return With::Itself;
			}
			if (holds(game, folder)) {
				return With::Game;
			}
			return holds(game.parent_path(), folder) ? With::Itself : With::GameUnder;
		}

		// Unless the registry holds just that already, as it does from one of the game's folders to the next.
		void load(const std::filesystem::path& definitions, const std::filesystem::path& added) {
			if (loaded != std::pair(definitions, added)) {
				loaded = {};
				loadFolder(root, definitions, added);
				loaded = {definitions, added};
			}
		}

		// Leaves the issues of a folder's defs (`names`) and its files.
		static void keepFolders(ValidationReport& report, const std::filesystem::path& folder, const std::vector<std::string>& names) {
			std::erase_if(report.issues, [&](const assets::ValidationIssue& issue) {
				return !std::ranges::binary_search(names, issue.defName) && !namesFileIn(folder, issue.context);
			});
		}

		// Leaves what the game doesn't have by itself, one of its own defs' problems that the folder on top brings included.
		// Each of the game's is taken off once: the folder can have one that reads the same.
		void dropGames(ValidationReport& report) {
			if (report.issues.empty()) {
				return;
			}
			load(game, {});
			for (const assets::ValidationIssue& known : AssetRegistry::Get().getValidationReport().issues) {
				const auto found = std::ranges::find_if(report.issues, [&known](const assets::ValidationIssue& issue) {
					return known.defName == issue.defName && known.field == issue.field && known.message == issue.message &&
						   known.context == issue.context;
				});
				if (found != report.issues.end()) {
					report.issues.erase(found);
				}
			}
		}

		// Whether an issue's context, which can name two files, names the folder or something in it.
		static bool namesFileIn(const std::filesystem::path& folder, std::string context) {
			std::ranges::replace(context, '\\', '/');
			const std::string path = folder.generic_string();
			for (std::size_t at = context.find(path); at != std::string::npos; at = context.find(path, at + 1)) {
				const std::size_t end = at + path.size();
				if (end == context.size() || context[end] == '/') {
					return true;
				}
			}
			return false;
		}

		// The smoke pass: every asset produces geometry (CPU; covers missing SVGs, generator failures, and empty output). No
		// GL required.
		static void checkDrawing(ValidationReport& report, const std::vector<std::string>& names, const AssetRegistry::DefFilter& isOwn) {
			AssetRegistry& registry = AssetRegistry::Get();
			registry.checkGeneratorRuns(report, isOwn);
			const std::vector<assets::ValidationIssue>& ofLoad = registry.getValidationReport().issues;
			for (const std::string& name : names) {
				const auto isFailure = [&name](const assets::ValidationIssue& issue) {
					return issue.defName == name && issue.field == "generator" && issue.severity == Severity::Error;
				};
				std::vector<cedar::TessellatedMesh> meshes;
				if (std::ranges::none_of(report.issues, isFailure) && std::ranges::none_of(ofLoad, isFailure) &&
					!registry.buildMeshes(name, 0, meshes)) {
					report.add(Severity::Error, name, "render", "Asset produced no geometry (render smoke test)", "");
				}
			}
			registry.checkCollisionVariantIndependence(report, isOwn);
			registry.checkDetailLevels(report, isOwn);
		}

		std::filesystem::path									ownRoot; // the tool's own assets/
		std::filesystem::path									root;	 // assets/ of the folder being checked
		std::filesystem::path									game;	 // the game's own definitions there
		std::pair<std::filesystem::path, std::filesystem::path> loaded;
	};

	int cmdValidate(const std::vector<std::string>& args) {
		const bool asJson = hasFlag(args, "--json");
		const bool renderSmoke = hasFlag(args, "--render-smoke");

		const std::filesystem::path root = assetsRoot();
		if (root.empty()) {
			return kFailure;
		}
		std::vector<std::string> given = positionals(args);
		if (given.empty()) {
			given.push_back((root / "world").string());
		}
		// Canonical, since the loader takes a def's file by its parent folder's name, which "." doesn't have.
		std::vector<std::filesystem::path> folders;
		for (const std::string& folder : given) {
			std::error_code error;
			if (!std::filesystem::is_directory(folder, error)) {
				std::cerr << "error: no such folder: " << folder << "\n";
				return kNotFound;
			}
			folders.push_back(std::filesystem::canonical(folder));
		}

		FolderChecker checker(root);
		int			  errors = 0;
		int			  warnings = 0;
		json		  folderList = json::array();
		json		  issues = json::array();
		for (const std::filesystem::path& folder : folders) {
			const auto [report, definitions] = checker.check(folder, renderSmoke);
			errors += report.errorCount();
			warnings += report.warningCount();
			folderList.push_back({{"path", folder.generic_string()}, {"definitions", definitions}});
			if (!asJson) {
				std::cout << "read " << folder.generic_string() << " (" << definitions << (definitions == 1 ? " definition" : " definitions")
						  << ")\n";
			}
			for (const auto& i : report.issues) {
				if (asJson) {
					issues.push_back(
						{{"severity", severityName(i.severity)},
						 {"folder", folder.generic_string()},
						 {"defName", i.defName},
						 {"field", i.field},
						 {"message", i.message},
						 {"context", i.context}}
					);
					continue;
				}
				std::cout << "[" << severityName(i.severity) << "] " << (i.defName.empty() ? "-" : i.defName) << " " << i.field << ": " << i.message;
				if (!i.context.empty()) {
					std::cout << "  (" << i.context << ")";
				}
				std::cout << "\n";
			}
		}

		if (asJson) {
			printJson({{"errors", errors}, {"warnings", warnings}, {"folders", folderList}, {"issues", issues}});
		} else {
			std::cout << errors << " error(s), " << warnings << " warning(s)\n";
		}
		return errors > 0 ? kFailure : kOk;
	}

	// A sheet at one scale: every template the game draws for the def (--grid: age classes as rows,
	// variants as columns), or the generator run at each of --age's ages (columns) for each of --seed's
	// seeds (rows).
	int renderSheet(const std::string& defName, const std::string& out, const std::vector<std::string>& args) {
		const bool grid = hasFlag(args, "--grid");
		const auto ageArg = flagValue(args, "--age");
		if (grid == ageArg.has_value()) {
			std::cerr << "error: a sheet is either --grid or --age <a,b,...>\n";
			return kUsage;
		}
		if (flagValue(args, "--size") || flagValue(args, "--samples")) {
			std::cerr << "error: a sheet is sized by --ppm; --size and --samples are for a --seed render\n";
			return kUsage;
		}
		if (grid && (flagValue(args, "--seed") || flagValue(args, "--pairs"))) {
			std::cerr << "error: --grid draws the game's own templates; --seed and --pairs are for an --age sheet\n";
			return kUsage;
		}
		float				  ppm = 48.0F;
		std::vector<float>	  ages;
		std::vector<uint32_t> seeds{0U};
		size_t				  pairsPerRow = 0;
		if (const auto ppmArg = flagValue(args, "--ppm")) {
			const std::optional<float> value = parseWhole<float>(*ppmArg);
			if (!value || !(*value > 0.0F)) {
				std::cerr << "error: --ppm must be a positive number, got '" << *ppmArg << "'\n";
				return kUsage;
			}
			ppm = *value;
		}
		if (ageArg) {
			const auto values = parseList<float>(*ageArg);
			if (!values || std::any_of(values->begin(), values->end(), [](float a) { return a < 0.0F || a > 1.0F; })) {
				std::cerr << "error: --age takes a list of numbers from 0 to 1, got '" << *ageArg << "'\n";
				return kUsage;
			}
			ages = *values;
		}
		if (const auto seedArg = flagValue(args, "--seed")) {
			const auto values = parseList<uint32_t>(*seedArg);
			if (!values) {
				std::cerr << "error: --seed takes a list of integers from 0 to 4294967295, got '" << *seedArg << "'\n";
				return kUsage;
			}
			seeds = *values;
		}
		if (const auto pairsArg = flagValue(args, "--pairs")) {
			const std::optional<size_t> value = parseWhole<size_t>(*pairsArg);
			if (!value || *value == 0 || ages.size() != seeds.size()) {
				std::cerr << "error: --pairs N takes a positive N and as many --age values as --seed values, N to a row\n";
				return kUsage;
			}
			pairsPerRow = *value;
		}
		const bool				silhouette = hasFlag(args, "--silhouette");
		const auto				bgArg = flagValue(args, "--bg");
		const cedar::Color bg = (silhouette && !bgArg) ? cedar::Color(1.0F, 1.0F, 1.0F, 1.0F) : parseColor(bgArg);
		const auto				sets = paramSets(args);
		if (!sets) {
			return kUsage;
		}

		if (!loadLibrary()) {
			return kFailure;
		}
		AssetRegistry&		   registry = AssetRegistry::Get();
		const AssetDefinition* def = registry.getDefinition(defName);
		if (def == nullptr) {
			std::cerr << "error: no such defName: " << defName << "\n";
			return kNotFound;
		}
		const LevelArg level = levelArg(args, *def);
		if (!level.valid) {
			return kUsage;
		}
		applyParams(defName, *sets);

		std::vector<std::vector<const cedar::TessellatedMesh*>> rows;
		std::vector<std::unique_ptr<cedar::TessellatedMesh>>	   built;
		if (grid) {
			const size_t classes = std::max<size_t>(def->ageClasses.size(), 1);
			for (size_t a = 0; a < classes; ++a) {
				auto&		   row = rows.emplace_back();
				const uint32_t variants = def->ageClasses.empty() ? std::max<uint32_t>(def->variantCount, 1U) : def->ageClasses[a].variants;
				for (uint32_t v = 0; v < (def->assetType == AssetType::Simple ? 1U : variants); ++v) {
					const uint32_t id = registry.templateId(defName, {.ageClass = static_cast<uint8_t>(a), .variant = static_cast<uint16_t>(v)});
					if (!level.level.has_value()) {
						row.push_back(registry.getTemplate(id));
						continue;
					}
					AssetRegistry::BuiltTemplate levelMesh = registry.buildTemplateLevel(id, *level.level);
					if (!levelMesh.mesh.has_value()) {
						std::cerr << "error: " << levelMesh.error << "\n";
						return kFailure;
					}
					row.push_back(built.emplace_back(std::make_unique<cedar::TessellatedMesh>(std::move(*levelMesh.mesh))).get());
				}
				std::cout << "  row " << (a + 1) << ": " << (def->ageClasses.empty() ? defName : def->ageClasses[a].name) << ", " << row.size()
						  << " variants\n";
			}
		} else {
			// The generator reads its age from the def's `age` param, so each cell overrides it.
			// One cell per (age, seed): every age by every seed, or with --pairs N the i-th age with the
			// i-th seed, N to a row.
			struct Cell {
				float	 age;
				uint32_t seed;
				size_t	 row;
			};
			std::vector<Cell> cells;
			if (pairsPerRow > 0) {
				for (size_t i = 0; i < ages.size(); ++i) {
					cells.push_back({ages[i], seeds[i], i / pairsPerRow});
				}
			} else {
				for (size_t sIdx = 0; sIdx < seeds.size(); ++sIdx) {
					for (const float age : ages) {
						cells.push_back({age, seeds[sIdx], sIdx});
					}
				}
			}
			const float density = level.level.has_value() ? def->detailLevels[*level.level] : AssetRegistry::kFullDetail;
			for (const Cell& cell : cells) {
				const float	   age = cell.age;
				const uint32_t seed = cell.seed;
				if (rows.size() <= cell.row) {
					rows.emplace_back();
				}
				auto& row = rows.back();
				{
					registry.overrideGeneratorParams(defName, {{"age", std::to_string(age)}});
					auto mesh = std::make_unique<cedar::TessellatedMesh>();
					if (!registry.buildMesh(defName, seed, *mesh, density)) {
						std::cerr << "error: " << defName << " at age " << age << " seed " << seed << " drew nothing\n";
						return kFailure;
					}
					std::cout << "  seed " << seed << " age " << age << ": " << mesh->getTriangleCount() << " triangles, "
							  << mesh->getVertexCount() << " vertices\n";
					row.push_back(built.emplace_back(std::move(mesh)).get());
				}
			}
		}

		if (!initGl()) {
			std::cerr << "error: could not create an OpenGL context (need a GPU/display)\n";
			return kFailure;
		}
		const assets::RenderedImage image = assets::renderMeshSheet(rows, ppm, bg, silhouette);
		shutdownGl();
		if (image.pixels.empty() || !cedar::writePngToFile(image.pixels.data(), image.width, image.height, out)) {
			std::cerr << "error: could not render " << defName << " to " << out << "\n";
			return kFailure;
		}
		std::cout << "wrote " << out << " (" << image.width << "x" << image.height << ")\n";
		return kOk;
	}

	int cmdRender(const std::vector<std::string>& args) {
		const auto defName = positional(args);
		if (!defName) {
			std::cerr << "error: render needs a defName\n";
			return kUsage;
		}
		const auto out = flagValue(args, "--out");
		if (!out) {
			std::cerr << "error: render needs --out <file.png>\n";
			return kUsage;
		}
		if (hasFlag(args, "--grid") || flagValue(args, "--age") || hasFlag(args, "--silhouette")) {
			return renderSheet(*defName, *out, args);
		}
		if (flagValue(args, "--level")) {
			std::cerr << "error: --level is for a --grid or --age sheet; a --seed render draws the reference level\n";
			return kUsage;
		}
		if (flagValue(args, "--ppm") || flagValue(args, "--pairs")) {
			std::cerr << "error: --ppm and --pairs are for a --grid or --age sheet; a --seed render is sized by --size\n";
			return kUsage;
		}

		int w = 256;
		int h = 256;
		if (const auto size = flagValue(args, "--size"); size && !parseSize(*size, w, h)) {
			std::cerr << "error: --size must be WxH, e.g. 256x256\n";
			return kUsage;
		}
		const cedar::Color bg = parseColor(flagValue(args, "--bg"));

		uint32_t seed = 0U;
		if (const auto seedArg = flagValue(args, "--seed")) {
			const std::optional<uint32_t> value = parseWhole<uint32_t>(*seedArg);
			if (!value) {
				std::cerr << "error: --seed must be an integer from 0 to 4294967295, got '" << *seedArg << "'\n";
				return kUsage;
			}
			seed = *value;
		}

		int samples = 1;
		if (const auto samplesArg = flagValue(args, "--samples")) {
			try {
				samples = std::max(1, std::stoi(*samplesArg));
			} catch (const std::exception&) {
				std::cerr << "error: --samples must be an integer\n";
				return kUsage;
			}
		}

		const auto sets = paramSets(args);
		if (!sets) {
			return kUsage;
		}

		if (!loadLibrary()) {
			return kFailure;
		}
		const AssetDefinition* def = AssetRegistry::Get().getDefinition(*defName);
		if (def == nullptr) {
			std::cerr << "error: no such defName: " << *defName << "\n";
			return kNotFound;
		}
		applyParams(*defName, *sets);

		if (!initGl()) {
			std::cerr << "error: could not create an OpenGL context (need a GPU/display)\n";
			return kFailure;
		}

		bool ok = true;
		if (samples <= 1) {
			ok = assets::renderToPng(*defName, *out, w, h, bg, seed);
			if (ok) {
				std::cout << "wrote " << *out << "\n";
			}
		} else {
			for (int i = 0; i < samples; ++i) {
				const std::string path = insertSuffix(*out, i);
				if (assets::renderToPng(*defName, path, w, h, bg, seed + static_cast<uint32_t>(i))) {
					std::cout << "wrote " << path << "\n";
				} else {
					ok = false;
				}
			}
		}

		shutdownGl();
		return ok ? kOk : kFailure;
	}

	int runCommand(const std::string& command, const std::vector<std::string>& args) {
		if (command == "list") {
			return cmdList(args);
		}
		if (command == "search") {
			return cmdSearch(args);
		}
		if (command == "inspect") {
			return cmdInspect(args);
		}
		if (command == "validate") {
			return cmdValidate(args);
		}
		if (command == "render") {
			return cmdRender(args);
		}
		std::cerr << "error: unknown command '" << command << "'\n\n" << kUsageText;
		return kUsage;
	}

} // namespace

int main(int argc, char** argv) {
	const ResultsOnStdout resultsOnStdout;
	// Only errors: what a load reports below them isn't about the command.
	cedar::Logger::initialize();
	for (int c = 0; c < static_cast<int>(cedar::LogCategory::Count); ++c) {
		cedar::Logger::setLevel(static_cast<cedar::LogCategory>(c), cedar::LogLevel::Error);
	}

	const std::vector<std::string> all(argv + 1, argv + argc);
	if (all.empty() || all[0] == "--help" || all[0] == "-h") {
		std::cout << kUsageText;
		return all.empty() ? kUsage : kOk;
	}

	// What throws in one folder's check, validate reports as an issue of that folder; any other command ends here.
	try {
		return runCommand(all[0], {all.begin() + 1, all.end()});
	} catch (const std::exception& error) {
		std::cerr << "error: " << error.what() << "\n";
		return kFailure;
	}
}
