#pragma once

namespace fixture::validation {

class IgnoredUnsupportedService {
    struct Key {};

  public:
    virtual ~IgnoredUnsupportedService() = default;

    virtual int value() = 0;

    template <class T> auto doubled(T number) { return number + number; }
    static auto             key() { return Key{}; }
    virtual int             unlock(const Key &) { return 8; }

  private:
        operator bool() const  = delete;
    int log(char const *, ...) = delete;
    int load() volatile        = delete;
};

} // namespace fixture::validation
