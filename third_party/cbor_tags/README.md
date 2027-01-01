The part of cbor_tags that the gentest runtime needs, from master at commit e7fbd3cf43b79475c8c6f273a0313eb9ab13ea80.

Source repository:
https://github.com/jkammerland/cbor_tags

Only `src/team/wire.cpp` includes these headers, and they aren't installed. Their include directory,
namespace and macros are renamed to `gentest_private_cbor`, so a test program can use any version of
cbor_tags itself. Don't edit them. Update them with:

  python3 scripts/update_cbor_tags.py <tag, branch or full commit>
