#include "public/native_unsupported.hpp"

// The generated header is quiet about append(). Code after it is not.
void expect_deprecated_method() {
    fixture::JournalMock journal;
    EXPECT_CALL(journal, append).times(0);
}
