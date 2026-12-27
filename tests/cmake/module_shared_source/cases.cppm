export module shared.cases;

export import :part;

#ifdef WITH_CHECKS
import checked.support;
#endif

export namespace shared {

[[gentest::test]] void common() { static_assert(part_mode == MODE); }

#ifdef WITH_CHECKS
[[gentest::test]] void extra() { static_assert(checks_enabled); }
#endif

} // namespace shared
