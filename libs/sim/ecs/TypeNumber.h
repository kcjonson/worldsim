#pragma once

#include <atomic>
#include <cstddef>
#include <type_traits>

namespace ecs {

	/// Numbers the types of one `Kind` (components, systems) from 0 in the order they are first asked for, so a table of them
	/// is an array. The order differs from run to run: nothing the simulation decides may go by it.
	template <typename Kind> class TypeNumber {
	  public:
		template <typename T> [[nodiscard]] static std::size_t of() { return numbered<std::remove_cv_t<T>>(); }

	  private:
		template <typename T> static std::size_t numbered() {
			static const std::size_t number = next++;
			return number;
		}
		static inline std::atomic<std::size_t> next{0};
	};

} // namespace ecs
