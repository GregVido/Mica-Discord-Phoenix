import json
from pathlib import Path
from queue import Queue
import sys
from threading import Event
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import launch_phoenix_mica as mica


class RendererTests(unittest.TestCase):
    def test_hdr_palette_does_not_require_a_transparent_composition_target(self):
        events = Queue()
        events.put("GPUI HWND=0000000000012345")
        events.put("PALETTE READY 10 edits")
        self.assertEqual(mica.wait_for_render(events, Event(), opaque=True), 0x12345)

    def test_translucent_palette_requires_a_transparent_composition_target(self):
        events = Queue()
        events.put("GPUI HWND=0000000000012345")
        events.put("PALETTE READY 10 edits")
        events.put(None)
        with self.assertRaises(RuntimeError):
            mica.wait_for_render(events, Event())

    def test_persisted_winui_profile_keeps_colors_and_opacity(self):
        data = '{"areas":{"Chat":{"color":"#d19165","opacity":52}},"backdrop":"mica-alt","hdr":"auto"}'
        settings = mica.normalize(json.loads(data))
        self.assertEqual(settings["backdrop"], "mica-alt")
        self.assertEqual(settings["areas"]["Chat"], {"color": "#D19165", "opacity": 52})


if __name__ == "__main__":
    unittest.main()
