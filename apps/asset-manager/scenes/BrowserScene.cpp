#include "AssetDetailView.h"
#include "AssetRow.h"
#include "AssetThumbnail.h"
#include "GroundBakeView.h"
#include "SceneTypes.h"

#include <application/App.h>
#include <assets/AssetBootstrap.h>
#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/RecipeRegistry.h>
#include <cedar/primitives/Primitives.h>
#include <scene/Scene.h>
#include <theme/Theme.h>
#include <theme/Tokens.h>
#include <sitka/components/Button.h>
#include <sitka/components/SegmentedControl.h>
#include <sitka/components/TextInput.h>
#include <sitka/shapes/Rectangle.h>
#include <sitka/shapes/Text.h>
#include <sitka/theme/Tokens.h>
#include <cedar/utils/Log.h>
#include <cedar/utils/ResourcePath.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace {

	constexpr const char* kSceneName = "browser";
	constexpr float		  kTopBar = 56.0F;
	constexpr float		  kTreeWidth = 324.0F;

	namespace t = theme::tokens::theme;

	std::string toLower(std::string s) {
		std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return s;
	}

	// The asset-manager is always run from a build tree, but authors edit the SOURCE
	// assets/. Walk up from the executable (then cwd) to the repo root -- the first
	// ancestor carrying assets/world plus a repo marker -- and return its assets/ dir,
	// so Reload re-reads the files being edited, not the build-time copy beside the
	// exe (which lacks a repo marker and is therefore skipped). Empty when run outside
	// a source tree (a shipped build), where the caller falls back to findResource.
	std::filesystem::path findSourceAssetsRoot() {
		namespace fs = std::filesystem;
		std::vector<fs::path> starts;
		if (auto exeDir = cedar::getExecutableDir(); !exeDir.empty()) {
			starts.push_back(std::move(exeDir));
		}
		try {
			starts.push_back(fs::current_path());
		} catch (const fs::filesystem_error&) {
			// cwd was deleted (common in IDE terminals); the exe-dir start still covers us.
		}
		for (const auto& start : starts) {
			std::error_code ec;
			for (fs::path dir = start; !dir.empty(); dir = dir.parent_path()) {
				const bool hasAssets = fs::exists(dir / "assets" / "world", ec);
				const bool isRepo = fs::exists(dir / ".git", ec) || fs::exists(dir / "CMakeLists.txt", ec);
				if (hasAssets && isRepo) {
					return dir / "assets";
				}
				if (dir == dir.root_path()) {
					break;
				}
			}
		}
		return {};
	}

	// A hairline along one edge of its parent.
	sitka::Layout edge(sitka::Inset inset) {
		return {.position = sitka::Position::Absolute, .inset = inset};
	}

	class BrowserScene : public app::Scene {
	  public:
		void onEnter(app::App& app) override {
			LOG_INFO(Engine, "AssetManager BrowserScene - Entering");
			coordinateSystem = &app.coordinateSystem();

			// Prefer the SOURCE assets/ -- this is a live authoring tool, so Reload should
			// re-read the files being edited, not the build-time copy beside the exe.
			if (const std::filesystem::path src = findSourceAssetsRoot(); !src.empty()) {
				worldRoot = (src / "world").string();
				sandboxRoot = (src / "sandbox" / "items").string();
				sharedScripts = (src / "shared" / "scripts").string();
				renderingFile = (src / "config" / "construction" / "rendering.xml").string();
				worldRecipes = std::filesystem::exists(src / "recipes") ? (src / "recipes").string()
																		: cedar::findResourceString("assets/recipes");
				LOG_INFO(Engine, "AssetManager: live source assets at %s", worldRoot.c_str());
			} else {
				worldRoot = cedar::findResourceString("assets/world");
				sandboxRoot = cedar::findResourceString("assets/sandbox/items");
				sharedScripts = cedar::findResourceString("assets/shared/scripts");
				renderingFile = cedar::findResourceString("assets/config/construction/rendering.xml");
				worldRecipes = cedar::findResourceString("assets/recipes");
			}
			// The parts overlays' look; a missing file keeps the built-in one.
			assets::ConstructionRegistry::Get().loadRendering(renderingFile);
			refreshNames();

			theme::apply(ui());
			const sitka::Theme& palette = ui().getTheme();
			const float		 hairline = palette.get(t::border::bw);
			const sitka::Style	 surface{.backgroundColor = palette.get(t::color::bgPanel)};
			root().get()->setLayout({.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column});

			sitka::Ref<sitka::Rectangle> topBar = root().addChild<sitka::Rectangle>({
				.id = "am_top_bar",
				.size = {sitka::kAuto, kTopBar},
				.layout =
					{.display = sitka::Display::Flex,
					 .flexDirection = sitka::FlexDirection::Row,
					 .gap = 12.0F,
					 .padding = {0.0F, 12.0F},
					 .alignItems = sitka::AlignItems::Center,
					 .flexShrink = 0.0F},
				.style = surface,
			});
			topBar.addChild<sitka::Rectangle>(
				{.size = {sitka::kAuto, hairline}, .layout = edge({.right = 0.0F, .bottom = 0.0F, .left = 0.0F}), .style = sitka::styles::divider}
			);
			topBar.addChild<sitka::TextInput>({
				.id = "am_search",
				.size = {kTreeWidth - 12.0F, sitka::kAuto},
				.placeholder = "Search assets...",
				.onChange = [this](const std::string& text) {
					searchText = text;
					pendingRebuild = true;
				},
			});
			topBar.addChild<sitka::Button>({.id = "am_reload", .label = "Reload", .onPress = [this] { reload(); }});
			// The game's assets, or the ui-sandbox's demo items (the parts workbench), one set at a time.
			topBar.addChild<sitka::SegmentedControl>({
				.id = "am_source",
				.options = {"World", "Sandbox"},
				.selected = sandbox ? 1 : 0,
				.controlSize = sitka::ControlSize::Sm,
				.onChange =
					[this](int index) {
						sandbox = index == 1;
						reload();
					},
			});
			summary = topBar.addChild<sitka::Text>({.id = "am_summary", .style = sitka::styles::text::secondary});

			// Free to be shorter than its content, so a long definition scrolls in its well instead of
			// pushing the window's height.
			sitka::Ref<sitka::Component> body = root().addChild<sitka::Component>({
				.minSize = {sitka::kAuto, 0.0F},
				.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Row, .flexGrow = 1.0F},
			});
			sitka::Ref<sitka::Rectangle> sidebar = body.addChild<sitka::Rectangle>({
				.size = {kTreeWidth, sitka::kAuto},
				.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .padding = 12.0F},
				.style = surface,
			});
			sidebar.addChild<sitka::Rectangle>(
				{.size = {hairline, sitka::kAuto}, .layout = edge({.top = 0.0F, .right = 0.0F, .bottom = 0.0F}), .style = sitka::styles::divider}
			);
			tree = sidebar.addChild<sitka::Component>({
				.id = "am_tree_scroll",
				.layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column, .flexGrow = 1.0F},
				.overflow = sitka::Overflow::Scroll,
			});
			detail = body.addChild<asset_manager::AssetDetailView>({.layout = {.flexGrow = 1.0F}, .coordinateSystem = coordinateSystem});

			updateSummary();
			rebuildTree();
		}

		void update(const app::FrameContext& /*frame*/) override {
			if (pendingRebuild) {
				pendingRebuild = false;
				rebuildTree();
			}
		}

		void render(float /*alpha*/) override { cedar::Primitives::clear(ui().getTheme().get(t::color::bgVoid)); }

		std::string exportState() const override {
			return R"({"scene": "browser", "source": ")" + std::string(sandbox ? "sandbox" : "world") + R"(", "selected": ")" + selected +
				   R"(", "partsTurnQuanta": )" + std::to_string(detail.get() != nullptr ? detail.get()->partsTurn() : 0) + "}";
		}
		const char* name() const override { return kSceneName; }

	  private:
		void refreshNames() {
			allNames = assets::AssetRegistry::Get().getDefinitionNames();
			std::sort(allNames.begin(), allNames.end());
			LOG_INFO(Engine, "AssetManager: %zu definitions", allNames.size());
		}

		void updateSummary() {
			const assets::ValidationReport& report = assets::AssetRegistry::Get().getValidationReport();
			const int errors = report.errorCount() + static_cast<int>(assets::RecipeRegistry::Get().problems().size());
			sitka::Text* shown = summary.get();
			const auto counted = [](size_t count, const char* noun) { return std::to_string(count) + " " + noun + (count == 1 ? "" : "s"); };
			shown->setText(
				counted(allNames.size(), "asset") + "    -    " + counted(static_cast<size_t>(errors), "error") + ", " +
				counted(static_cast<size_t>(report.warningCount()), "warning")
			);
			shown->setStyle(
				sitka::styles::text::secondary.extend({.color = ui().getTheme().get(errors > 0 ? t::color::statusCrit : t::color::textDim)})
			);
		}

		std::string categoryOf(const std::string& defName) const {
			const assets::AssetDefinition* def = assets::AssetRegistry::Get().getDefinition(defName);
			if (def == nullptr || def->baseFolder.empty()) {
				return "other";
			}
			const std::string parent = def->baseFolder.parent_path().filename().string();
			return parent.empty() ? "other" : parent;
		}

		// Callbacks from the tree's rows defer the rebuild out of the event that removes them.
		void selectAsset(const std::string& defName) {
			selected = defName;
			detail.get()->setAsset(defName);
			pendingRebuild = true;
		}

		void toggleCategory(const std::string& category) {
			auto it = collapsed.find(category);
			if (it == collapsed.end()) {
				collapsed.insert(category);
			} else {
				collapsed.erase(it);
			}
			pendingRebuild = true;
		}

		void reload() {
			asset_manager::AssetThumbnail::clearCache();
			asset_manager::GroundBakeView::clearCache();
			assets::ConstructionRegistry::Get().loadRendering(renderingFile);
			assets::loadAssetSystem(
				{.definitions = sandbox ? sandboxRoot : worldRoot, .sharedScripts = sharedScripts, .recipes = sandbox ? std::string() : worldRecipes},
				false,
				assets::AssetChecks::Authoring
			);
			refreshNames();
			updateSummary();

			if (std::find(allNames.begin(), allNames.end(), selected) == allNames.end()) {
				selected.clear();
			}
			detail.get()->setAsset(selected);
			pendingRebuild = true;
			LOG_INFO(Engine, "AssetManager: reloaded from disk (%zu definitions)", allNames.size());
		}

		void rebuildTree() {
			if (list.get() != nullptr) {
				tree.get()->removeChild(list);
			}
			list = tree.addChild<sitka::Component>(
				{.id = "am_tree_layout", .layout = {.display = sitka::Display::Flex, .flexDirection = sitka::FlexDirection::Column}}
			);

			addLibraryProblems();
			addRecipeProblems();

			const std::string								needle = toLower(searchText);
			std::map<std::string, std::vector<std::string>> groups;
			for (const auto& name : allNames) {
				if (!needle.empty() && toLower(name).find(needle) == std::string::npos) {
					continue;
				}
				groups[categoryOf(name)].push_back(name);
			}

			for (auto& [category, names] : groups) {
				const bool expanded = !collapsed.contains(category);
				list.addChild<asset_manager::GroupHeaderRow>({.label = category, .expanded = expanded, .onToggle = [this, category]() {
																  toggleCategory(category);
															  }});
				if (!expanded) {
					continue;
				}
				for (const auto& name : names) {
					list.addChild<asset_manager::AssetRow>({
						.defName = name,
						.selected = name == selected,
						.onSelect = [this](const std::string& chosen) { selectAsset(chosen); },
						.coordinateSystem = coordinateSystem,
					});
				}
			}
		}

		// A validation issue of no one asset (the view config, the definitions folder) has no asset to select, so those
		// head the tree too, whatever the search: the header's error count counts them.
		void addLibraryProblems() {
			std::string text;
			for (const assets::ValidationIssue& issue : assets::AssetRegistry::Get().getValidationReport().issues) {
				if (!issue.defName.empty()) {
					continue;
				}
				const bool		  named = issue.context.empty() || issue.message.find(issue.context) != std::string::npos;
				const std::string where = named ? "" : " (" + issue.context + ")";
				text += std::string(text.empty() ? "" : "\n") + (issue.severity == assets::Severity::Error ? "[error] " : "[warning] ") + issue.message + where;
			}
			if (text.empty()) {
				return;
			}
			list.addChild<sitka::Text>({.layout = {.flexShrink = 0.0F}, .style = sitka::styles::label, .text = "LIBRARY"});
			list.addChild<sitka::Text>({
				.id = "am_library_problems",
				.layout = {.flexShrink = 0.0F},
				.style = sitka::styles::text::body.extend({.color = ui().getTheme().get(t::color::statusCrit)}),
				.text = text,
				.wrap = true,
			});
		}

		// A recipe has no asset to select, so the recipes' problems head the tree, shown whatever the search.
		void addRecipeProblems() {
			const std::vector<std::string>& problems = assets::RecipeRegistry::Get().problems();
			if (problems.empty()) {
				return;
			}
			std::string text;
			for (const std::string& problem : problems) {
				text += (text.empty() ? "[error] " : "\n[error] ") + problem;
			}
			list.addChild<sitka::Text>({.layout = {.flexShrink = 0.0F}, .style = sitka::styles::label, .text = "RECIPES"});
			list.addChild<sitka::Text>({
				.id = "am_recipe_problems",
				.layout = {.flexShrink = 0.0F},
				.style = sitka::styles::text::body.extend({.color = ui().getTheme().get(t::color::statusCrit)}),
				.text = text,
				.wrap = true,
			});
		}

		sitka::Ref<sitka::Text>						summary;
		sitka::Ref<sitka::Component>					tree;
		sitka::Ref<sitka::Component>					list;
		sitka::Ref<asset_manager::AssetDetailView> detail;

		std::string					worldRoot;
		std::string					sandboxRoot;
		std::string					sharedScripts;
		std::string					renderingFile;
		std::string					worldRecipes;
		bool						sandbox = false; // browsing the sandbox's items instead of the world's
		std::vector<std::string>	allNames;
		std::string					searchText;
		std::string					selected;
		std::set<std::string>		collapsed;
		bool						pendingRebuild = false;
		cedar::CoordinateSystem* coordinateSystem = nullptr; // the app's
	};

} // namespace

namespace asset_manager::scenes {
	extern const asset_manager::SceneInfo Browser = {kSceneName, []() { return std::make_unique<BrowserScene>(); }};
} // namespace asset_manager::scenes
