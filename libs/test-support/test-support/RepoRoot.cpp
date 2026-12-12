#include "test-support/RepoRoot.h"

#include <cedar/utils/ResourcePath.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>

namespace test_support {

	const char kRepoRootMarker[] = ".worldsim-root";

	namespace {

		std::filesystem::path findRepoRoot() {
			const std::filesystem::path executableFolder = cedar::getExecutableDir();
			std::filesystem::path		folder = executableFolder;
			while (!folder.empty()) {
				std::error_code ignored;
				if (std::filesystem::exists(folder / kRepoRootMarker, ignored)) {
					return folder;
				}
				// A drive's or the file system's root is its own parent
				std::filesystem::path parent = folder.parent_path();
				if (parent == folder) {
					break;
				}
				folder = std::move(parent);
			}
			// Ends the run instead of throwing: nothing catches in a benchmark or a static initializer, and
			// a Debug build's unhandled exception stops on a dialog that waits for an answer.
			const std::string reason = "no " + std::string(kRepoRootMarker) + " in any folder above the executable's (" +
									   executableFolder.string() + "), so it is not inside a checkout\n";
			// _Exit flushes nothing, so what the run printed so far goes out first, then the reason
			std::fflush(stdout);
			std::fputs(reason.c_str(), stderr);
			std::fflush(stderr);
			std::_Exit(EXIT_FAILURE);
		}

	} // namespace

	const std::filesystem::path& repoRoot() {
		static const std::filesystem::path root = findRepoRoot();
		return root;
	}

} // namespace test_support
