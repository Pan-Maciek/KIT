#!/usr/bin/env python3
"""Time `kit lsp` round trips: open a file, then edit it and ask for hover/symbols.

usage: tools/lsp_bench.py [--kit build/kit] [--edits N] FILE.kit

Each edit appends a blank line (a new document version) and waits for the diagnostics
notification, which is when the server has rebuilt its analysis. Hover and documentSymbol
are timed after each edit as well.
"""
import argparse
import json
import pathlib
import subprocess
import sys
import time


class Client:
    def __init__(self, kit):
        self.p = subprocess.Popen([kit, "lsp", "--stdio"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.next_id = 1

    def send(self, msg):
        body = json.dumps(msg).encode()
        self.p.stdin.write(b"Content-Length: %d\r\n\r\n" % len(body) + body)
        self.p.stdin.flush()

    def read(self):
        length = 0
        while True:
            line = self.p.stdout.readline()
            if not line:
                raise EOFError("server closed")
            line = line.strip()
            if not line:
                break
            if line.lower().startswith(b"content-length:"):
                length = int(line.split(b":")[1])
        return json.loads(self.p.stdout.read(length))

    def request(self, method, params):
        rid = self.next_id
        self.next_id += 1
        self.send({"jsonrpc": "2.0", "id": rid, "method": method, "params": params})
        while True:
            m = self.read()
            if m.get("id") == rid:
                return m

    def notify(self, method, params):
        self.send({"jsonrpc": "2.0", "method": method, "params": params})

    def wait_diagnostics(self):
        while True:
            m = self.read()
            if m.get("method") == "textDocument/publishDiagnostics":
                return m


def ms(t0):
    return (time.perf_counter() - t0) * 1000


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("file")
    ap.add_argument("--kit", default="build/kit")
    ap.add_argument("--edits", type=int, default=5)
    ap.add_argument("--burst", type=int, default=10)
    args = ap.parse_args()
    path = pathlib.Path(args.file).resolve()
    uri = path.as_uri()
    text = path.read_text()
    c = Client(args.kit)
    root = path.parent.as_uri()
    t0 = time.perf_counter()
    c.request("initialize", {"rootUri": root, "capabilities": {}})
    c.notify("initialized", {})
    print(f"initialize        {ms(t0):8.1f} ms")
    t0 = time.perf_counter()
    c.notify("textDocument/didOpen", {"textDocument": {"uri": uri, "languageId": "kit", "version": 1, "text": text}})
    c.wait_diagnostics()
    print(f"didOpen -> diags  {ms(t0):8.1f} ms")
    for i in range(args.edits):
        text += "\n"
        t0 = time.perf_counter()
        c.notify("textDocument/didChange", {"textDocument": {"uri": uri, "version": i + 2},
                                            "contentChanges": [{"text": text}]})
        c.wait_diagnostics()
        t_diag = ms(t0)
        t0 = time.perf_counter()
        c.request("textDocument/hover", {"textDocument": {"uri": uri}, "position": {"line": 0, "character": 0}})
        t_hover = ms(t0)
        t0 = time.perf_counter()
        c.request("textDocument/documentSymbol", {"textDocument": {"uri": uri}})
        t_sym = ms(t0)
        print(f"edit {i + 1}: diags {t_diag:8.1f} ms  hover {t_hover:7.1f} ms  symbols {t_sym:7.1f} ms")
    # A save of the text already analyzed should cost nothing.
    t0 = time.perf_counter()
    c.notify("textDocument/didSave", {"textDocument": {"uri": uri}, "text": text})
    c.request("textDocument/hover", {"textDocument": {"uri": uri}, "position": {"line": 0, "character": 0}})
    print(f"unchanged save + hover {ms(t0):8.1f} ms")
    # Typing faster than analysis: send a burst of edits, then wait for the last diagnostics.
    t0 = time.perf_counter()
    base = args.edits + 2
    for i in range(args.burst):
        text += "\n"
        c.notify("textDocument/didChange", {"textDocument": {"uri": uri, "version": base + i},
                                            "contentChanges": [{"text": text}]})
    c.wait_diagnostics()
    first = ms(t0)
    c.request("textDocument/hover", {"textDocument": {"uri": uri}, "position": {"line": 0, "character": 0}})
    print(f"burst of {args.burst} edits: first diags {first:8.1f} ms, hover answered {ms(t0):8.1f} ms")
    t0 = time.perf_counter()
    c.request("workspace/symbol", {"query": "Checker"})
    print(f"workspace/symbol  {ms(t0):8.1f} ms")
    c.request("shutdown", None)
    c.notify("exit", None)


if __name__ == "__main__":
    sys.exit(main())
