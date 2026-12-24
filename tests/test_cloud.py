"""Offline protocol tests. Only synthetic frames and private Unix sockets are used."""
from email.message import Message
import http.client
import os
from pathlib import Path
import runpy
import socket
import ssl
import stat
import struct
import tempfile
import unittest
from unittest.mock import MagicMock, Mock, patch


relay = runpy.run_path(str(Path(__file__).resolve().parents[1] / "tools/souxin-cloud"))
request_body = relay["request_body"]
decode_packet = relay["decode_packet"]
PINYIN = b"\x10\x00\x05\x00\x00\x00\x00\x01\x06pinyin\x1b"


def record(word, ends=(3, 6), kind=1, ids=(10, 20)):
    def field(data):
        return struct.pack("<H", len(data)) + data

    return (field(word.encode("utf-16-le")) + field(struct.pack(f"<{len(ids)}H", *ids)) +
            field(struct.pack(f"<{len(ends)}H", *ends)) + bytes([kind]))


def frame(*records, version=5, tail=b""):
    body = b"".join(records) + tail
    return struct.pack("<HB15xH", len(body) + 18, version, len(records)) + body


class PacketTests(unittest.TestCase):
    def test_request_is_only_one_lowercase_spelling(self):
        self.assertEqual(request_body(b"pinyin"), PINYIN)
        self.assertEqual(request_body(b"a" * 64),
                         b"J\x00\x05\x00\x00\x00\x00\x01@" + b"a" * 64 + b"\x0e")
        for code in (b"", b"nihao", b"a" * 65, b"PinYin", b"pin'yin", b"name@host",
                     b"pinyin\n", b"pinyin\ttext", b"123456", b"pinyin\x00"):
            with self.subTest(code=code), self.assertRaises(ValueError):
                request_body(code)

    def test_only_complete_unique_candidates_in_wire_order(self):
        packet = frame(
            record("拼音", (3, 5)), record("拼音", (0, 6)), record("拼音", (6, 6)),
            record("拼音", (3, 7)), record("拼音", ids=(1,)), record("拼音库"),
            record("广告", kind=3), record("测A"), record("测\t"), record("测\n"),
        )
        self.assertEqual(decode_packet(packet, 6), [])
        self.assertEqual(decode_packet(frame(), 6), [])
        packet = frame(record("拼音"), record("拼音", kind=2), record("频音", kind=2),
                       record("𠀀音"), record("品音"))
        self.assertEqual(decode_packet(packet, 6), ["拼音", "频音", "𠀀音"])

    def test_corruption_rejects_entire_frame_even_after_three_good_records(self):
        valid = [record("拼音"), record("频音"), record("品音")]
        bad = [b"", frame()[:-1], frame(version=4), frame(*valid)[:-1],
               frame(*valid, tail=b"x"), frame(*([valid[0]] * 33)),
               frame(record("词" * 8200))]
        for truncated in (b"\x02", b"\x03\x00abc", b"\xfe\xff",
                          b"\x02\x00\x00\xd8", valid[0][:-1]):
            bad.append(frame(*valid, truncated))
        for i, packet in enumerate(bad):
            with self.subTest(case=i), self.assertRaises(ValueError):
                decode_packet(packet, 6)


class ProviderTests(unittest.TestCase):
    def setUp(self):
        def replace(target):
            p = patch(target)
            self.addCleanup(p.stop)
            return p.start()

        replace("socket.create_connection").side_effect = AssertionError("network forbidden")
        self.trust = replace("ssl.SSLContext.load_default_certs")
        self.https = replace("http.client.HTTPSConnection")
        self.clock = replace("time.monotonic")
        self.clock.return_value = 5
        self.provider = relay["Sogou"]()
        self.conn = self.https.return_value
        headers = Message()
        headers["Content-Type"] = "application/octet-stream"
        self.response = MagicMock(status=200, headers=headers)
        self.response.read.return_value = frame(record("拼音"), record("品音"))
        self.conn.getresponse.return_value.__enter__.return_value = self.response

    def test_verified_origin_no_account_cookie_or_device_fields(self):
        self.trust.assert_called_once()
        args, kwargs = self.https.call_args
        self.assertEqual(args, ("shouji.sogou.com",))
        self.assertTrue(kwargs["context"].check_hostname)
        self.assertEqual(kwargs["context"].verify_mode, ssl.CERT_REQUIRED)
        self.assertTrue(0 < kwargs["timeout"] <= 1)
        self.assertEqual(self.provider.query(b"pinyin"), ["拼音", "品音"])
        self.conn.request.assert_called_once_with("POST", "/web_ime/mobile.php", PINYIN, {
            "Content-Type": "application/x-www-form-urlencoded",
            "User-Agent": "Souxin/0.1.0",
        })
        self.response.read.assert_called_once_with(relay["LIMIT"] + 1)

    def test_redirect_rejected_and_retry_is_rate_limited(self):
        self.response.status = 302
        self.response.headers["Location"] = "https://other.invalid/"
        with self.assertRaises(ValueError):
            self.provider.query(b"pinyin")
        self.response.read.assert_not_called()
        self.conn.close.assert_called_once()
        self.response.status = 200
        self.clock.return_value = 6.9
        self.assertEqual(self.provider.query(b"pinyin"), [])
        self.https.assert_called_once()
        self.conn.request.assert_called_once()
        self.clock.return_value = 7.1
        self.assertEqual(self.provider.query(b"pinyin"), ["拼音", "品音"])

    def test_no_plaintext_fallback_on_certificate_failure(self):
        self.conn.request.side_effect = ssl.SSLCertVerificationError("untrusted")
        with patch("http.client.HTTPConnection") as fallback:
            with self.assertRaises(ssl.SSLCertVerificationError):
                self.provider.query(b"pinyin")
            fallback.assert_not_called()
        self.conn.getresponse.assert_not_called()
        self.conn.close.assert_called_once()

    def test_html_is_not_a_candidate_packet(self):
        self.response.headers.replace_header("Content-Type", "text/html")
        with self.assertRaises(ValueError):
            self.provider.query(b"pinyin")
        self.response.read.assert_not_called()


class LocalSocketTests(unittest.TestCase):
    def setUp(self):
        self.provider = Mock()
        self.provider.query.return_value = ["拼音", "频音", "品音"]

    def exchange(self, line=b"pinyin\n", cancelled=False):
        client, server = socket.socketpair()
        with client, server:
            client.settimeout(1)
            client.sendall(line)
            if cancelled:
                client.shutdown(socket.SHUT_WR)
            relay["serve_one"](server, self.provider)
            server.shutdown(socket.SHUT_WR)
            return client.recv(1024)

    def test_tab_separated_reply_and_empty_fallback(self):
        self.assertEqual(self.exchange(), "拼音\t频音\t品音\n".encode())
        self.provider.query.assert_called_once_with(b"pinyin")
        self.provider.query.return_value = []
        self.assertEqual(self.exchange(), b"\n")
        for error in (ValueError, TimeoutError, http.client.HTTPException):
            self.provider.query.side_effect = error
            self.assertEqual(self.exchange(), b"\n")

    def test_stale_invalid_and_wrong_uid_requests_never_reach_provider(self):
        self.assertEqual(self.exchange(cancelled=True), b"")
        for line in (b"pinyin\nnext\n", b"pinyin\tcontext\n", b"a" * 65 + b"\n"):
            self.assertEqual(self.exchange(line), b"")
        with patch("os.geteuid", return_value=os.geteuid() + 1):
            self.assertEqual(self.exchange(), b"")
        self.provider.query.assert_not_called()

    def test_private_runtime_directory_and_socket_cleanup(self):
        with tempfile.TemporaryDirectory() as tmp, patch.dict(
                os.environ, XDG_RUNTIME_DIR=tmp, LISTEN_PID=""):
            path = Path(tmp) / "souxin-sogou.sock"
            with relay["listener"]():
                self.assertTrue(path.is_socket())
                self.assertEqual(stat.S_IMODE(path.stat().st_mode), 0o600)
            self.assertFalse(path.exists())
            os.chmod(tmp, 0o755)
            with self.assertRaises(ValueError), relay["listener"]():
                self.fail("accepted a shared runtime directory")


if __name__ == "__main__":
    unittest.main()
