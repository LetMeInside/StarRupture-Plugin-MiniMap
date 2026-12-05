"""Generate a checked UE 5.6.1 UnifiedError header overlay for MiniMap."""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import sys
from pathlib import Path


EXPECTED_HEADER_SHA256 = "EE0708E6C69ADDC8C1AC3702D15AF7F596D77CA49DF30722FBA59CF617D10917"
EXPECTED_VERSION = (5, 6, 1)
EXPECTED_ABSTRACT_TYPES = (
    "FRefCountedErrorDetails",
    "FDynamicErrorDetails",
    "FStaticErrorDetails",
)


def validate_engine_version(unreal_root: Path) -> None:
    """Reject UE source trees other than the pinned 5.6.1 version."""
    version_path = unreal_root / "Engine" / "Build" / "Build.version"
    version = json.loads(version_path.read_text(encoding="utf-8-sig"))
    actual = (
        version.get("MajorVersion"),
        version.get("MinorVersion"),
        version.get("PatchVersion"),
    )
    if actual != EXPECTED_VERSION:
        raise ValueError(f"Expected UE 5.6.1 Build.version, found {actual!r}")


def make_overlay(unreal_root: Path, output_path: Path) -> None:
    """Copy the pinned header and make only its three IDs declaration-only."""
    validate_engine_version(unreal_root)
    source_path = (
        unreal_root
        / "Engine"
        / "Source"
        / "Runtime"
        / "Core"
        / "Public"
        / "Experimental"
        / "UnifiedError"
        / "UnifiedError.h"
    )
    source_bytes = source_path.read_bytes()
    if hashlib.sha256(source_bytes).hexdigest().upper() != EXPECTED_HEADER_SHA256:
        raise ValueError(
            "UnifiedError.h differs from the verified UE 5.6.1 declaration; "
            "review the macro and type usages before updating this generator"
        )

    source = source_bytes.decode("utf-8-sig")
    registration = (
        "\tinline static const uint32 StaticDetailsTypeId = "
        "UE::UnifiedError::FErrorDetailsRegistry::Get().RegisterDetails("
        'ANSITEXTVIEW(#DetailsNamespace "::" #TypeName), nullptr);\\'
    )
    declaration = "\tstatic const uint32 StaticDetailsTypeId;\\"
    if source.count(registration) != 1:
        raise ValueError(
            "Expected exactly one abstract-detail registration initializer in "
            f"UnifiedError.h, found {source.count(registration)}"
        )

    invocations = re.findall(
        r"DECLARE_FERROR_DETAILS_ABSTRACT\s*\(\s*UnifiedError\s*,\s*(\w+)\s*\)",
        source,
    )
    if tuple(invocations) != EXPECTED_ABSTRACT_TYPES:
        raise ValueError(
            "UnifiedError abstract type declarations changed: "
            f"expected {EXPECTED_ABSTRACT_TYPES!r}, found {tuple(invocations)!r}"
        )

    generated = source.replace(registration, declaration, 1)
    if generated.count(declaration) != 1:
        raise ValueError("Generated UnifiedError declaration overlay failed validation")
    if "FErrorDetailsRegistry::Get().RegisterDetails" not in generated:
        raise ValueError("The original non-abstract registration macro was unexpectedly changed")

    output_path.parent.mkdir(parents=True, exist_ok=True)
    generated_bytes = generated.encode("utf-8")
    try:
        existing_bytes = output_path.read_bytes()
    except FileNotFoundError:
        existing_bytes = None
    changed = existing_bytes != generated_bytes
    if changed:
        output_path.write_bytes(generated_bytes)
    action = "Generated" if changed else "Verified current"
    print(f"{action} checked UE 5.6.1 UnifiedError declaration overlay (3 type IDs).")


def main() -> int:
    """Generate the temporary overlay consumed by the renderer translation unit."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--unreal-root", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    arguments = parser.parse_args()
    try:
        make_overlay(arguments.unreal_root.resolve(), arguments.output.resolve())
    except (OSError, ValueError, json.JSONDecodeError) as error:
        print(f"UnifiedError compatibility generation failed: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
