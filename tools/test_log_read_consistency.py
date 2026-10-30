"""Exercise the GUI's real log-read/retry methods without opening Tk or hardware."""
import ast
from pathlib import Path
import struct
from types import SimpleNamespace
import unittest


SOURCE = Path(__file__).with_name("comm_tool_upgrade_ui.py")
TREE = ast.parse(SOURCE.read_text(encoding="utf-8-sig"))
METHODS = {"_read_bms_log_words", "_read_bms_words_with_retry", "_read_bms_words",
           "_worker_read_bms_log"}


class DirectClient:
    def __init__(self):
        self.live = list(range(100))
        self.calls = []

    def read_words(self, addr, count):
        self.calls.append((addr, count))
        snapshot = self.live[:count]
        self.live.insert(0, 500)  # A new log arrives while the response is sent.
        return snapshot

    def __enter__(self):
        return self

    def __exit__(self, *args):
        pass


class BridgeClient(DirectClient):
    def __init__(self, failures=0):
        super().__init__()
        self.failures = failures

    def command(self, cmd, payload, timeout):
        assert cmd == 0x10
        addr, count = struct.unpack("<HH", payload)
        words = self.read_words(addr, count)
        data = struct.pack("<" + "H" * len(words), *words)
        if self.failures:
            self.failures -= 1
            data = data[:-1]  # Reject a partial response, then retry the whole block.
        return SimpleNamespace(payload=data)


class Host:
    def __init__(self, client):
        self.client = client
        self.events = []

    def _open_client(self):
        return self.client

    def _set_can_target(self, client):
        pass

    def _emit(self, *args):
        self.events.append(args)


namespace = {
    "CommToolClient": object,
    # BridgeClient deliberately isn't a DirectBmsModbusClient.
    "DirectBmsModbusClient": type("DirectType", (), {}),
    "BMS_EVENT_RECORD_ADDR": 0xC008, "BMS_EVENT_RECORD_WORDS": 100,
    "BMS_READ_RETRY_COUNT": 3, "BMS_READ_RETRY_DELAY_SECONDS": 0.3,
    "CMD_BMS_READ": 0x10, "struct": struct,
    "time": SimpleNamespace(sleep=lambda seconds: None),
}
methods = [node for node in ast.walk(TREE)
           if isinstance(node, ast.FunctionDef) and node.name in METHODS]
assert len(methods) == len(METHODS)
exec(compile(ast.Module(body=methods, type_ignores=[]), str(SOURCE), "exec"), namespace)
for method in METHODS:
    setattr(Host, method, namespace[method])


class LogReadTests(unittest.TestCase):
    def test_bridge_snapshot_survives_new_log(self):
        client = BridgeClient()
        result = Host(client)._read_bms_log_words(client)
        self.assertEqual(result, list(range(100)))
        self.assertEqual(client.calls, [(0xC008, 100)])

    def test_direct_snapshot_survives_new_log(self):
        class Direct(DirectClient, namespace["DirectBmsModbusClient"]):
            pass
        client = Direct()
        result = Host(client)._read_bms_log_words(client)
        self.assertEqual(result, list(range(100)))
        self.assertEqual(client.calls, [(0xC008, 100)])

    def test_partial_attempt_is_discarded(self):
        client = BridgeClient(failures=1)
        result = Host(client)._read_bms_log_words(client)
        self.assertEqual(result, [500] + list(range(99)))
        self.assertEqual(client.calls, [(0xC008, 100)] * 2)

    def test_ui_only_receives_complete_batch(self):
        client = BridgeClient(failures=1)
        host = Host(client)
        host._worker_read_bms_log()
        delivered = [event[1] for event in host.events if event[0] == "bms_log"]
        self.assertEqual(len(delivered), 1)
        self.assertEqual(len(delivered[0]), 100)
        self.assertEqual(delivered[0][0], (1, 244))  # 500, from the second snapshot.

    def test_exhausted_retry_never_publishes_partial_logs(self):
        client = BridgeClient(failures=3)
        host = Host(client)
        with self.assertRaises(RuntimeError):
            host._worker_read_bms_log()
        self.assertFalse(any(event[0] == "bms_log" for event in host.events))
        self.assertEqual(client.calls, [(0xC008, 100)] * 3)


if __name__ == "__main__":
    unittest.main()
