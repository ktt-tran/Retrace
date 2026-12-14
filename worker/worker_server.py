#!/usr/bin/env python3
"""Veritas3D local worker: newline-delimited JSON-RPC 2.0 over stdin/stdout.

Everything runs on this machine; no network calls are made.
Methods:
  ping                   -> {"pong": true, "version": ...}
  capabilities           -> which photogrammetry / LLM backends are installed
  reconstruct_scene      -> photogrammetry; emits `reconstruction_progress` notifications
  generate_demo_scene    -> synthetic furnished room for training/demo use
  parse_narrative        -> witness statement -> draft timeline keyframes
"""
from __future__ import annotations

import json
import sys
import threading
import traceback

import photogrammetry
import statement_parser

VERSION = "0.1.0"
_out_lock = threading.Lock()


class RpcError(Exception):
    def __init__(self, code: int, message: str, data=None):
        super().__init__(message)
        self.code, self.message, self.data = code, message, data


def send(obj: dict) -> None:
    line = json.dumps(obj, separators=(",", ":"))
    with _out_lock:
        sys.stdout.write(line + "\n")
        sys.stdout.flush()


def notify(method: str, params: dict) -> None:
    send({"jsonrpc": "2.0", "method": method, "params": params})


def log(msg: str) -> None:
    sys.stderr.write(f"[worker] {msg}\n")
    sys.stderr.flush()


def _reconstruct(req_id, params):
    def progress(percent: int, stage: str) -> None:
        notify("reconstruction_progress", {"id": req_id, "percent": int(percent), "stage": stage})

    try:
        return photogrammetry.reconstruct(
            image_paths=params.get("image_paths", []),
            output_dir=params["output_dir"],
            quality=params.get("quality", "STANDARD"),
            progress=progress,
            log=log,
        )
    except photogrammetry.PhotogrammetryError as e:
        raise RpcError(e.code, str(e), e.data) from e


def _demo(req_id, params):
    def progress(percent: int, stage: str) -> None:
        notify("reconstruction_progress", {"id": req_id, "percent": int(percent), "stage": stage})

    return photogrammetry.generate_demo_scene(params["output_dir"], progress=progress)


def _parse(req_id, params):
    return statement_parser.parse_narrative(
        params.get("narrative_text", ""),
        params.get("actors", []),
        params.get("landmarks", []),
        start_time_sec=float(params.get("start_time_sec", 0.0)),
    )


HANDLERS = {
    "ping": lambda i, p: {"pong": True, "version": VERSION},
    "capabilities": lambda i, p: {
        "photogrammetry": photogrammetry.available_backends(),
        "llm": statement_parser.llm_available(),
        "version": VERSION,
    },
    "reconstruct_scene": _reconstruct,
    "generate_demo_scene": _demo,
    "parse_narrative": _parse,
}
LONG_RUNNING = {"reconstruct_scene", "generate_demo_scene"}


def handle(msg: dict) -> None:
    req_id = msg.get("id")
    method = msg.get("method")
    try:
        if msg.get("jsonrpc") != "2.0" or not isinstance(method, str):
            raise RpcError(-32600, "Invalid Request")
        if method == "shutdown":
            send({"jsonrpc": "2.0", "id": req_id, "result": True})
            sys.exit(0)
        handler = HANDLERS.get(method)
        if handler is None:
            raise RpcError(-32601, f"Method not found: {method}")
        params = msg.get("params") or {}
        if not isinstance(params, dict):
            raise RpcError(-32602, "params must be an object")
        result = handler(req_id, params)
        if req_id is not None:
            send({"jsonrpc": "2.0", "id": req_id, "result": result})
    except RpcError as e:
        err = {"code": e.code, "message": e.message}
        if e.data is not None:
            err["data"] = e.data
        send({"jsonrpc": "2.0", "id": req_id, "error": err})
    except KeyError as e:
        send({"jsonrpc": "2.0", "id": req_id, "error": {"code": -32602, "message": f"Missing parameter {e}"}})
    except Exception as e:  # noqa: BLE001 - report every failure to the client
        log(traceback.format_exc())
        send({"jsonrpc": "2.0", "id": req_id, "error": {"code": -32603, "message": str(e)}})


def main() -> None:
    log(f"Veritas3D worker {VERSION} ready")
    for raw in sys.stdin:
        raw = raw.strip()
        if not raw:
            continue
        try:
            msg = json.loads(raw)
        except json.JSONDecodeError:
            send({"jsonrpc": "2.0", "id": None, "error": {"code": -32700, "message": "Parse error"}})
            continue
        if msg.get("method") in LONG_RUNNING:
            threading.Thread(target=handle, args=(msg,), daemon=True).start()
        else:
            handle(msg)


if __name__ == "__main__":
    main()
