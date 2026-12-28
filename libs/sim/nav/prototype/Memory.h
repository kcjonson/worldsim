#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace prototype {

	// Counts the bytes the calling thread allocates while it lives. Memory.cpp replaces the program's operator new for it. Put
	// one round a deep copy to learn how large something is, or round copying on write to learn what it copied.
	class CountAllocations {
	  public:
		CountAllocations();
		~CountAllocations();
		CountAllocations(const CountAllocations&) = delete;
		CountAllocations& operator=(const CountAllocations&) = delete;

		std::int64_t bytes() const;

	  private:
		std::int64_t before;
	};

	// Private bytes of the whole process.
	std::int64_t processBytes();

	// Ends the process with kOverMemoryLimit once it has more than this, and says on the error stream what it was doing.
	constexpr int kOverMemoryLimit = 5;
	void		  limitMemory(double gigabytes, const std::string& run);

	// What the process is doing, for that line. `part` has to live on, as a literal does.
	void noteProgress(const char* part, std::uint32_t tick, std::uint32_t ticks);
	// The same, and a line about its memory at each quarter of the ticks. `holds` is asked only then, and only while there is room
	// for the copy that counting a mesh takes.
	void logMemory(const char* part, std::uint32_t tick, std::uint32_t ticks, const std::function<std::string()>& holds);
	bool isQuarter(std::uint32_t tick, std::uint32_t ticks);
	std::string megabytes(std::int64_t bytes);

} // namespace prototype
