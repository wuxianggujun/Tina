import struct
import unittest

import check_bc7_texture_gpu as gate


class Bc7ReferenceTest(unittest.TestCase):
    def test_mode5_frozen_zero_block(self):
        pixels, mode, rotation = gate.decode_block(bytes.fromhex("20000000000000000000000000000000"))
        self.assertEqual((mode, rotation), (5, 0))
        self.assertEqual(pixels, [(0, 0, 0, 0)] * 16)

    def test_mode5_frozen_white_block(self):
        pixels, _, _ = gate.decode_block(bytes.fromhex("20ffffffffffffff0300000000000000"))
        self.assertEqual(pixels, [(255, 255, 255, 255)] * 16)

    def test_mode5_frozen_alpha_rotations(self):
        for first_byte, channel in ((0x60, 0), (0xA0, 1), (0xE0, 2)):
            with self.subTest(channel=channel):
                block = bytearray.fromhex("200000000000fcff0300000000000000")
                block[0] = first_byte
                expected = [0, 0, 0, 0]
                expected[channel] = 255
                pixels, mode, rotation = gate.decode_block(block)
                self.assertEqual((mode, rotation), (5, channel + 1))
                self.assertEqual(pixels, [tuple(expected)] * 16)

    def test_mode6_frozen_zero_block(self):
        self.assertEqual(gate.decode_block(bytes.fromhex("40000000000000000000000000000000"))[0], [(0, 0, 0, 0)] * 16)

    def test_mode6_frozen_white_block(self):
        self.assertEqual(gate.decode_block(bytes.fromhex("c0ffffffffffffff0100000000000000"))[0], [(255, 255, 255, 255)] * 16)

    def test_mode6_frozen_endpoint_pbits(self):
        self.assertEqual(gate.decode_block(bytes.fromhex("40000000000000800100000000000000"))[0], [(1, 1, 1, 1)] * 16)

    def test_known_weights(self):
        self.assertEqual(gate.WEIGHTS_2, (0, 21, 43, 64))
        self.assertEqual(gate.WEIGHTS_4, (0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64))

    def test_authored_fields_match_decoder(self):
        for mode in (5, 6):
            for variant in range(4):
                for salt in (0, 1, 7, 21):
                    with self.subTest(mode=mode, variant=variant, salt=salt):
                        block, expected = gate.make_block(mode, variant, salt)
                        decoded, actual_mode, rotation = gate.decode_block(block)
                        self.assertEqual((actual_mode, rotation), (mode, variant if mode == 5 else 0))
                        self.assertEqual(decoded, expected)
                        self.assertGreater(len(set(decoded)), 2)

    def test_invalid_block_and_unsupported_modes(self):
        for block in (b"", bytes(15), bytes(17), bytes(16), bytes.fromhex("80000000000000000000000000000000"),
                      bytes.fromhex("01000000000000000000000000000000")):
            with self.subTest(block=block.hex()):
                with self.assertRaises(ValueError):
                    gate.decode_block(block)

    def test_invalid_fixture_fields(self):
        for mode, variant in ((4, 0), (7, 0), (5, -1), (6, 4)):
            with self.assertRaises(ValueError):
                gate.make_block(mode, variant)

    def test_level_extent_byte_count_and_edge_crop(self):
        first, first_pixels = gate.make_block(5, 0)
        second, second_pixels = gate.make_block(6, 3)
        decoded, modes, rotations = gate.decode_level(first + second, 5, 3)
        self.assertEqual((modes, rotations), ({5, 6}, {0}))
        for y in range(3):
            self.assertEqual(decoded[y * 5:y * 5 + 5], first_pixels[y * 4:y * 4 + 4] + [second_pixels[y * 4]])
        for width, height, data in ((0, 4, first), (4, -1, first), (5, 3, first), (4, 4, first + second)):
            with self.assertRaises(ValueError):
                gate.decode_level(data, width, height)

    def test_payload_full_chain_and_independent_tail(self):
        payload, expected = gate.make_payload(12, 8, [(5, 0), (6, 3)], True)
        levels, modes, rotations = gate.decode_payload(payload)
        self.assertEqual(levels, expected)
        self.assertEqual([level[:2] for level in levels], [(12, 8), (6, 4), (3, 2), (1, 1)])
        self.assertEqual([struct.unpack_from("<II", payload, 32 + 8 * i) for i in range(4)],
                         [(64, 96), (160, 32), (192, 16), (208, 16)])
        self.assertEqual((modes, rotations), ([5, 6], [0]))
        self.assertNotEqual(levels[0][2][0], levels[-1][2][0])

    def test_all_matrix_payloads(self):
        self.assertEqual(len(gate.fixtures()), 12)
        for name, width, height, specs in gate.fixtures():
            for mips in (False, True):
                with self.subTest(name=name, mips=mips):
                    payload, expected = gate.make_payload(width, height, specs, mips)
                    self.assertEqual(gate.decode_payload(payload)[0], expected)

    def test_payload_rejects_malformed_header_table_and_block(self):
        payload, _ = gate.make_payload(4, 4, [(5, 0)], False)
        broken = [b"", payload[:39], payload[:-1], payload + b"x"]
        for offset, value in ((0, 3), (6, 1), (8, 2), (9, 2), (10, 1), (12, 2), (14, 1), (15, 1),
                              (16, 0), (20, 1), (32, 41), (36, 15), (40, 0)):
            altered = bytearray(payload)
            altered[offset] = value
            broken.append(altered)
        for data in broken:
            with self.subTest(payload=bytes(data).hex()):
                with self.assertRaises(ValueError):
                    gate.decode_payload(data)

    def test_identity_requires_requested_backend_build_and_release(self):
        report = {"api": "d3d11", "sdkVersion": "0.6.0", "sdkBuildId": "expected", "sdkConfiguration": "Release"}
        self.assertEqual(gate.check_identity(report, "d3d11", "expected")["sdkBuildId"], "expected")
        for key, value in (("api", "d3d12"), ("sdkVersion", "0.5.0"), ("sdkBuildId", "other"),
                           ("sdkConfiguration", "Debug")):
            with self.subTest(key=key):
                with self.assertRaises(ValueError):
                    gate.check_identity(dict(report, **{key: value}), "d3d11", "expected")


if __name__ == "__main__":
    unittest.main()
