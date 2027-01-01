"""Negative controls for the browser validation run, without a web engine."""
import http.client
import json
import unittest
from unittest.mock import patch
from urllib.parse import urlsplit

import paint
import webcheck


class ReportTests(unittest.TestCase):
    def test_report(self):
        passed = dict.fromkeys(webcheck.CHECKS, True)
        webcheck.validate(passed)
        for report in [None, {}, {**passed, 'extra': True}, {**passed, 'grid': 'true'},
                       {**passed, 'history': 1}, {**passed, 'worker': False}]:
            with self.subTest(report=report), self.assertRaises(ValueError):
                webcheck.validate(report)

    def test_form_receipt(self):
        def visit(url):
            connection = http.client.HTTPConnection(urlsplit(url).netloc, timeout=5)
            try:
                fields = 'item=caf%C3%A9+%26+tea&extra=milk'
                order = fields + '&submit=send'
                for body in (fields, order + '&ignore=', order + '&extra=milk', order.replace('%26', '&')):
                    connection.request('POST', '/order', body)
                    with connection.getresponse() as response:
                        self.assertEqual(response.status, 400, body)
                        self.assertNotIn(b'Order received', response.read())
                connection.request('POST', '/order', order)
                with connection.getresponse() as response:
                    self.assertEqual(response.status, 200)
                    self.assertIn(b'Order received', response.read())
                connection.request('POST', '/report', json.dumps(dict.fromkeys(webcheck.CHECKS, True)))
                with connection.getresponse() as response:
                    self.assertEqual(response.read(), b'OK')
            finally:
                connection.close()

        webcheck.run(visit, timeout=5)

    def test_file_upload(self):
        def visit(url):
            connection = http.client.HTTPConnection(urlsplit(url).netloc, timeout=5)
            try:
                note = b'--batch\r\nContent-Disposition: form-data; name="note"\r\n\r\n'
                photo = (b'--batch\r\nContent-Disposition: form-data; name="photo"; filename="tile.bin"\r\n'
                         b'Content-Type: application/octet-stream\r\n\r\n\x00\xffA\r\n--batch--\r\n')
                first, second = note + b'first\r\n', note + b'second\r\n'
                headers = {'Content-Type': 'multipart/form-data; boundary=batch'}
                for body in (first + photo, second + first + photo, first + second + photo.replace(b'\xff', b'?')):
                    connection.request('POST', '/upload', body, headers)
                    with connection.getresponse() as response:
                        self.assertEqual(response.status, 400)
                connection.request('POST', '/upload', first + second + photo, headers)
                with connection.getresponse() as response:
                    self.assertEqual(response.status, 200)
                    self.assertEqual(response.read(), b'OK')
                connection.request('POST', '/report', json.dumps(dict.fromkeys(webcheck.CHECKS, True)))
                self.assertEqual(connection.getresponse().status, 200)
            finally:
                connection.close()

        webcheck.run(visit, timeout=5)

    def test_failed_page(self):
        def visit(url):
            connection = http.client.HTTPConnection(urlsplit(url).netloc, timeout=5)
            try:
                report = dict.fromkeys(webcheck.CHECKS, True)
                report['canvas'] = 'wrong pixel'
                connection.request('POST', '/report', json.dumps(report))
                self.assertEqual(connection.getresponse().status, 200)
            finally:
                connection.close()

        with self.assertRaisesRegex(ValueError, 'canvas: wrong pixel'):
            webcheck.run(visit, timeout=5)


class PaintTests(unittest.TestCase):
    @staticmethod
    def picture(pressed=False, scale=1):
        # The actual fixture uses CSS, an external SVG and canvas. Build an
        # independent expected image here with arbitrary margins and scale.
        def run(color, width):
            return bytes.fromhex(color) * (scale * width)

        white = run('ffffff', 230)
        first = run('f0b020' if pressed else 'd82850', 100) + run('1464c8', 100)
        second = run('18ac60', 90) + run('e08040', 10) + run('ffffff', 10) + run('9030c0', 90)
        rgb = white * (scale * 10)
        for row in (first, second):
            rgb += (run('ffffff', 14) + row + run('ffffff', 16)) * (scale * 60)
        gradient = run('006080', 25) + run('dda030', 40) + run('304060', 35)
        if pressed:
            gradient = run('304060', 35) + run('dda030', 40) + run('006080', 25)
        edge = run('184878', 10)
        for y in range(60):
            middle = '184878' if y < 10 or y >= 50 else ('f8c858' if pressed else '888868')
            rgb += (run('ffffff', 14) + gradient + edge + run(middle, 80) + edge + run('ffffff', 16)) * scale
        return 230 * scale, 190 * scale, rgb

    @patch.object(paint.time, 'sleep', lambda seconds: None)
    def test_activation(self):
        for scale in [1, 2, 3]:
            # A stale frame after input should cause another capture, never another click.
            before = self.picture(False, scale)
            frames = iter([before, before, self.picture(True, scale)])
            clicks = []
            paint.check(lambda: next(frames), lambda x, y, w, h: clicks.append((x, y)))
            self.assertEqual(clicks, [(64 * scale, 40 * scale)])

    def test_bad_paint(self):
        w, h, rgb = self.picture()
        for frame, pressed in [(bytes(len(rgb)), False), (rgb, True),
                               (rgb.replace(bytes.fromhex('1464c8'), bytes.fromhex('ffffff')), False),
                               (rgb.replace(bytes.fromhex('888868'), bytes.fromhex('f8c858')), False),
                               (rgb.replace(bytes.fromhex('e08040'), bytes.fromhex('18ac60')), False)]:
            with self.assertRaises(ValueError):
                paint.samples(w, h, frame, pressed)

    def test_ppm(self):
        # A whitespace byte at the start of the pixels is data.
        self.assertEqual(paint.ppm(b'P6\n1 1\n255\n \x00\xff'), (1, 1, b' \x00\xff'))
        with self.assertRaises(ValueError):
            paint.ppm(b'P6\n1 1\n255\n\x00')


if __name__ == '__main__':
    unittest.main()
