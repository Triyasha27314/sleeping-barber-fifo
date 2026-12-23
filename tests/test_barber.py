"""Black-box tests for the C simulator; no third-party Python packages needed."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class BarberTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temp.cleanup)
        cls.exe = Path(cls.temp.name) / "barber"
        subprocess.run(
            ["gcc", "-std=c11", "-Wall", "-Wextra", "-Wpedantic", "-Werror",
             str(ROOT / "sleeping_barber.c"), "-o", str(cls.exe), "-pthread"],
            check=True, capture_output=True, text=True,
        )

    def run_case(self, chairs, customers, ms, seed):
        result = subprocess.run(
            [str(self.exe), *map(str, (chairs, customers, ms, seed))],
            capture_output=True, text=True, timeout=20,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        output = result.stdout
        arrivals = []
        starts = []
        finished = []
        departed = []
        rejected = []
        active = None
        completed = set()
        for line in output.splitlines():
            match = re.search(r"Customer\s+(\d+): ARRIVES \(arrival #(\d+)\), queue position (\d+)/(\d+)", line)
            if match:
                cid, number, pos, capacity = map(int, match.groups())
                self.assertEqual(capacity, chairs)
                self.assertTrue(1 <= pos <= chairs)
                arrivals.append((cid, number))
            match = re.search(r"Barber\s+(\d+): START haircut \(arrival #(\d+), waited (\d+) ms\)", line)
            if match:
                cid, number, delay = map(int, match.groups())
                self.assertIsNone(active, "Two simultaneous haircuts")
                self.assertIn((cid, number), arrivals)
                self.assertGreaterEqual(delay, 0)
                active = cid
                starts.append((cid, number))
            match = re.search(r"Barber\s+(\d+): DONE  haircut", line)
            if match:
                cid = int(match.group(1))
                self.assertEqual(active, cid)
                active = None
                finished.append(cid)
                completed.add(cid)
            match = re.search(r"Customer\s+(\d+): leaves satisfied", line)
            if match:
                cid = int(match.group(1))
                self.assertIn(cid, completed)
                departed.append(cid)
            match = re.search(r"Customer\s+(\d+): shop full -> LEAVES", line)
            if match:
                rejected.append(int(match.group(1)))

        self.assertIsNone(active)
        self.assertEqual(starts, arrivals)  # independent check of logged FIFO order
        self.assertEqual([n for _, n in arrivals], list(range(1, len(arrivals) + 1)))
        self.assertEqual(finished, [cid for cid, _ in starts])
        self.assertCountEqual(departed, finished)
        self.assertCountEqual(departed + rejected, list(range(1, customers + 1)))
        self.assertEqual(len(re.findall(r"^Check [1-4]:.*PASS$", output, re.M)), 4)
        self.assertIn("closing shop", output)
        summary = next(line for line in output.splitlines() if line.startswith("SUMMARY,"))
        fields = dict(field.split("=", 1) for field in summary.split(",")[1:])
        self.assertEqual(int(fields["served"]), len(departed))
        self.assertEqual(int(fields["turned_away"]), len(rejected))
        self.assertEqual(fields["fifo"], "PASS")
        self.assertTrue(0 <= float(fields["avg_wait_ms"]) <= float(fields["max_wait_ms"]))
        self.assertGreaterEqual(float(fields["idle_s"]), 0)
        return len(departed), len(rejected)

    def test_single_customer(self):
        self.assertEqual(self.run_case(1, 1, 5, 0), (1, 0))

    def test_room_for_every_customer(self):
        self.assertEqual(self.run_case(20, 20, 3, 42), (20, 0))

    def test_bounded_queue(self):
        self.run_case(2, 24, 5, 7)

    def test_one_waiting_chair(self):
        self.run_case(1, 30, 10, 5)

    def test_default_sized_shop(self):
        self.run_case(5, 12, 5, 42)

    def test_multiple_seeds(self):
        for seed in (0, 7, 42, 999):
            with self.subTest(seed=seed):
                self.run_case(3, 25, 5, seed)

    def test_stress(self):
        self.run_case(8, 60, 3, 12)

    def test_invalid_arguments(self):
        for values in (["0"], ["5", "0"], ["5", "1", "0"],
                       ["5", "1", "1", "-1"], ["abc"], ["1001"],
                       ["1", "10001"], ["1", "1", "10001"],
                       ["1", "1", "1", "1000001"], ["1", "1", "1", "1", "1"]):
            with self.subTest(values=values):
                proc = subprocess.run([str(self.exe), *values], capture_output=True,
                                      text=True, timeout=3)
                self.assertNotEqual(proc.returncode, 0)
                self.assertTrue(proc.stderr.strip())


if __name__ == "__main__":
    unittest.main()
