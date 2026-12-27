export module shared.cases;

#ifdef WITH_CHECKS
import checked.support;
#endif

export namespace shared {

[[gentest::test]] void common() {}

#ifdef WITH_CHECKS
[[gentest::test]] void extra() { static_assert(checks_enabled); }
#endif

} // namespace shared
