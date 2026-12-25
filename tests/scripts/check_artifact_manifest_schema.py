"""Validate generated artifact manifests against the published JSON schema."""

import json
from pathlib import Path
import re
import sys

TYPES = {"object": dict, "array": list, "string": str, "null": type(None)}
ANNOTATIONS = {"$schema", "$id", "title", "description"}


def violations(value, schema, where="manifest"):
    """Yield one message for each rule that `value` breaks."""
    for keyword, rule in schema.items():
        if keyword in ANNOTATIONS:
            continue
        if keyword == "type":
            if not isinstance(value, TYPES[rule]):
                yield f"{where}: {value!r} is not of type {rule}"
        elif keyword == "const":
            if type(value) is not type(rule) or value != rule:
                yield f"{where}: {value!r} is not {rule!r}"
        elif keyword == "enum":
            if value not in rule:
                yield f"{where}: {value!r} is not one of {rule}"
        elif keyword == "pattern":
            if isinstance(value, str) and not re.search(rule, value):
                yield f"{where}: {value!r} does not match {rule}"
        elif keyword == "required":
            if isinstance(value, dict):
                yield from (f"{where}: '{name}' is missing" for name in rule if name not in value)
        elif keyword == "properties":
            if isinstance(value, dict):
                for name in sorted(rule.keys() & value.keys()):
                    yield from violations(value[name], rule[name], f"{where}.{name}")
        elif keyword == "additionalProperties":
            if isinstance(value, dict):
                for name in sorted(value.keys() - schema.get("properties", {}).keys()):
                    if rule is False:
                        yield f"{where}: '{name}' is not allowed"
                    else:
                        yield from violations(value[name], rule, f"{where}.{name}")
        elif keyword == "items":
            if isinstance(value, list):
                for index, item in enumerate(value):
                    yield from violations(item, rule, f"{where}[{index}]")
        elif keyword == "minItems":
            if isinstance(value, list) and len(value) < rule:
                yield f"{where}: has fewer than {rule} items"
        elif keyword == "maxItems":
            if isinstance(value, list) and len(value) > rule:
                yield f"{where}: has more than {rule} items"
        elif keyword == "oneOf":
            results = [list(violations(value, option, where)) for option in rule]
            if sum(not result for result in results) != 1:
                yield f"{where}: does not match exactly one variant: {results}"
        else:
            # A rule that this script does not know would pass unnoticed.
            raise NotImplementedError(f"schema keyword '{keyword}'")


def main():
    schema = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
    if len(sys.argv) < 3:
        sys.exit("expected a schema and at least one manifest")

    failed = False
    for path in sys.argv[2:]:
        manifest = json.loads(Path(path).read_text(encoding="utf-8"))
        errors = list(violations(manifest, schema))
        if not manifest.get("sources") or not manifest.get("artifacts"):
            errors.append("the manifest has no source or no artifact")

        # A strict reader rejects unknown fields. Keep that rule in the schema.
        if not errors and not list(violations({**manifest, "unknown": 1}, schema)):
            errors.append("the schema accepts an unknown field")
        for error in errors:
            print(f"{path}: {error}", file=sys.stderr)
        failed = failed or bool(errors)
    sys.exit(failed)


if __name__ == "__main__":
    main()
