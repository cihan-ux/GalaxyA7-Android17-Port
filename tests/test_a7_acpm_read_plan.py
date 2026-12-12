"""Pure-memory A7 ACPM read planner remains disconnected from hardware."""
import sys
import subprocess
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from check_a7_acpm_read_plan import SRC, HDR, audit


class ReadPlanSafetyTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.source = SRC.read_text()
        cls.header = HDR.read_text()

    def test_native_read_plan_including_single_observation(self):
        root = Path(__file__).resolve().parents[1]
        base = SRC.parent
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "read-plan"
            build = subprocess.run([
                "cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-pedantic",
                "-I" + str(base), str(SRC),
                str(base / "exynos7885-acpm-sram-abi-lab.c"),
                str(base / "s2mpu08-a7-acpm-frame-lab.c"),
                str(root / "tests/native/test_a7_acpm_read_plan.c"),
                "-o", str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=10)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("one observation yields lifecycle and dequeue proposal", run.stdout)
            self.assertIn("serialized owner rejects stale completion", run.stdout)
            self.assertIn("ordered mock publication and all eight injected failure stages", run.stdout)
            self.assertIn("mock RX dequeue, IRQ clear/recheck and arrival race", run.stdout)

    def test_end_to_end_shared_ram_transport(self):
        root = Path(__file__).resolve().parents[1]
        base = SRC.parent
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "end-to-end"
            build = subprocess.run([
                "cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-pedantic",
                "-I" + str(base), "-I" + str(base.parent.parent / "regulator"), str(SRC),
                str(base / "exynos7885-acpm-sram-abi-lab.c"),
                str(base / "exynos7885-acpm-descriptor-snapshot-lab.c"),
                str(base / "s2mpu08-a7-acpm-frame-lab.c"),
                str(root / "tests/native/test_a7_acpm_end_to_end.c"),
                "-o", str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=10)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("70 end-to-end RAM transactions", run.stdout)
            self.assertIn("14 completed ACPM reads and sticky failure", run.stdout)

    def test_original_offline_lifecycle(self):
        self.assertEqual(audit(self.source, self.header), [])

    def test_reject_accidental_mailbox_send(self):
        self.assertTrue(audit(self.source + "\nmbox_send_message(chan, data);", self.header))

    def test_reject_irq_mask_mmio(self):
        self.assertTrue(audit(self.source + "\nwritel(BIT(2), regs);", self.header))

    def test_reject_wrong_transport_descriptor_id(self):
        self.assertTrue(audit(
            self.source.replace("channel->id != transport_channel",
                                "channel->id == transport_channel"),
            self.header))

    def test_reject_accepting_buffer_as_queue(self):
        self.assertTrue(audit(
            self.source.replace("channel->type != A7_ACPM_QUEUE_TYPE",
                                "channel->type != A7_ACPM_BUFFER_TYPE"), self.header))

    def test_reject_missing_response_sequence_and_register_match(self):
        self.assertTrue(audit(
            self.source.replace(
                "(word & 0xffffU) == (request->request.word[0] & 0xffffU)",
                "(word & 0xffffU) != (request->request.word[0] & 0xffffU)"),
            self.header))

    def test_reject_removing_ambiguous_duplicate_reply_guard(self):
        self.assertTrue(audit(
            self.source.replace("match_count > 1U", "match_count > 99U"),
            self.header))

    def test_reject_ignoring_pmic_wire_channel(self):
        self.assertTrue(audit(
            self.source.replace(
                "(word & 0xffffU) == (request->request.word[0] & 0xffffU)",
                "(word & 0x0fffU) == (request->request.word[0] & 0x0fffU)"),
            self.header))

    def test_reject_unsafe_response_queue_mutation(self):
        self.assertTrue(audit(
            self.source + "\nmemmove(queue + 1, queue, 4);", self.header))

    def test_reject_removed_lifecycle_timeout(self):
        self.assertTrue(audit(
            self.source.replace("elapsed >= lifecycle->timeout_ms",
                                "elapsed < lifecycle->timeout_ms"),
            self.header))

    def test_reject_dropping_timeout_sequence_quarantine(self):
        self.assertTrue(audit(
            self.source.replace(
                "lifecycle->quarantined_sequence_low |=",
                "lifecycle->quarantined_sequence_low ="),
            self.header))

    def test_reject_unsafe_sequence_allocator_wrap_removed(self):
        self.assertTrue(audit(
            self.source.replace("candidate = A7_ACPM_READ_SEQUENCE_MIN",
                                "candidate = 0U"),
            self.header))

    def test_reject_clock_regression_check_removed(self):
        self.assertTrue(audit(
            self.source.replace(
                "since_last >= 0x80000000U || elapsed >= 0x80000000U",
                "since_last == 0x80000000U"),
            self.header))

    def test_reject_atomic_begin_commit_removed(self):
        self.assertTrue(audit(
            self.source.replace("*out_plan = planned", "*out_plan = *out_plan"),
            self.header))

    def test_reject_removed_session_state_validation(self):
        self.assertTrue(audit(
            self.source.replace("life->state > A7_ACPM_WAIT_EXPIRED",
                                "life->state > 999U"), self.header))
        self.assertTrue(audit(
            self.source.replace(
                "(start_ms - lifecycle->last_observed_ms) >= 0x80000000U",
                "start_ms == lifecycle->last_observed_ms"), self.header))

    def test_reject_real_sleep_or_clock_api(self):
        self.assertTrue(audit(self.source + "\nmsleep(20);", self.header))

    def test_reject_wrong_doorbell(self):
        self.assertTrue(audit(self.source, self.header.replace(
            "A7_ACPM_DOORBELL_INTGR0_OFFSET 0x0008U",
            "A7_ACPM_DOORBELL_INTGR0_OFFSET 0x001cU")))

    def test_reject_missing_bounds(self):
        self.assertTrue(audit(self.source.replace(
            "next_front == rear", "next_front == 9"), self.header))
        self.assertTrue(audit(self.source.replace(
            "layout.mlen != sizeof(frame)", "layout.mlen < sizeof(frame)"), self.header))

    def test_reject_wrong_sequence_placement(self):
        self.assertTrue(audit(self.source.replace(
            "seq << A7_ACPM_READ_SEQUENCE_SHIFT", "seq << 12U"), self.header))


if __name__ == "__main__":
    unittest.main()
