export module gentest.mixed_module_base_service;

// Lifecycle is not visible here.
import gentest.mixed_module_base_component;

export namespace basemod {

struct Service : Component {
    int         start(int arg) override { return stop(arg); }
    int         id() const override { return 2; }
    virtual int compute(int arg) = 0;
};

} // namespace basemod
