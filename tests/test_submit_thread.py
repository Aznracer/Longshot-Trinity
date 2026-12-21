#!/usr/bin/env python3
"""The queue's submits on a thread of their own (gpu/vk/vk_replay.cpp, Longshot Trinity v0.8.63, Longshot Oberon's SUBQ1). Reads the
source; what keeps it safe:

  - every other use of the replay's queue (a submit, a sparse bind, a present, a wait for it to be idle) is made with dev.present_mu
    held after queue_flush_locked or submits_quiet_locked, which wait until the thread is through: a queue is one thread's at a time.
    Not: the retry's own (submit_or_retry, submit_give_back: made by whoever is the queue's then), cooperative matrices' probe (at
    the device's start, before any replay), FSR 4's preparation (not in the console's build: LONGSHOT_FSR);
  - queue_flush_locked hands what is held over and waits for the thread (submits_drain); without the thread it submits it itself;
  - the thread takes dev.present_mu only with a try (submits_take_held: a holder may be waiting for it), and never with sq.mu held;
    sq.mu is let go around its submit;
  - recording_wait looks at batch_handed before it takes the lock, and hands over rather than waits for a submit (its wait is on a
    timeline); queue_flush_for hands over; queue_flush_poll leaves it to the thread;
  - the thread makes only the driver's own calls ((::vkx::...)): vk_work.h's wait for the recorder at their boundary;
  - on by default on the console only (RX_VK_SUBMIT_THREAD=0: off), and only with batched submits."""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
VK = ROOT / "gpu" / "vk"


def body(src, signature):
    start = src.index(signature)
    depth, j = 0, src.index("{", start)
    for k in range(j, len(src)):
        depth += src[k] == "{"
        depth -= src[k] == "}"
        if depth == 0:
            return src[start:k + 1]
    raise ValueError(signature)


def main():
    bad = []
    replay = (VK / "vk_replay.cpp").read_text()
    use = re.compile(r"(vkQueueSubmit2|vkQueuePresentKHR|vkQueueBindSparse|vkQueueWaitIdle|probe_present)\([^;]*\bdev\.queue\b")
    guards = ("queue_flush_locked()", "submits_quiet_locked()", "device_wait_idle_locked()")
    exempt_files = {"vk_coopmat.cpp", "vk_fsr4.cpp"}
    exempt_bodies = [body(replay, "void submit_give_back("), body(replay, "VkResult submit_or_retry(")]
    for f in sorted(VK.glob("*.cpp")):
        if f.name in exempt_files:
            continue
        text = f.read_text()
        lines = text.splitlines()
        for i, line in enumerate(lines):
            if not use.search(line) or line.strip().startswith("//"):
                continue
            if f.name == "vk_replay.cpp" and any(line in b for b in exempt_bodies):
                continue
            if not any(any(g in x for g in guards) for x in lines[max(0, i - 45):i + 1]):
                bad.append(f"{f.name}:{i + 1}: the replay's queue used without waiting for the submit thread")

    flush = body(replay, "void queue_flush_locked() {")
    if not re.search(r"if \(submits_on\(\)\) \{\s*(//[^\n]*\n\s*)?queue_send_locked\(\);\s*submits_drain\(\);", flush):
        bad.append("queue_flush_locked does not hand over and wait for the thread")
    if "queue_flush_direct_locked();" not in flush:
        bad.append("queue_flush_locked does not submit itself without the thread")
    send = body(replay, "void queue_send_locked() {")
    if "if (!submits_on()) return queue_flush_direct_locked();" not in send or "submits_post(std::move(j));" not in send:
        bad.append("queue_send_locked: without the thread a submit, with it a hand-over")
    if "memory_sparse_wait(&j.sparse_wait)" not in send:
        bad.append("queue_send_locked does not take the sparse binds' wait under the lock")

    take = body(replay, "bool submits_take_held() {")
    if "std::try_to_lock" not in take or re.search(r"lock_guard\s*\w*\(dev\.present_mu\)", take):
        bad.append("submits_take_held takes dev.present_mu without a try")
    main_ = body(replay, "void submits_main() {")
    for call in ("submits_take_held()", "submits_make(j)"):
        at = main_.index(call)
        if main_.rfind("lk.unlock();", 0, at) < main_.rfind("lk.lock();", 0, at) or "lk.unlock();" not in main_[:at]:
            bad.append(f"submits_main calls {call} with sq.mu held")
    if "rec::Settled settled;" not in main_:
        bad.append("the submit thread may wait for the recorder")
    # (v0.8.64: none of vk_work.h's calls on the thread. Its boundary waits for the recorder, which may wait for dev.present_mu,
    # held by one in submits_drain waiting for the thread: v0.8.63 stood at a black screen so)
    for name in ("void submits_make(SubmitJob& j) {", "bool submits_take_held() {", "void submits_main() {"):
        b = body(replay, name)
        if "submit_or_retry(" in b:
            bad.append(name + " submits through submit_or_retry (vk_work.h's call)")
        for call in ("vkQueueSubmit2", "vkGetSemaphoreCounterValue", "vkQueueWaitIdle", "vkWaitSemaphores", "vkWaitForFences"):
            for m in re.finditer(r"\b" + call + r"\b", b):
                i, j = m.start(), m.end()
                raw = b[max(0, i - 8):i] == "(::vkx::" and b[j:j + 2] == ")("
                if not raw and b[j:j + 1] == "(":
                    bad.append(f"{name} calls vk_work.h's {call}")

    rw = body(replay, "void recording_wait(Recording& r) {")
    if "batch_handed.load(std::memory_order_acquire) < r.batch" not in rw or "queue_send_locked();" not in rw:
        bad.append("recording_wait takes the lock without a look, or waits for a submit")
    if rw.index("batch_handed.load") > rw.index("std::lock_guard lk(dev.present_mu)"):
        bad.append("recording_wait looks at batch_handed after taking the lock")
    if "queue_send_locked();" not in body(replay, "uint64_t queue_flush_for("):
        bad.append("queue_flush_for does not hand over")
    if "if (submits_on()) return;" not in body(replay, "void queue_flush_poll() {"):
        bad.append("queue_flush_poll does not leave it to the thread")
    direct = body(replay, "void queue_flush_direct_locked() {")
    if "batch_handed.store(batch_next" not in direct:
        bad.append("queue_flush_direct_locked does not say how far it handed over")

    on = body(replay, "bool submits_on() {")
    if not re.search(r"#ifdef __PROSPERO__\s*const bool v = !\(e && \*e && atoi\(e\) == 0\);\s*#else\s*const bool v = e && \*e && atoi\(e\) != 0;", on):
        bad.append("submits_on: on by default on the console only")
    if "return on && batch_on();" not in on:
        bad.append("submits_on without batched submits")

    if bad:
        for b in bad:
            print("test_submit_thread:", b)
        return 1
    print("test_submit_thread: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
