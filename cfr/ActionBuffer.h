#ifndef POKERCFR_ACTIONBUFFER_H
#define POKERCFR_ACTIONBUFFER_H
#include <array>
#include <memory>
#include <stdexcept>

namespace MCCFR::detail {
  // Keep existing small poker trees allocation-free, without assuming <=8 actions.
  template<class T> class ActionBuffer {
    std::array<T,8> small{};
    std::unique_ptr<T[]> large;
  public:
    explicit ActionBuffer(int n) {
      if(n < 1) throw std::invalid_argument("ActionBuffer: action count must be positive");
      if(n > 8) large = std::make_unique<T[]>(size_t(n));
    }
    T * data() { return large ? large.get() : small.data(); }
  };
}
#endif
