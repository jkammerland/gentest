module;

export module gentest.mixed_module_cases;

export namespace mixmod {

template <class T>
concept Narrow = sizeof(T) <= 4;

struct Service {
    long factor = 2;

    virtual ~Service()                = default;
    virtual int compute(int argument) = 0;

    template <Narrow T> int round(T value) { return static_cast<int>(value); }
    template <class T>
        requires Narrow<T>
    auto scale(T value) const -> decltype(value * factor) {
        return value * factor;
    }
};

} // namespace mixmod
