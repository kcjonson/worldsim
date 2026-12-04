#pragma once

// A scratch folder for one use by one test or benchmark, under the system's temp folder.

#include <filesystem>
#include <string_view>

namespace test_support {

	/// A folder of its own under the system's temp folder, made by the constructor and removed with
	/// everything in it by the destructor. Its name is worldsim-<purpose>-<process id>-<count>-<random>:
	/// the process id keeps two runs at once apart, the count two folders of one run, and the random
	/// part a process id used again by a later run whose earlier one left its folder behind. A name
	/// that is taken all the same is drawn again, so no two objects ever share a folder.
	class TempFolder {
	  public:
		explicit TempFolder(std::string_view purpose);
		~TempFolder();
		TempFolder(const TempFolder&) = delete;
		TempFolder& operator=(const TempFolder&) = delete;
		TempFolder(TempFolder&&) = delete;
		TempFolder& operator=(TempFolder&&) = delete;

		[[nodiscard]] const std::filesystem::path& path() const { return folder; }

	  private:
		std::filesystem::path folder;
	};

} // namespace test_support
