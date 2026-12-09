"""Manifest-level regression tests for the author SDK's p4mod.py validator."""
import copy
import sys
from pathlib import Path
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "sdk" / "tools"))
import p4mod  # noqa: E402


def content_manifest(dependencies=None):
    manifest = {
        "schema": 1,
        "id": "example.feature",
        "version": "1.0.0",
        "kind": "content",
        "name": "Example feature",
        "author": "Tests",
        "description": "Manifest validation fixture",
        "supports": ["*"],
    }
    if dependencies is not None:
        manifest["dependencies"] = dependencies
    return manifest


class DependencyManifestTests(unittest.TestCase):
    def test_dependency_field_is_optional(self):
        p4mod.validate_manifest(content_manifest())

    def test_accepts_minimum_and_relative_order(self):
        manifest = content_manifest([
            {"id": "example.base", "min_version": "1.2.0"},
            {"id": "example.ui", "min_version": "2.0.1", "load_order": "before"},
        ])
        p4mod.validate_manifest(manifest)

    def test_accepts_after_order(self):
        p4mod.validate_manifest(content_manifest([
            {"id": "example.base", "min_version": "0.0.1", "load_order": "after"},
        ]))

    def test_rejects_non_array_or_too_many_dependencies(self):
        for value in ({}, "example.base", [
            {"id": f"dep{i}", "min_version": "1.0.0"} for i in range(129)
        ]):
            with self.subTest(value_type=type(value).__name__):
                manifest = content_manifest()
                manifest["dependencies"] = value
                with self.assertRaises(ValueError):
                    p4mod.validate_manifest(manifest)

    def test_rejects_missing_or_invalid_dependency_fields(self):
        invalid = [
            None,
            {},
            {"id": "example.base"},
            {"min_version": "1.0.0"},
            {"id": "example.base", "min_version": "01.0.0"},
            {"id": "example.base", "min_version": "4294967296.0.0"},
            {"id": "example.base", "min_version": "1.0.0", "load_order": "middle"},
        ]
        for item in invalid:
            with self.subTest(item=item):
                with self.assertRaises(ValueError):
                    p4mod.validate_manifest(content_manifest([item]))

    def test_rejects_self_duplicate_and_unsafe_ids(self):
        cases = [
            [{"id": "example.feature", "min_version": "1.0.0"}],
            [
                {"id": "example.base", "min_version": "1.0.0"},
                {"id": "example.base", "min_version": "2.0.0"},
            ],
            [{"id": "example..base", "min_version": "1.0.0"}],
            [{"id": "example.base.", "min_version": "1.0.0"}],
            [{"id": "../base", "min_version": "1.0.0"}],
        ]
        for dependencies in cases:
            with self.subTest(dependencies=dependencies):
                with self.assertRaises(ValueError):
                    p4mod.validate_manifest(content_manifest(copy.deepcopy(dependencies)))


if __name__ == "__main__":
    unittest.main()
