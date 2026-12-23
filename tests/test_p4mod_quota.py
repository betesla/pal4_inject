"""Regression tests for the unified host and SDK expanded-size budget."""
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "sdk" / "tools"))
import p4mod

class QuotaTests(unittest.TestCase):
    def test_limits_match_host(self):
        self.assertEqual(p4mod.MAX_EXPANDED, 8 * 1024**3 + 512 * 1024**2)
        self.assertEqual(p4mod.MAX_PACKAGE, p4mod.MAX_EXPANDED + 64 * 1024**2)
        source = (ROOT / "src/mods/store.cpp").read_text(encoding="utf-8")
        self.assertIn("kMaxExpanded = 8704ULL * 1024 * 1024;", source)
        self.assertIn("$total -gt ($ExpandedLimit - $entry.Length)", source)
        self.assertNotIn("$isMedia", source)
        self.assertNotIn("$mediaTotal", source)

    def test_mixed_resources_share_one_budget(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "gamedata").mkdir()
            (root / "gamedata" / "ordinary.bin").write_bytes(b"a" * 8)
            (root / "gamedata" / "video.cpk").write_bytes(b"b" * 8)
            with patch.object(p4mod, "MAX_EXPANDED", 16):
                self.assertEqual(len(p4mod.collect_payload(root, "content")), 2)
            with patch.object(p4mod, "MAX_EXPANDED", 15):
                with self.assertRaises(ValueError):
                    p4mod.collect_payload(root, "content")

if __name__ == "__main__":
    unittest.main()
