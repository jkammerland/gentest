module;

#include <stdarg.h>

export module gentest.additive_provider;

export namespace provider {

struct Service {
    virtual ~Service()                                         = default;
    virtual int compute(int argument)                          = 0;
    virtual int format(const char *pattern, va_list arguments) = 0;
};

} // namespace provider
