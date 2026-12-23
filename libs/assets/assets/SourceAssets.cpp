#include "assets/SourceAssets.h"

#include <cedar/utils/ResourcePath.h>

#include <system_error>
#include <vector>

namespace assets {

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
				// The repo marker skips the staged copy beside the exe.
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

} // namespace assets
