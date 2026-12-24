"""Runs the real fixit program against a small fake server on this computer.

Usage: python3 test_fixit.py <fixit program> <folder with the test programs>
"""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import unittest
from http.server import BaseHTTPRequestHandler, HTTPServer

FIXIT = PROGRAMS = ""
ANSWER = {"explanation": "p is NULL", "fix": "check p", "corrected_code": "int main(void) { return 0; }\n",
          "provider": "test"}


class FakeServer(BaseHTTPRequestHandler):
    """Saves every request and gives the reply that the test chose."""

    def do_POST(self):
        body = self.rfile.read(int(self.headers["Content-Length"]))
        self.server.requests.append((self.path, self.headers["Content-Type"], json.loads(body)))
        if self.server.next_replies:
            self.server.reply = self.server.next_replies.pop(0)
        status, headers, reply = self.server.reply
        self.send_response(status)
        for name, value in headers.items():
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(reply.encode())

    def log_message(self, *args):
        pass  # keep the test output short


class FixitTest(unittest.TestCase):
    def setUp(self):
        self.server = HTTPServer(("127.0.0.1", 0), FakeServer)
        self.server.requests = []
        self.server.next_replies = []  # used first, one for each request
        self.server.reply = (200, {}, json.dumps(ANSWER))
        self.url = "http://127.0.0.1:%d" % self.server.server_port
        threading.Thread(target=self.server.serve_forever, args=(0.05,), daemon=True).start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        # The tests must not use or change the settings of the person who runs them.
        settings = tempfile.TemporaryDirectory()
        self.addCleanup(settings.cleanup)
        self.settings = settings.name
        # Fixit saves the fixed code next to the program, so the tests use a copy.
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = folder.name
        self.env = dict(os.environ, XDG_CONFIG_HOME=settings.name, NO_PROXY="127.0.0.1",
                        no_proxy="127.0.0.1")

    def fixit(self, *options, program="null_deref_buggy.c", typed=""):
        copy = shutil.copy(os.path.join(PROGRAMS, program), self.folder)
        return subprocess.run(
            [FIXIT, "--server", self.url + "/", *options, copy],
            input=typed, capture_output=True, text=True, env=self.env, timeout=60)

    def test_yes_is_remembered(self):
        first = self.fixit(typed="y\n")
        self.assertEqual(first.returncode, 0, first.stderr)
        self.assertIn("Send it?", first.stdout)
        for text in ("p is NULL", "check p", "+ int main(void) { return 0; }",
                     "ran without crashing"):
            self.assertIn(text, first.stdout)
        self.assertNotIn("Send it?", self.fixit().stdout)
        self.assertEqual(len(self.server.requests), 2)

        path, content_type, request = self.server.requests[0]
        self.assertEqual((path, content_type), ("/v1/fix", "application/json"))
        with open(os.path.join(PROGRAMS, "null_deref_buggy.c")) as file:
            self.assertEqual(request["source"], file.read())
        self.assertEqual(request["crash_report"]["signal"], "SIGSEGV")
        self.assertEqual(request["mode"], "fix")

    def test_yes_to_the_old_notice_does_not_count(self):
        os.mkdir(os.path.join(self.settings, "fixit"))
        open(os.path.join(self.settings, "fixit", "privacy-accepted"), "w").close()
        self.assertIn("Send it?", self.fixit(typed="n\n").stdout)
        self.assertEqual(self.server.requests, [])

    def test_nothing_is_sent_without_a_yes(self):
        for typed in ("n\n", ""):
            result = self.fixit(typed=typed)
            self.assertEqual(result.returncode, 0)
            self.assertIn("Nothing was sent.", result.stdout)
        self.assertEqual(self.server.requests, [])

    def test_yes_option_is_only_for_one_run(self):
        self.assertNotIn("Send it?", self.fixit("--yes").stdout)
        self.assertIn("Send it?", self.fixit().stdout)
        self.assertEqual(len(self.server.requests), 1)

    def test_hint(self):
        result = self.fixit("--yes", "--hint")
        self.assertEqual(self.server.requests[0][2]["mode"], "hint")
        self.assertIn("Hint", result.stdout)
        self.assertNotIn("return 0", result.stdout)
        self.assertEqual(os.listdir(self.folder), ["null_deref_buggy.c"])  # no fix is saved

    def read(self, name):
        with open(os.path.join(self.folder, name)) as file:
            return file.read()

    def give_code(self, *codes):
        """The server answers with these codes, one for each request. The last one repeats."""
        self.server.next_replies = [(200, {}, json.dumps(dict(ANSWER, corrected_code=code)))
                                    for code in codes]

    def test_original_is_not_changed(self):
        self.fixit("--yes")
        with open(os.path.join(PROGRAMS, "null_deref_buggy.c")) as file:
            self.assertEqual(self.read("null_deref_buggy.c"), file.read())
        self.assertEqual(self.read("null_deref_buggy_fixed.c"), ANSWER["corrected_code"])

    def test_bad_fixes(self):
        crash = "#include <stdlib.h>\nint main(void) { abort(); }\n"
        for code, message, exit_code in [
                (crash, "Aborted", 3), ("int main(void) { oops }\n", "error:", 4)]:
            with self.subTest(code=code):
                self.give_code(code)
                result = self.fixit("--yes")
                self.assertEqual(result.returncode, exit_code)
                self.assertIn(message, result.stdout)
                self.assertNotIn("ran without crashing", result.stdout)

    def test_retry_until_it_works(self):
        crash = "#include <stdlib.h>\nint main(void) { int unused; abort(); }\n"
        broken = "int main(void) { oops }\n"
        self.give_code(crash, broken, ANSWER["corrected_code"])
        result = self.fixit("--yes")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("retry 2 of 2", result.stdout)
        self.assertIn("ran without crashing", result.stdout)

        first, second, third = [request for _, _, request in self.server.requests]
        self.assertNotIn("previous_code", first)
        self.assertEqual([r["mode"] for r in (first, second, third)], ["fix", "retry", "retry"])
        self.assertNotIn("attempt", first)
        self.assertEqual([r["attempt"] for r in (second, third)], [1, 2])
        self.assertEqual({r["source"] for r in (first, second, third)}, {first["source"]})
        # A new crash: the report and the warnings are about the fix.
        self.assertEqual((second["problem"], second["previous_code"]), ("crash", crash))
        self.assertEqual(second["crash_report"]["signal"], "SIGABRT")
        self.assertIn("unused", second["compiler_output"])
        # It does not compile: there is no new crash, so the report is the first one again.
        self.assertEqual((third["problem"], third["previous_code"]), ("compile", broken))
        self.assertEqual(third["crash_report"], first["crash_report"])
        self.assertIn("null_deref_buggy_fixed.c:1", third["compiler_output"])
        self.assertNotIn(self.folder, json.dumps(third))

        self.assertEqual(sorted(os.listdir(self.folder)),
                         ["null_deref_buggy.c", "null_deref_buggy_fixed.c"])
        self.assertEqual(self.read("null_deref_buggy_fixed.c"), ANSWER["corrected_code"])

    def test_gives_up_after_two_retries(self):
        self.give_code("int main(void) { for (;;); }\n")
        # 5 seconds, because the first start of LLDB on a fresh Mac is slow.
        result = self.fixit("--yes", "--timeout", "5")
        self.assertEqual(result.returncode, 5)
        self.assertIn("did not finish in time", result.stdout)
        self.assertNotIn("ran without crashing", result.stdout)
        self.assertIn("could not fix this program", result.stdout)
        self.assertEqual([r["mode"] for _, _, r in self.server.requests],
                         ["fix", "retry", "retry"])
        self.assertEqual(self.server.requests[1][2]["problem"], "timeout")

    def test_server_error_during_a_retry(self):
        self.give_code("int main(void) { oops }\n")
        self.server.next_replies.append((503, {}, "{}"))
        result = self.fixit("--yes")
        self.assertEqual(result.returncode, 1)
        self.assertIn("busy", result.stderr)
        self.assertEqual(len(self.server.requests), 2)

    def test_same_input_is_used(self):
        self.give_code('#include <stdio.h>\nint main(void) { printf("got %c", getchar()); }\n')
        path = os.path.join(self.folder, "input.txt")
        with open(path, "w") as file:
            file.write("4\n")
        result = self.fixit("--yes", "--input", path, program="stdin_scan_buggy.c")
        self.assertIn("got 4", result.stdout)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_no_crash_sends_nothing(self):
        result = self.fixit("--yes", program="no_crash_buggy.c")
        self.assertEqual(result.returncode, 0)
        self.assertEqual(self.server.requests, [])

    def test_input_tip(self):
        tip = "use --input FILE"
        self.assertIn(tip, self.fixit(program="no_crash_buggy.c").stdout)
        self.assertIn(tip, self.fixit("--timeout", "1", program="infinite_loop_buggy.c").stdout)
        self.assertNotIn(tip, self.fixit("--yes").stdout)  # it crashed, so there is no tip
        path = os.path.join(self.folder, "input.txt")
        with open(path, "w") as file:
            file.write("4\n")
        self.assertNotIn(tip, self.fixit("--input", path, program="no_crash_buggy.c").stdout)

    def test_errors(self):
        cases = [(400, {}, "did not accept"), (413, {}, "too big"),
                 (429, {"Retry-After": "40"}, "in 40 seconds"), (500, {}, "status 500"),
                 (503, {}, "busy"), (200, {}, "does not understand"),
                 (307, {"Location": self.url + "/other"}, "status 307")]
        for status, headers, message in cases:
            with self.subTest(status=status):
                self.server.reply = (status, headers, "{}")
                self.server.requests.clear()
                result = self.fixit("--yes")
                self.assertEqual(result.returncode, 1)
                self.assertIn(message, result.stderr)
                self.assertEqual(len(self.server.requests), 1)  # a redirect is not followed


if __name__ == "__main__":
    FIXIT, PROGRAMS = sys.argv[1:3]
    unittest.main(argv=sys.argv[:1])
