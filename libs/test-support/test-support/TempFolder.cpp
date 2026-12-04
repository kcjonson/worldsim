#include "test-support/TempFolder.h"

#include <atomic>
#include <filesystem>
#include <random>
#include <string>
#include <string_view>
#include <system_error>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace test_support {

	namespace {

		long long processId() {
#ifdef _WIN32
			return _getpid();
#else
			return getpid();
#endif
		}

	} // namespace

	TempFolder::TempFolder(std::string_view purpose) {
		static std::atomic<unsigned> foldersMade{0};
		const std::filesystem::path	 parent = std::filesystem::temp_directory_path();
		const std::string			 stem =
			"worldsim-" + std::string(purpose) + "-" + std::to_string(processId()) + "-" + std::to_string(foldersMade++) + "-";
		std::random_device random;
		for (;;) {
			folder = parent / (stem + std::to_string(random()));
			// False for a name that is already a folder: only a folder this call made is this object's
			if (std::filesystem::create_directory(folder)) {
				return;
			}
		}
	}

	TempFolder::~TempFolder() {
		std::error_code ignored;
		std::filesystem::remove_all(folder, ignored);
	}

} // namespace test_support
