#pragma once

// The shipped behavior library with its cuts beginning by having the tool their source takes, for the tests of a colonist
// who goes for one: the shipped files with those lines added, as they will ship.

#include "ChainEntries.h"
#include "ShippedConfig.test.h"

#include <test-support/TempFolder.h>

#include <fstream>
#include <iterator>

namespace ecs::testing {

	inline constexpr const char* kHaveSourcesTool = R"(<have tool="source" fetch="get_tool"/>)";

	inline constexpr const char* kGetTool = R"(
  <chain id="get_tool">
    <go query="tool_to_get"/>
    <do action="take" claims="source_quantity"/>
  </chain>
  <query id="tool_to_get">
    <from pile="tool"/>
    <from container="tool"/>
    <weigh fact="distance" by="-1"/>
  </query>
)";

	/// A library, and the condition vocabulary that knows its names.
	struct FetchingEntries {
		assets::EntryLibrary			library;
		conditions::ConditionVocabulary vocabulary;
	};

	inline const FetchingEntries& fetchingEntries() {
		static const std::unique_ptr<FetchingEntries> entries = [] {
			const test_support::TempFolder folder("fetching-entries");
			const std::filesystem::path	   config = folder.path() / "config";
			std::filesystem::copy(repoConfig(), config, std::filesystem::copy_options::recursive);
			const auto insert = [&config](const char* file, const std::string& where, bool after, const std::string& text) {
				const std::filesystem::path path = config / "work" / file;
				std::ifstream				in(path, std::ios::binary);
				std::string					written(std::istreambuf_iterator<char>(in), {});
				in.close();
				const std::size_t at = written.find(where);
				if (at == std::string::npos) {
					stopOnErrors("work entries", {std::string(file) + " no longer holds " + where});
				}
				written.insert(after ? at + where.size() : at, text);
				std::ofstream(path, std::ios::binary) << written;
			};
			insert("gathering.xml", R"(<chain id="cut_and_carry_in">)", true, kHaveSourcesTool);
			insert("gathering.xml", R"(<chain id="cut_and_leave">)", true, kHaveSourcesTool);
			insert("gathering.xml", "</colonyWork>", false, kGetTool);
			insert("orders.xml", R"(<chain id="cut_marked">)", true, kHaveSourcesTool);

			(void)shippedEntries(); // loads the shipped ladder its rungs are read against
			assets::testing::ShippedEntrySources sources = assets::testing::shippedEntrySources(assets::PriorityConfig::Get().rungs());
			sources.sources.configRoot = config;
			assets::EntryLoad load = assets::loadEntries(sources.sources);
			stopOnErrors("entries with a tool fetch", load.errors);
			auto built = std::make_unique<FetchingEntries>();
			built->library = std::move(load.library);
			std::vector<assets::ConditionKindDef> kinds;
			const LibraryNames					  names = LibraryNames::of(built->library);
			stopOnErrors(
				"condition vocabulary",
				loadConditionVocabulary(built->vocabulary, kinds, repoConfig() / "conditions", shippedTraits(), names.names())
			);
			return built;
		}();
		return *entries;
	}

	/// His chain is in the fetch of a tool.
	[[nodiscard]] inline bool toolFetched(const ChainProgress& running) {
		return running.active() && toolFetchOf(fetchingEntries().library, running) != nullptr;
	}

} // namespace ecs::testing
