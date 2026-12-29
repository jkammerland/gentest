"""The runtime's copy of cbor_tags must share no name with the one a test program uses."""
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import update_cbor_tags  # noqa: E402

INCLUDE = ROOT / "third_party" / "cbor_tags" / "include"

# The options that need these are off.
OPTIONAL_LIBRARIES = ("fmt/", "boost/", "magic_enum/", "nameof")


class VendoredCborTagsTests(unittest.TestCase):
    def test_every_header_has_names_of_its_own(self):
        headers = [path for path in INCLUDE.rglob("*") if path.is_file()]
        self.assertGreater(len(headers), len(update_cbor_tags.ENTRY_HEADERS))
        for header in headers:
            with self.subTest(header=header.relative_to(INCLUDE).as_posix()):
                self.assertEqual(header.relative_to(INCLUDE).parts[0], "gentest_private_cbor")
                text = header.read_text(encoding="utf-8")
                self.assertEqual(update_cbor_tags.upstream_names(text), [])

                # The copy is complete, so nothing of it is looked up elsewhere.
                for name in update_cbor_tags.INCLUDE.findall(text):
                    if name.endswith(".h") and not name.startswith(OPTIONAL_LIBRARIES):
                        self.assertTrue((INCLUDE / name).is_file() or (header.parent / name).is_file(), name)

    def test_the_runtime_uses_only_the_copy(self):
        for source in (*(ROOT / "src").rglob("*.cpp"), *(ROOT / "src").rglob("*.h"), *(ROOT / "include").rglob("*.h")):
            if source.name == "record_cbor.h":
                continue  # The adapter for the program's own cbor_tags.
            with self.subTest(source=source.relative_to(ROOT).as_posix()):
                self.assertNotRegex(source.read_text(encoding="utf-8"), r'include\s*[<"]cbor_tags/')

    def test_the_license_notice_names_the_vendored_commit(self):
        commit = (update_cbor_tags.VENDORED / "VENDORED_TAG.txt").read_text(encoding="utf-8").split()[-1]
        notice = (update_cbor_tags.LICENSES / "NOTICE.txt").read_text(encoding="utf-8")
        self.assertIn(commit, update_cbor_tags.NOTICE_COMMIT.search(notice).group())

    def test_each_kind_of_name_is_changed_and_recognized(self):
        original = (
            '#if __has_include("cbor_tags/cbor.h")\n#include <cbor_tags/cbor.h>\n#endif\n#if CBOR_TAGS_DEBUG\n#endif\n'
            "namespace cbor::tags { struct cbor_header {}; }\nusing T = ::cbor::tags::cbor_header;\n"
        )
        self.assertEqual(update_cbor_tags.upstream_names(original), ["CBOR_TAGS_DEBUG", "cbor", "cbor_tags/"])
        self.assertEqual(
            update_cbor_tags.renamed(original),
            '#if __has_include("gentest_private_cbor/cbor.h")\n#include <gentest_private_cbor/cbor.h>\n#endif\n'
            "#if GENTEST_PRIVATE_CBOR_TAGS_DEBUG\n#endif\n"
            "namespace gentest_private_cbor::tags { struct cbor_header {}; }\n"
            "using T = ::gentest_private_cbor::tags::cbor_header;\n",
        )


if __name__ == "__main__":
    unittest.main()
