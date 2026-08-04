import importlib.util
import pathlib
import unittest

MODULE_PATH = pathlib.Path(__file__).parents[2] / "tools" / "handbrakectl.py"
SPEC = importlib.util.spec_from_file_location("handbrakectl", MODULE_PATH)
ctl = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(ctl)


class ProtocolTests(unittest.TestCase):
    def test_settings_round_trip(self):
        original = dict(zip(ctl.FIELDS, range(1, len(ctl.FIELDS) + 1)))
        self.assertEqual(ctl.unpack_settings(ctl.pack_settings(original)), original)

    def test_settings_wire_size(self):
        self.assertEqual(24, __import__("struct").calcsize(ctl.CAL_FORMAT))

    def test_numeric_options_accept_hex(self):
        args = ctl.build_parser().parse_args(["--pid", "0x4846", "status"])
        self.assertEqual(0x4846, args.pid)


if __name__ == "__main__":
    unittest.main()
