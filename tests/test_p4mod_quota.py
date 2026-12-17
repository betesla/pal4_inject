"""Quota and media-path regression tests shared by p4mod.py and the host."""
import re
import sys
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "sdk" / "tools"))
import p4mod  # noqa: E402


class MediaPathTests(unittest.TestCase):
    def test_media_paths_count_as_media(self):
        for path in (
            "gamedata/video/END1.bik",
            "gamedata/video/1A.BIK",
            "gamedata/PALSound/40858.mp3",
            "gamedata/PALSound/40858.wav",
            "gamedata/PALSound/sub/40858.WAV",
            "gamedata/VideoA.cpk",
        ):
            with self.subTest(path=path):
                self.assertTrue(p4mod.is_media_path(path))

    def test_other_paths_do_not_get_the_media_quota(self):
        for path in (
            "bin/videos/1a.mp4",
            "bin/videos/evil.dll",
            "bin/avcodec-61.dll",
            "gamedata/PALSound/40858.ogg",
            "gamedata/video/sub/END1.bik",
            "gamedata/video/END1.mp4",
            "gamedata/video/END1.bik.exe",
        ):
            with self.subTest(path=path):
                self.assertFalse(p4mod.is_media_path(path))


class QuotaConstantsTests(unittest.TestCase):
    def test_limits(self):
        self.assertEqual(p4mod.MAX_PAYLOAD, 512 * 1024 * 1024)
        self.assertEqual(p4mod.MAX_MEDIA, 8 * 1024 * 1024 * 1024)
        self.assertEqual(p4mod.MAX_PACKAGE, p4mod.MAX_MEDIA + p4mod.MAX_PAYLOAD + 64 * 1024 * 1024)

    def test_host_constants_and_pattern_match_sdk(self):
        source = (ROOT / "src" / "mods" / "store.cpp").read_text(encoding="utf-8")
        match = re.search(r'kMediaPattern\[\] =\s*LR"RE\((.*?)\)RE";', source, re.S)
        self.assertIsNotNone(match, "kMediaPattern missing from store.cpp")
        # Python spells the absolute end anchor \Z, .NET uses \z.
        self.assertEqual(match.group(1).replace(r"\z", r"\Z"), p4mod.MEDIA_RE.pattern)
        payload = re.search(r"kMaxPayload = (\d+)ULL \* 1024 \* 1024;", source)
        media = re.search(r"kMaxMedia = (\d+)ULL \* 1024 \* 1024 \* 1024;", source)
        package = re.search(r"kMaxPackage = kMaxExpanded \+ (\d+)ULL \* 1024 \* 1024;", source)
        self.assertIsNotNone(payload, "kMaxPayload missing from store.cpp")
        self.assertIsNotNone(media, "kMaxMedia missing from store.cpp")
        self.assertIsNotNone(package, "kMaxPackage missing from store.cpp")
        self.assertEqual(int(payload.group(1)) * 1024 * 1024, p4mod.MAX_PAYLOAD)
        self.assertEqual(int(media.group(1)) * 1024 * 1024 * 1024, p4mod.MAX_MEDIA)
        self.assertEqual(int(package.group(1)) * 1024 * 1024,
                         p4mod.MAX_PACKAGE - p4mod.MAX_MEDIA - p4mod.MAX_PAYLOAD)
        self.assertIn("kMaxExpanded = kMaxMedia + kMaxPayload;", source)


if __name__ == "__main__":
    unittest.main()
