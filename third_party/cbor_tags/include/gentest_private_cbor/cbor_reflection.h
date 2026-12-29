#pragma once

#include "gentest_private_cbor/cbor_concepts.h"
#include "gentest_private_cbor/cbor_detail.h"
#include "gentest_private_cbor/cbor_reflection_config.h"

#if GENTEST_PRIVATE_CBOR_TAGS_HAS_STD_REFLECTION
#include "gentest_private_cbor/cbor_reflection_std.h"
#elif GENTEST_PRIVATE_CBOR_TAGS_HAS_BOOST_PFR_NAMES
#include "gentest_private_cbor/cbor_reflection_pfr.h"
#else
#include <gentest_private_cbor/cbor_reflection_impl.h>
#endif
