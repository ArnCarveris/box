"""Test results in the bake3 test report format, and the runner of the unittest tools tests."""
import json
import os
import sys
import time
import unittest


def write(path, project, tests, elapsed):
    """Write the rows of tests, each with at least suite, case and status, as a bake3 report."""
    report = {
        "project": project,
        "timestamp": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "pass": sum(1 for t in tests if t["status"] == "pass"),
        "fail": sum(1 for t in tests if t["status"] != "pass"),
        "empty": 0,
        "timeout": 0,
        "elapsed": round(elapsed, 6),
        "tests": tests,
    }
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "w") as f:
        json.dump(report, f, indent=2)
        f.write("\n")


class JsonResult(unittest.TextTestResult):
    def record(self, test, status):
        if not hasattr(self, "records"):
            self.records = []
        self.records.append({"suite": type(test).__name__, "case": test._testMethodName,
                             "status": status})

    def addSuccess(self, test):
        super().addSuccess(test)
        self.record(test, "pass")

    def addFailure(self, test, err):
        super().addFailure(test, err)
        self.record(test, "fail")

    def addError(self, test, err):
        super().addError(test, err)
        self.record(test, "fail")


def main(project, cases):
    """Run the unittest cases and exit with their result; --json path also writes the report."""
    argv = list(sys.argv)
    json_path = argv[argv.index("--json") + 1] if "--json" in argv else None
    start = time.monotonic()
    runner = unittest.TextTestRunner(resultclass=JsonResult, verbosity=2)
    loader = unittest.defaultTestLoader
    result = runner.run(unittest.TestSuite(loader.loadTestsFromTestCase(c) for c in cases))
    if json_path:
        records = sorted(getattr(result, "records", []), key=lambda r: r["case"])
        write(json_path, project, records, time.monotonic() - start)
    sys.exit(0 if result.wasSuccessful() else 1)
