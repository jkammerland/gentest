#pragma once

namespace fixture::validation {

struct DefaultArgOptions {
    int value = 17;

    bool operator==(const DefaultArgOptions &) const = default;
};

struct TypeDefaultArgService {
    virtual ~TypeDefaultArgService() = default;

    virtual int value(DefaultArgOptions options = DefaultArgOptions{}) = 0;
};

// The mock cannot call next(), so only the original has this default argument.
class PrivateDefaultArgService {
    static int next() { return 5; }

  public:
    virtual ~PrivateDefaultArgService() = default;

    virtual int value(int first = 1, int second = next(), int third = 3) = 0;
};

} // namespace fixture::validation
