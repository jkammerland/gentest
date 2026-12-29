#include "gentest/detail/team_wire.h"

#include <algorithm>
#include <utility>

// A test program may use another version of cbor_tags. Under a name of its own, the
// linker can't mix the inline functions of that version with these.
#define cbor gentest_private_cbor
#include <cbor_tags/cbor_decoder.h>
#include <cbor_tags/cbor_encoder.h>

namespace gentest::detail::team {
namespace {

template <class T> void put(Bytes &out, const T &value) {
    auto encoder = cbor::tags::make_encoder(out);
    (void)encoder(value);
}

} // namespace

void Writer::integer(std::int64_t value) { put(out, value); }
void Writer::natural(std::uint64_t value) { put(out, value); }
void Writer::boolean(bool value) { put(out, value); }
void Writer::real(float value) { put(out, value); }
void Writer::real(double value) { put(out, value); }
void Writer::bytes(std::span<const std::byte> value) { put(out, value); }
void Writer::array(std::size_t size) { put(out, cbor::tags::as_array{size}); }

struct Reader::Impl {
    // Each read returns the number of bytes it used, so finish() can tell whether any are left.
    using Counting =
        cbor::tags::Options<cbor::tags::Option<cbor::tags::expected<std::size_t, cbor::tags::status_code>>, cbor::tags::default_wrapping>;

    Bytes                                                                        in;
    decltype(cbor::tags::make_decoder_with_options<Counting>(std::as_const(in))) decoder;
    std::size_t                                                                  used = 0;
    bool                                                                         ok   = true;

    explicit Impl(std::span<const std::byte> bytes)
        : in(bytes.begin(), bytes.end()), decoder(cbor::tags::make_decoder_with_options<Counting>(std::as_const(in))) {}

    template <class T> auto take() -> T {
        T value{};
        if (!ok)
            return value;
        const auto count = decoder(value);
        if (!count) {
            ok = false;
            return T{};
        }
        used += *count;
        return value;
    }
};

Reader::Reader(std::span<const std::byte> in) : impl_(std::make_unique<Impl>(in)) {}
Reader::~Reader() = default;

auto Reader::integer() -> std::int64_t { return impl_->take<std::int64_t>(); }
auto Reader::natural() -> std::uint64_t { return impl_->take<std::uint64_t>(); }
auto Reader::boolean() -> bool { return impl_->take<bool>(); }
auto Reader::real32() -> float { return impl_->take<float>(); }
auto Reader::real64() -> double { return impl_->take<double>(); }
auto Reader::bytes() -> Bytes { return impl_->take<Bytes>(); }

auto Reader::array() -> std::size_t {
    const auto header = impl_->take<cbor::tags::as_array_any>();
    // Every element takes at least one byte, so a larger size can't be true.
    if (header.indefinite || header.size > impl_->in.size())
        impl_->ok = false;
    return impl_->ok ? static_cast<std::size_t>(header.size) : 0;
}

void Reader::fail() { impl_->ok = false; }
auto Reader::ok() const -> bool { return impl_->ok; }
auto Reader::finish() const -> bool { return impl_->ok && impl_->used == impl_->in.size(); }

} // namespace gentest::detail::team
