#pragma once

#include <optional>
#include <string>
#include <utility>

namespace markd {

struct Error {
    std::string code;
    std::string message;
};

// A value or a domain error. This is the std::expected shape without depending
// on it: libstdc++ hides std::expected from Clang 18 because that compiler
// still reports __cpp_concepts as 201907.
struct Failure {
    Error error;
};

[[nodiscard]] inline Failure failure(Error error) {
    return Failure{std::move(error)};
}

template <typename T> class Result {
public:
    Result(T value) : value_(std::move(value)), ok_(true) {}
    Result(Failure failed) : error_(std::move(failed.error)), ok_(false) {}

    [[nodiscard]] explicit operator bool() const noexcept { return ok_; }
    [[nodiscard]] T& operator*() { return *value_; }
    [[nodiscard]] const T& operator*() const { return *value_; }
    [[nodiscard]] T* operator->() { return &*value_; }
    [[nodiscard]] const T* operator->() const { return &*value_; }
    [[nodiscard]] const Error& error() const { return error_; }

private:
    std::optional<T> value_;
    Error error_{};
    bool ok_ = false;
};

template <> class Result<void> {
public:
    Result() = default;
    Result(Failure failed) : error_(std::move(failed.error)), ok_(false) {}

    [[nodiscard]] explicit operator bool() const noexcept { return ok_; }
    [[nodiscard]] const Error& error() const { return error_; }

private:
    Error error_{};
    bool ok_ = true;
};

} // namespace markd
