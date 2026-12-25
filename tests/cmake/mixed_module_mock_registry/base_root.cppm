module;

#include <stdexcept>

export module gentest.mixed_module_base_root;

export namespace basemod {

struct Lifecycle {
    virtual ~Lifecycle()       = default;
    virtual int start(int arg) = 0;
    virtual int state() const { return 0; }

  protected:
    virtual int stop(int arg) { return arg; }
};

// No importer of this module can name std::runtime_error.
struct Failure : std::runtime_error {
    Failure() : std::runtime_error("failure") {}
    virtual int code() const { return 1; }
};

} // namespace basemod
