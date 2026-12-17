#pragma once

#include <chrono>
#include <cstdint>

namespace zenor::core {

// Backoff exponencial com teto e jitter determinístico injetável (plano §4.1).
// Nunca reutiliza senha automaticamente após falha de autenticação: a decisão
// de repetir credenciais é da camada de sessão, não desta política.
class ReconnectPolicy {
  public:
    struct Config {
        std::chrono::milliseconds initialDelay{1000};
        std::chrono::milliseconds maxDelay{30000};
        double multiplier = 2.0;
        std::uint32_t maxAttempts = 5; // 0 = ilimitado
        double jitterRatio = 0.2;      // ±20%
    };

    ReconnectPolicy() = default;
    explicit ReconnectPolicy(const Config& config) : config_(config) {}

    // attempt começa em 1. jitter01 em [0,1) (injete um RNG real na produção;
    // nos testes, um valor fixo).
    [[nodiscard]] std::chrono::milliseconds delayFor(std::uint32_t attempt, double jitter01) const;
    [[nodiscard]] bool shouldRetry(std::uint32_t attemptsSoFar) const;
    [[nodiscard]] const Config& config() const { return config_; }

  private:
    Config config_{};
};

} // namespace zenor::core
