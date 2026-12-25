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

struct DefaultArgLabel {
    int         value;
    const char *text;
};
#define VALIDATION_LABEL(value)                                                                                                            \
    ::fixture::validation::DefaultArgLabel { value, #value }

inline constexpr int kLabel = 3;

struct DefaultArgToken {
    explicit DefaultArgToken(int number) : number(number) {}
    int number;
};

// The mock cannot repeat any of these default arguments. The text of the label
// would change, a mock cannot point to a protected member of its target, and
// two of them are errors for DefaultArgToken.
template <class T> class UnrepeatableDefaultArgService {
  public:
    virtual ~UnrepeatableDefaultArgService() = default;

    virtual int label(DefaultArgLabel label = VALIDATION_LABEL(kLabel))                                    = 0;
    virtual int field(int UnrepeatableDefaultArgService::*member = &UnrepeatableDefaultArgService::hidden) = 0;
    virtual int construct(T value = T{})                                                                   = 0;

    template <class U> int lookup(U key, int limit = T::kLimit) { return static_cast<int>(key) + limit; }

  protected:
    int hidden = 0;
};

} // namespace fixture::validation
