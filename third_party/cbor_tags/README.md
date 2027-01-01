The part of cbor_tags that the gentest runtime needs, from v0.30.0 at commit bbfe8216a3f5e2c470dfc2d365bb3d6ae72e6b25.

Source repository:
https://github.com/jkammerland/cbor_tags

Only `src/team/wire.cpp` includes these headers, and they aren't installed. Their include directory,
namespace and macros are renamed to `gentest_private_cbor`, so a test program can use any version of
cbor_tags itself. Don't edit them. Update them with:

  python3 scripts/update_cbor_tags.py <tag, branch or full commit>
