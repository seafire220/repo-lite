"""Tests for sending a character to the device (send_to_device.py), against a stand-in device on this computer
that keeps the settings page's rules: the X-Companion header, a login, the session cookie, and a character file
it checks. (The real thing, the core's web.cpp, is checked the same way in tests/test_web.cpp, and by sending to
lite-host serve.)"""
import http.server
import json
import os
import sys
import threading
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import send_to_device as S  # noqa: E402


class StandInDevice(http.server.BaseHTTPRequestHandler):
    password = "a long password"
    received = []

    def log_message(self, *args):
        pass

    def reply(self, status, body, cookie=None):
        data = body.encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json" if body.startswith("{") else "text/plain")
        self.send_header("Content-Length", str(len(data)))
        if cookie:
            self.send_header("Set-Cookie", "companion_session=%s; HttpOnly; SameSite=Strict; Path=/" % cookie)
        self.end_headers()
        self.wfile.write(data)

    def do_POST(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        if self.headers.get("X-Companion") != "1":
            return self.reply(403, "missing X-Companion header")
        if self.path == "/api/login":
            if json.loads(body).get("password") != self.password:
                return self.reply(401, "wrong password")
            return self.reply(200, '{"ok": true}', cookie="token123")
        if self.path == "/api/characters?replace=1":
            if self.headers.get("Cookie") != "companion_session=token123":
                return self.reply(401, "please log in")
            if not body.startswith(b"PK"):
                return self.reply(400, "this is not a character file")
            StandInDevice.received.append(body)
            return self.reply(200, '{"id": "pip"}')
        return self.reply(404, "not found")


class SendTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), StandInDevice)
        cls.address = "127.0.0.1:%d" % cls.server.server_address[1]
        threading.Thread(target=cls.server.serve_forever, daemon=True).start()

    @classmethod
    def tearDownClass(cls):
        cls.server.shutdown()

    def test_it_logs_in_and_sends_the_character(self):
        StandInDevice.received.clear()
        self.assertEqual(S.send(b"PK\x03\x04 a character", self.address, "a long password"), "pip")
        self.assertEqual(StandInDevice.received, [b"PK\x03\x04 a character"])

    def test_a_wrong_password_is_said_as_character_studio_says_it(self):
        with self.assertRaisesRegex(S.SendError, "^the device did not accept that password$"):
            S.send(b"PK", self.address, "not it")

    def test_a_file_the_device_refuses_says_why(self):
        with self.assertRaisesRegex(S.SendError, "^the device refused the character: this is not a character file$"):
            S.send(b"not a zip", self.address, "a long password")

    def test_a_wrong_address_is_refused_before_anything_is_sent(self):
        for wrong in ("", "http://192.168.1.20", "a b", "-bad.local"):
            with self.assertRaisesRegex(S.SendError, "looks wrong"):
                S.send(b"PK", wrong, "a long password")

    def test_no_device_there(self):
        with self.assertRaisesRegex(S.SendError, "^could not reach the device at 127.0.0.1:9 "):
            S.send(b"PK", "127.0.0.1:9", "a long password", timeout=5)


if __name__ == "__main__":
    unittest.main()
