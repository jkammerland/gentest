module;

#include <stdarg.h>
#include <stddef.h>

export module gentest.additive_provider;

export namespace provider {

struct Service {
    virtual ~Service()                                         = default;
    virtual int compute(int argument)                          = 0;
    virtual int format(const char *pattern, va_list arguments) = 0;
    virtual int fill(size_t count = size_t{3})                 = 0;
};

} // namespace provider
