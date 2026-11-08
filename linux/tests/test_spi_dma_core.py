#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Native acceptance tests for the Pro Dock SPI DMA production units.

The test compiles the real dma-transfer.c and dma-dispatch.c from --drivers
with the host platform model from this directory and a temporary test driver.
It never includes a .c file and never edits an owned production unit.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

EIO = 5
EBUSY = 16
ENODEV = 19
EINVAL = 22
ETIMEDOUT = 110




def parse_output(text):
    keys = {}
    events = []
    for line in text.splitlines():
        parts = line.split()
        if not parts:
            continue
        if parts[0] == "EV":
            events.append({
                "seq": int(parts[1]),
                "kind": int(parts[2]),
                "bank": int(parts[3]),
                "offset": int(parts[4], 0),
                "value": int(parts[5], 0),
                "aux": int(parts[6], 0),
                "now": int(parts[7]),
            })
        elif parts[0] == "RXHEX":
            keys["RXHEX_LEN"] = int(parts[1])
            keys["RXHEX"] = parts[2] if len(parts) > 2 else ""
        elif len(parts) >= 2:
            keys[parts[0]] = parts[1]
    return keys, events


def pattern_bytes(count):
    return bytes(((i * 37 + 11) & 0xff) for i in range(count))


def expected_chunks(length):
    chunks = []
    remaining = length
    while remaining >= 16:
        chunk = 512 if remaining > 512 else remaining
        chunks.append(chunk)
        remaining -= chunk
    return chunks, remaining


class Suite:
    def __init__(self, exe):
        self.exe = exe
        self.failures = []
        self.checks = 0

    def run(self, *args):
        proc = subprocess.run([self.exe] + [str(a) for a in args],
                              stdout=subprocess.PIPE,
                              stderr=subprocess.PIPE, timeout=20)
        if proc.returncode != 0:
            raise AssertionError(
                "scenario %r exited %d: %s" %
                (args, proc.returncode, proc.stderr.decode("utf-8", "replace")))
        return parse_output(proc.stdout.decode())

    def check(self, condition, message):
        self.checks += 1
        if not condition:
            self.failures.append(message)

    def eq(self, actual, expected, message):
        self.check(actual == expected,
                   "%s: expected %r, got %r" % (message, expected, actual))

    def scenario(self, *args):
        return self.run(*args)


def int_key(keys, name):
    return int(keys[name])


def write_events(events):
    return [e for e in events if e["kind"] == 1]


def event_index(events, predicate):
    for i, event in enumerate(events):
        if predicate(event):
            return i
    return -1


def check_success_shape(suite, keys, events, length, expected_pub):
    suite.eq(int_key(keys, "INIT_RET"), 0, "init return")
    suite.eq(int_key(keys, "READY"), 1, "ready flag")
    suite.eq(int_key(keys, "POISONED"), 0, "poisoned flag")
    suite.eq(int_key(keys, "PUB"), expected_pub, "publish count")
    suite.eq(int_key(keys, "ACQ"), expected_pub, "acquire count")


def test_init(suite):
    keys, _ = suite.scenario("init_ok")
    suite.eq(int_key(keys, "INIT_RET"), 0, "init_ok return")
    suite.eq(int_key(keys, "READY"), 1, "init_ok ready")

    keys, _ = suite.scenario("init_id_masked")
    suite.eq(int_key(keys, "INIT_RET"), 0, "masked ID accepted")
    suite.eq(int_key(keys, "READY"), 1, "masked ID ready")

    cases = [
        ("init_bad_id", ENODEV),
        ("init_bad_cfg", ENODEV),
        ("init_bad_format", EINVAL),
        ("init_ready0", EINVAL),
        ("init_cap511", EINVAL),
        ("init_align_bus", EINVAL),
        ("init_align_cpu", EINVAL),
        ("init_overlap", EINVAL),
        ("init_foreign_chen", EBUSY),
        ("init_foreign_status", EIO),
    ]
    for name, expected in cases:
        keys, _ = suite.scenario(name)
        suite.eq(int_key(keys, "INIT_RET"), -expected, name + " return")
        suite.eq(int_key(keys, "READY"), 0, name + " must not be ready")


def test_core_sizes(suite):
    for length in (0, 1, 2, 16, 512):
        keys, events = suite.scenario("exchange", length, "full")
        suite.eq(int_key(keys, "EXCH_RET"), 0, "exchange %d result" % length)
        if length == 0:
            suite.eq(len(events), 0, "exchange 0 must not touch MMIO")
            suite.eq(keys["RXHEX"], "5a" * 16, "exchange 0 preserves RX")
            continue
        check_success_shape(suite, keys, events, length, 1)
        expected = pattern_bytes(length).hex()
        suite.eq(keys["RXHEX"], expected, "exchange %d data" % length)
        cmds = [e for e in write_events(events)
                if e["bank"] == 0 and e["offset"] == 0x24]
        suite.eq(len(cmds), 1, "exchange %d single CMD" % length)

    keys, events = suite.scenario("exchange", 513, "full")
    suite.eq(int_key(keys, "EXCH_RET"), -EINVAL, "exchange 513 rejects")
    suite.eq(len(events), 0, "exchange 513 rejects before MMIO")
    suite.eq(int_key(keys, "PUB"), 0, "exchange 513 no publish")


def test_core_data_paths(suite):
    keys, events = suite.scenario("exchange", 16, "txonly")
    suite.eq(int_key(keys, "EXCH_RET"), 0, "TX-only result")
    suite.eq(keys["RXHEX"], "5a" * 16, "TX-only leaves app RX alone")
    check_success_shape(suite, keys, events, 16, 1)

    keys, events = suite.scenario("exchange", 16, "rxonly")
    suite.eq(int_key(keys, "EXCH_RET"), 0, "RX-only result")
    suite.eq(keys["RXHEX"], "ff" * 16, "RX-only sends FF")
    check_success_shape(suite, keys, events, 16, 1)

    keys, events = suite.scenario("exchange", 64, "inplace")
    suite.eq(int_key(keys, "EXCH_RET"), 0, "in-place result")
    suite.eq(keys["RXHEX"], pattern_bytes(64).hex(), "in-place data")
    check_success_shape(suite, keys, events, 64, 1)


def test_core_failures(suite):
    keys, events = suite.scenario("publish_error")
    suite.eq(int_key(keys, "EXCH_RET"), -EIO, "publish error propagates")
    suite.eq(int_key(keys, "PUB"), 1, "publish attempted once")
    suite.eq(int_key(keys, "ACQ"), 0, "publish error does not acquire")
    suite.eq(int_key(keys, "POISONED"), 0, "publish error not poisoned")
    suite.eq(keys["RXHEX"], "5a" * 64, "publish error preserves app RX")
    writes = write_events(events)
    suite.eq(len([e for e in writes if e["bank"] == 0 and
                  e["offset"] == 0x24]), 0, "publish error no CMD")
    suite.eq(len([e for e in writes if e["bank"] == 1 and
                  (e["offset"] & 0x1f) == 0 and e["value"] & 1]), 0,
             "publish error no channel enable")

    keys, events = suite.scenario("prefill_timeout")
    suite.eq(int_key(keys, "EXCH_RET"), -ETIMEDOUT, "prefill timeout")
    suite.eq(int_key(keys, "POISONED"), 0, "prefill timeout not poisoned")
    suite.eq(int_key(keys, "ACQ"), 1, "prefill timeout acquires")
    aborts = [e for e in write_events(events)
              if e["bank"] == 1 and e["offset"] == 0x24]
    suite.eq(len(aborts), 1, "prefill timeout aborts once")
    suite.eq(aborts[0]["value"], 3, "prefill abort only owned channels")
    suite.eq(len([e for e in write_events(events)
                  if e["bank"] == 0 and e["offset"] == 0x24]), 0,
             "prefill timeout never issues CMD")
    suite.eq(keys["RXHEX"], "5a" * 64,
             "prefill timeout preserves app RX")

    keys, events = suite.scenario("tc_error")
    suite.eq(int_key(keys, "EXCH_RET"), -EIO, "TC error propagates")
    suite.eq(int_key(keys, "POISONED"), 0, "TC error not poisoned")
    suite.eq(int_key(keys, "ACQ"), 1, "TC error acquires")
    suite.check(int_key(keys, "LAST_STATUS") & 0xff != 0,
                "TC error diagnosis")
    suite.eq(keys["RXHEX"], "5a" * 64, "TC error preserves app RX")

    keys, events = suite.scenario("tc_abort")
    suite.eq(int_key(keys, "EXCH_RET"), -EIO, "TC abort propagates")
    suite.check(int_key(keys, "LAST_STATUS") & 0xff00 != 0,
                "TC abort diagnosis")
    suite.eq(int_key(keys, "POISONED"), 0, "TC abort not poisoned")
    suite.eq(int_key(keys, "ACQ"), 1, "TC abort acquires")
    suite.eq(keys["RXHEX"], "5a" * 64, "TC abort preserves app RX")

    keys, events = suite.scenario("residual_tx")
    suite.eq(int_key(keys, "EXCH_RET"), -ETIMEDOUT, "TX residual timeout")
    suite.eq(int_key(keys, "LAST_TX_LEFT"), 1, "TX residual retained")
    suite.eq(int_key(keys, "POISONED"), 0, "TX residual not poisoned")
    suite.eq(int_key(keys, "ACQ"), 1, "TX residual acquires")
    suite.eq(keys["RXHEX"], "5a" * 64, "TX residual preserves app RX")

    keys, events = suite.scenario("residual_rx")
    suite.eq(int_key(keys, "EXCH_RET"), -ETIMEDOUT, "RX residual timeout")
    suite.eq(int_key(keys, "LAST_RX_LEFT"), 1, "RX residual retained")
    suite.eq(keys["RXHEX"], "5a" * 64, "RX residual preserves app RX")

    keys, events = suite.scenario("acquire_fail")
    suite.eq(int_key(keys, "EXCH_RET"), -EIO, "acquire failure propagates")
    suite.eq(int_key(keys, "POISONED"), 1, "acquire failure poisons")
    suite.eq(int_key(keys, "ACQ"), 1, "acquire attempted")
    suite.eq(keys["RXHEX"], "5a" * 64, "acquire failure preserves app RX")


def test_abort_ownership(suite):
    keys, events = suite.scenario("stuck_channel")
    suite.eq(int_key(keys, "EXCH_RET"), -EIO, "stuck keeps original errno")
    suite.eq(int_key(keys, "POISONED"), 1, "stuck channel poisons")
    suite.eq(int_key(keys, "ACQ"), 0, "stuck channel never acquires")
    aborts = [e for e in write_events(events)
              if e["bank"] == 1 and e["offset"] == 0x24]
    suite.eq(len(aborts), 1, "stuck abort attempted once")
    suite.eq(aborts[0]["value"], 3, "stuck abort targets owned channels")
    last_now = events[-1]["now"] if events else 0
    suite.check(last_now - aborts[0]["now"] >= 100000,
                "owned abort bounded at 100 ms")
    suite.eq(int_key(keys, "MODEL_CHEN") & 3, 3,
             "stuck channels remain active")

    keys, events = suite.scenario("foreign_abort")
    suite.eq(int_key(keys, "EXCH_RET"), -EIO, "foreign channel error")
    suite.eq(int_key(keys, "POISONED"), 1, "foreign channel poisons")
    suite.eq(int_key(keys, "ACQ"), 0, "foreign channel never acquires")
    aborts = [e for e in write_events(events)
              if e["bank"] == 1 and e["offset"] == 0x24]
    suite.eq(len(aborts), 1, "foreign abort writes exactly once")
    suite.eq(aborts[0]["value"], 3, "foreign abort excludes foreign bit")
    suite.eq(int_key(keys, "MODEL_CHEN"), 4, "foreign channel untouched")

    keys, events = suite.scenario("foreign_status")
    suite.eq(int_key(keys, "EXCH_RET"), -EIO, "foreign status error")
    suite.eq(int_key(keys, "POISONED"), 0, "foreign status not poisoned")
    suite.eq(int_key(keys, "ACQ"), 1, "foreign status acquires owned data")
    clears = [e for e in write_events(events)
              if e["bank"] == 1 and e["offset"] == 0x30]
    suite.check(all((e["value"] & (1 << 24)) == 0 for e in clears),
                "foreign status never cleared")
    suite.check(all(e["value"] == 0x30000 for e in clears),
                "only owned TC status acknowledged")

    keys, events = suite.scenario("poisoned_reject")
    suite.eq(int_key(keys, "EXCH_RET"), -EIO, "first poisoned trigger")
    suite.eq(int_key(keys, "EXCH2_RET"), -EIO, "poisoned context rejects")
    suite.eq(int_key(keys, "PUB"), 0, "poisoned retry no publish")
    suite.eq(int_key(keys, "ACQ"), 0, "poisoned retry no acquire")
    suite.eq(len(events), 0, "poisoned retry no MMIO")
    suite.eq(keys["RXHEX"], "5a" * 32, "poisoned retry preserves app RX")

    keys, events = suite.scenario("unready_reject")
    suite.eq(int_key(keys, "EXCH_RET"), -EIO, "unready core rejects")
    suite.eq(len(events), 0, "unready core no MMIO")

    for name, expected, label in (
            ("exchange_dirty_chen", EBUSY, "foreign CHEN at entry"),
            ("exchange_dirty_status", EIO, "foreign status at entry"),
            ("exchange_dirty_spi", EIO, "dirty SPI bus at entry"),
            ("exchange_dirty_control", EBUSY, "dirty SPI control at entry")):
        keys, events = suite.scenario(name)
        suite.eq(int_key(keys, "EXCH_RET"), -expected, label + " rejects")
        suite.eq(int_key(keys, "PUB"), 0, label + " no publish")
        suite.eq(int_key(keys, "ACQ"), 0, label + " no acquire")
        suite.eq(len(write_events(events)), 0, label + " no writes")

    keys, _ = suite.scenario("stop_ok")
    suite.eq(int_key(keys, "STOP_RET"), 0, "idle stop succeeds")
    suite.eq(int_key(keys, "READY"), 0, "stop clears ready")

    for name, expected, ready, label in (
            ("stop_busy", EBUSY, 1, "active/foreign stop"),
            ("stop_status", EBUSY, 1, "pending status stop"),
            ("stop_poisoned", EIO, 1, "poisoned stop"),
            ("stop_unready", EIO, 0, "unready stop")):
        keys, events = suite.scenario(name)
        suite.eq(int_key(keys, "STOP_RET"), -expected, label + " return")
        suite.eq(int_key(keys, "READY"), ready, label + " ready state")
        suite.eq(len(write_events(events)), 0, label + " no writes")
        if name in ("stop_poisoned", "stop_unready"):
            suite.eq(len(events), 0, label + " no MMIO")


def test_ordering(suite):
    keys, events = suite.scenario("exchange", 512, "full")
    writes = write_events(events)
    cmd_indices = [i for i, e in enumerate(events)
                   if e["kind"] == 1 and e["bank"] == 0 and
                   e["offset"] == 0x24]
    suite.eq(len(cmd_indices), 1, "exactly one CMD")
    cmd = cmd_indices[0]

    publish_index = event_index(events, lambda e: e["kind"] == 2)
    suite.check(publish_index >= 0, "publication observed")
    enable_index = event_index(
        events, lambda e: e["kind"] == 1 and e["bank"] == 0 and
        e["offset"] == 0x30 and (e["value"] & 0x18))
    suite.check(enable_index >= 0, "SPI DMA request enable observed")
    suite.check(publish_index < enable_index,
                "publication before SPI enables")
    suite.check(publish_index < cmd, "publication before CMD")

    rx_enable = event_index(
        events, lambda e: e["kind"] == 1 and e["bank"] == 1 and
        e["offset"] == 0x60 and (e["value"] & 1))
    tx_enable = event_index(
        events, lambda e: e["kind"] == 1 and e["bank"] == 1 and
        e["offset"] == 0x40 and (e["value"] & 1))
    suite.check(0 <= rx_enable < cmd, "RX channel enabled before CMD")
    suite.check(0 <= tx_enable < cmd, "TX channel enabled before CMD")
    suite.check(publish_index < rx_enable and publish_index < tx_enable,
                "publication before channel enables")

    channel_writes = [e for e in writes if e["bank"] == 1 and
                      0x40 <= e["offset"] < 0x80]
    suite.eq(len(channel_writes), 12,
             "two channels program five fields then enable")
    suite.check(all(events.index(e) < cmd for e in channel_writes),
                "all channel programming precedes CMD")

    suite.check(not [e for e in writes if e["bank"] == 0 and
                     e["offset"] in (0x10, 0x2c)],
                "no format or SPI DATA writes")
    suite.check(not [e for e in writes if e["bank"] == 1 and
                     e["offset"] == 0x20],
                "no global DMA reset")
    high_slots = {0x4c, 0x54, 0x5c, 0x6c, 0x74, 0x7c}
    suite.check(not [e for e in writes if e["bank"] == 1 and
                     e["offset"] in high_slots],
                "no high address slot writes")

    acquire = [e for e in events if e["kind"] == 3]
    suite.eq(len(acquire), 1, "one acquire")
    suite.eq(acquire[0]["aux"], 0, "acquire only when channels inactive")


def test_dispatch(suite):
    cases = (0, 1, 15, 16, 511, 512, 513, 1024, 1025)
    for length in cases:
        keys, events = suite.scenario("dispatch", length, "full")
        chunk_list, pio_len = expected_chunks(length)
        suite.eq(int_key(keys, "INIT_RET"), 0, "dispatch %d init" % length)
        suite.eq(int_key(keys, "DISP_RET"), 0, "dispatch %d result" % length)
        suite.eq(int_key(keys, "PUB"), len(chunk_list),
                 "dispatch %d publish count" % length)
        suite.eq(int_key(keys, "ACQ"), len(chunk_list),
                 "dispatch %d acquire count" % length)
        if length == 0:
            suite.eq(len(events), 0, "dispatch 0 must not touch MMIO")
            suite.eq(keys["RXHEX"], "5a" * 16, "dispatch 0 preserves RX")
            continue
        suite.eq(keys["RXHEX"], pattern_bytes(length).hex(),
                 "dispatch %d data" % length)
        lengths = []
        for event in write_events(events):
            if event["bank"] == 0 and event["offset"] == 0x20:
                lengths.append((event["value"] & 0xfff) + 1)
        suite.eq(lengths, chunk_list, "dispatch %d DMA chunk sizes" % length)
        cmds = [e for e in write_events(events)
                if e["bank"] == 0 and e["offset"] == 0x24]
        suite.eq(len(cmds), len(chunk_list),
                 "dispatch %d one CMD per chunk" % length)
        pio_events = [e for e in events if e["kind"] == 4]
        if pio_len:
            suite.eq(len(pio_events), 1, "dispatch %d PIO tail" % length)
            suite.eq(pio_events[0]["value"], pio_len,
                     "dispatch %d PIO size" % length)
        else:
            suite.eq(len(pio_events), 0,
                     "dispatch %d no PIO" % length)

    keys, _ = suite.scenario("dispatch", 0, "full")
    suite.eq(int_key(keys, "DISP_RET"), 0, "dispatch zero length")

    keys, events = suite.scenario("dispatch_dma_fail")
    suite.eq(int_key(keys, "DISP_RET"), -EIO, "dispatch DMA failure")
    suite.eq(len([e for e in write_events(events)
                  if e["bank"] == 0 and e["offset"] == 0x24]), 1,
             "DMA failure stops after first chunk")
    suite.eq(len([e for e in events if e["kind"] == 4]), 0,
             "DMA failure never falls back to PIO")
    suite.eq(int_key(keys, "PUB"), 1, "DMA failure publish count")
    suite.eq(int_key(keys, "ACQ"), 1, "DMA failure acquires")
    suite.eq(keys["RXHEX"], "5a" * 1024,
             "DMA failure preserves app RX")

    keys, events = suite.scenario("idle_then_transfer")
    suite.eq(int_key(keys, "STOP_RET"), 0, "repeated idle proof succeeds")
    suite.eq(int_key(keys, "READY"), 1, "idle preserves ready")
    suite.eq(int_key(keys, "EXCH_RET"), 0, "transfer after idle proof")
    keys, events = suite.scenario("stop_then_transfer")
    suite.eq(int_key(keys, "STOP_RET"), 0, "stop succeeds")
    suite.eq(int_key(keys, "EXCH_RET"), -EIO, "stop prevents transfer")
    suite.eq(len(events), 0, "stopped transfer no MMIO")

    keys, events = suite.scenario("dispatch_poisoned")
    suite.eq(int_key(keys, "DISP_RET"), -EIO, "poisoned dispatch rejects")
    suite.eq(len(events), 0, "poisoned dispatch no MMIO")

    keys, events = suite.scenario("dispatch_unready")
    suite.eq(int_key(keys, "DISP_RET"), -EIO, "unready dispatch rejects")
    suite.eq(len(events), 0, "unready dispatch no MMIO")

    for length in (0, 1, 15, 16, 512):
        keys, events = suite.scenario("dispatch_spi_unready", length)
        suite.eq(int_key(keys, "DISP_RET"), -EIO if length else 0,
                 "unready SPI rejects nonzero length %d" % length)
        suite.eq(len(events), 0, "unready SPI no MMIO/PIO")

    keys, events = suite.scenario("dispatch_invalid_dma")
    suite.eq(int_key(keys, "DISP_RET"), -EIO, "null DMA rejects")
    suite.eq(len(events), 0, "null DMA rejects before MMIO")

    keys, events = suite.scenario("dispatch_invalid_pio")
    suite.eq(int_key(keys, "DISP_RET"), -EIO, "null PIO rejects")
    suite.eq(len(events), 0, "null PIO rejects before MMIO")

    keys, events = suite.scenario("dispatch_zero_invalid")
    suite.eq(int_key(keys, "DISP_RET"), 0, "zero length ignores bad handles")
    suite.eq(len(events), 0, "zero length no MMIO")

    keys, events = suite.scenario("dispatch_pio_fail")
    suite.eq(int_key(keys, "DISP_RET"), -EIO, "PIO tail error propagates")
    suite.eq(len([e for e in events if e["kind"] == 4]), 1,
             "PIO tail attempted once")

    keys, _ = suite.scenario("dispatch", 520, "txonly")
    suite.eq(int_key(keys, "DISP_RET"), 0, "dispatch TX-only result")
    suite.eq(keys["RXHEX"], "5a" * 520, "dispatch TX-only leaves app RX")

    keys, _ = suite.scenario("dispatch", 520, "rxonly")
    suite.eq(int_key(keys, "DISP_RET"), 0, "dispatch RX-only result")
    suite.eq(keys["RXHEX"], "ff" * 520, "dispatch RX-only sends FF")

    keys, _ = suite.scenario("dispatch", 520, "inplace")
    suite.eq(int_key(keys, "DISP_RET"), 0, "dispatch in-place result")
    suite.eq(keys["RXHEX"], pattern_bytes(520).hex(),
             "dispatch in-place data")


def build(repo_dir, drivers, headers, build_dir, core_source, tag):
    harness = os.path.join(repo_dir, "spi_dma_core_cases.c")
    exe = os.path.join(build_dir, "tests_%s" % tag)
    model = os.path.join(repo_dir, "spi_dma_core_model.c")
    dispatch = os.path.join(drivers, "dma-dispatch.c")
    cmd = [
        os.environ.get("CC", "gcc"), "-std=c11", "-O1", "-g",
        "-Wall", "-Wextra", "-Werror",
        "-fsanitize=undefined", "-fno-sanitize-recover=all",
        "-I", headers, core_source, dispatch, model, harness,
        "-o", exe,
    ]
    proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if proc.returncode != 0:
        raise AssertionError("compile failed for %s:\n%s" % (
            tag, proc.stderr.decode("utf-8", "replace")))
    return exe


def mutation_check(repo_dir, drivers, headers, build_dir):
    source = os.path.join(drivers, "dma-transfer.c")
    with open(source, "r", encoding="utf-8") as handle:
        original = handle.read()
    old = "if (!memory->ready || !memory->publish || !memory->acquire)"
    new = "if (!memory->publish || !memory->acquire)"
    if original.count(old) != 1:
        return False, "readiness check site not found exactly once"
    mutant_source = os.path.join(build_dir, "dma-transfer-mutant.c")
    with open(mutant_source, "w", encoding="utf-8") as handle:
        handle.write(original.replace(old, new))
    exe = build(repo_dir, drivers, headers, build_dir, mutant_source,
                "mutant")
    proc = subprocess.run([exe, "init_ready0"], stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, timeout=20)
    if proc.returncode != 0:
        return False, "mutant exited unexpectedly"
    keys, _ = parse_output(proc.stdout.decode())
    if keys.get("INIT_RET") != "0" or keys.get("READY") != "1":
        return False, "mutation did not change observed readiness behavior"
    return True, "readiness mutation returns 0 instead of -EINVAL and is caught"


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    parser = argparse.ArgumentParser()
    parser.add_argument("--drivers", default=os.path.join(os.path.dirname(here), "drivers"))
    parser.add_argument("--headers",
                        default=os.path.join(os.path.dirname(here), "drivers"))
    args = parser.parse_args()
    drivers = os.path.abspath(args.drivers)
    headers = os.path.abspath(args.headers)

    build_dir = tempfile.mkdtemp(prefix="spi_dma_core_tests_", dir="/tmp")
    try:
        core = os.path.join(drivers, "dma-transfer.c")
        exe = build(here, drivers, headers, build_dir, core, "main")
        suite = Suite(exe)
        for test in (test_init, test_core_sizes, test_core_data_paths,
                     test_core_failures, test_abort_ownership,
                     test_ordering, test_dispatch):
            test(suite)
        mutation_ok, mutation_note = mutation_check(
            here, drivers, headers, build_dir)
        suite.check(mutation_ok, "mutation not caught: " + mutation_note)

        if suite.failures:
            print("FAIL (%d checks, %d failures)" %
                  (suite.checks, len(suite.failures)))
            for failure in suite.failures:
                print("  - " + failure)
            return 1
        print("PASS %d checks; mutation caught: %s" %
              (suite.checks, mutation_note))
        return 0
    except (AssertionError, OSError, subprocess.TimeoutExpired) as exc:
        print("FAIL: %s" % exc)
        return 1
    finally:
        shutil.rmtree(build_dir, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
