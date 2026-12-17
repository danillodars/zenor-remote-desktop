#include "core/ReconnectPolicy.h"

#include <algorithm>
#include <cmath>

namespace zenor::core {

std::chrono::milliseconds ReconnectPolicy::delayFor(std::uint32_t attempt, double jitter01) const {
    if (attempt == 0)
        attempt = 1;
    const double base = static_cast<double>(config_.initialDelay.count()) *
                        std::pow(config_.multiplier, static_cast<double>(attempt - 1));
    const double capped = std::min(base, static_cast<double>(config_.maxDelay.count()));
    // jitter01 em [0,1) -> fator em [1-j, 1+j)
    const double factor = 1.0 + (std::clamp(jitter01, 0.0, 1.0) * 2.0 - 1.0) * config_.jitterRatio;
    const double value = std::max(0.0, capped * factor);
    return std::chrono::milliseconds(static_cast<std::int64_t>(value));
}

bool ReconnectPolicy::shouldRetry(std::uint32_t attemptsSoFar) const {
    return config_.maxAttempts == 0 || attemptsSoFar < config_.maxAttempts;
}

} // namespace zenor::core
