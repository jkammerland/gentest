export module gentest.mixed_module_base_component;

import gentest.mixed_module_base_root;

export namespace basemod {

struct Component : Lifecycle {
    virtual int id() const { return 1; }
};

struct NetFailure : Failure {
    int          code() const override { return 2; }
    virtual bool retry() const { return false; }
};

} // namespace basemod
