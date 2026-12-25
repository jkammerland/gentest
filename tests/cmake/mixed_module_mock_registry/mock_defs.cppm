export module gentest.mixed_module_mock_defs;

export import gentest.mock;

export import gentest.mixed_module_cases;
export import gentest.mixed_module_extra_cases;
export import gentest.mixed_module_same_block_cases;
export import gentest.mixed_module_base_root;
export import gentest.mixed_module_base_component;
export import gentest.mixed_module_base_service;

export namespace mixmod::mocks {

using ServiceMock = gentest::mock<mixmod::Service>;

} // namespace mixmod::mocks

export namespace extramod::mocks {

using WorkerMock  = gentest::mock<extramod::Worker>;
using CourierMock = gentest::mock<extramod::Courier>;

} // namespace extramod::mocks

export namespace sameblock::mocks {

using ServiceMock = gentest::mock<sameblock::Service>;

} // namespace sameblock::mocks

export namespace basemod::mocks {

using LifecycleMock  = gentest::mock<basemod::Lifecycle>;
using ServiceMock    = gentest::mock<basemod::Service>;
using NetFailureMock = gentest::mock<basemod::NetFailure>;

} // namespace basemod::mocks
