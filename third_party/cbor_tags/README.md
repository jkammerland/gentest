The part of cbor_tags that the gentest runtime needs, from master at commit 5568bde978f17ed3b4d76ded598163e4c3b6b763.

Source repository:
https://github.com/jkammerland/cbor_tags

Only `src/team/wire.cpp` includes these headers, and they aren't installed. Their include directory,
namespace and macros are renamed to `gentest_private_cbor`, so a test program can use any version of
cbor_tags itself. Don't edit them. Update them with:

  python3 scripts/update_cbor_tags.py <tag, branch or full commit>
