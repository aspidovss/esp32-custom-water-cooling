"""Run from the repository root with python -m unittest discover -s tests."""
import hmac
import unittest
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
from cryptography.exceptions import InvalidTag
from cwc_wifi import provision, encode_profile


class Receiver:
    def __init__(self):
        self.payload = bytearray()

    async def start_notify(self, _, cb):
        self.notify = lambda data: cb(None, bytes(data))

    async def write_gatt_char(self, _, data, response):
        assert response and len(data) <= 20
        if data == bytes([0xb0]):
            self.notify(bytes([0xb0])+bytes(range(12)))
        elif data[0] == 0xb1:
            assert data[1] == len(self.payload)
            self.payload.extend(data[2:])
            self.notify([0xb3, 0, len(self.payload)])
        elif data == bytes([0xb2]):
            cipher = AESGCM(hmac.digest(b"0123456789abcdef", bytes(self.payload[:16]), "sha256"))
            try:
                self.plain = cipher.decrypt(bytes(range(12)), bytes(self.payload[16:]), b"CWC-WIFI-1")
            except InvalidTag:
                self.notify([0xb3, 3, 0])
                return
            self.notify([0xb3, 1, 0])
            self.notify([0xb3, 5, self.plain[0], 192, 168, 0, 10])


class WifiTest(unittest.IsolatedAsyncioTestCase):
    async def test_boundaries(self):
        for ssid, password in [("Я"*16,"a"*63), ("x",""), ("Дом", "12345678")]:
            client = Receiver()
            ip = await provision(client, b"0123456789abcdef", ssid, password, 2)
            self.assertEqual(ip, "192.168.0.10")
            self.assertEqual(client.plain, bytes([2,len(ssid.encode())])+ssid.encode()+password.encode())
            self.assertLessEqual(len(client.payload),129)

    async def test_wrong_key(self):
        with self.assertRaisesRegex(RuntimeError, "BLE key"):
            await provision(Receiver(), b"0123456789abcde0", "Home", "12345678", 1)

    def test_bad_inputs(self):
        for ssid, password in [("", ""), ("x"*33,""), ("x","abc"), ("x","a"*64)]:
            with self.assertRaises(ValueError):
                encode_profile(bytes(16), bytes(12), ssid, password, 2)
