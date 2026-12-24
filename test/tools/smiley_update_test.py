"""验证表情配置再生成不会把正常汉字恢复为表情映射。"""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET


class SmileyUpdateTest(unittest.TestCase):
    def test_default_regeneration_preserves_text_and_actual_emoji(self):
        source = Path(__file__).resolve().parents[2] / "smileys"
        with tempfile.TemporaryDirectory(prefix="qtox-smiley-test-") as name:
            root = Path(name)
            for filename in ("update_smileys.py", "blocked_smileys.json"):
                shutil.copy2(source / filename, root / filename)
            pack = root / "EmojiOne"
            pack.mkdir()
            for code in ("3297", "3299"):
                (pack / (code + ".svg")).write_text("<svg/>", encoding="utf-8")
            (pack / "emoticons.xml").write_text(
                '<messaging-emoticon-map><emoticon file="3297"><string>祝</string>'
                '<string>㊗</string></emoticon><emoticon file="3299"><string>秘</string>'
                '<string>㊙</string></emoticon></messaging-emoticon-map>', encoding="utf-8")
            subprocess.run([sys.executable, "-X", "utf8", "update_smileys.py", "EmojiOne"],
                           cwd=root, check=True, capture_output=True)
            strings = [entry.text for entry in ET.parse(pack / "emoticons.xml").iter("string")]
            self.assertNotIn("祝", strings)
            self.assertNotIn("秘", strings)
            self.assertIn("㊗", strings)
            self.assertIn("㊙", strings)


if __name__ == "__main__":
    unittest.main()
