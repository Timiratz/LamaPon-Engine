"""Verify render state events in memory against an existing scene.

Usage: python -B tests/RenderStateEventsTests.py CLI PROJECT SCENE
No project, screenshot, or runtime session is written.
"""

import json
import subprocess
import sys


def main():
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    cli, project, scene = sys.argv[1:]
    base = [cli, "render", "--project", project, "--scene", scene,
            "--width", "320", "--height", "180", "--frames", "1",
            "--image-data", "--snapshot"]

    def run(events, *extra):
        process = subprocess.run(base + ["--state-events", json.dumps(events)] + list(extra),
                                 capture_output=True)
        return process.returncode, json.loads(process.stdout)

    events = [
        {"at": 0.05, "key": "test.text", "value": "sample"},
        {"at": 0.05, "key": "test.boolean", "value": True},
        {"at": 0.05, "key": "test.integer", "value": -17},
        {"at": 0.05, "key": "test.number", "value": 2.5},
        {"at": 0.05, "key": "test.deleted", "value": "remove"},
        {"at": 0.10, "key": "test.deleted", "value": None},
    ]
    code, report = run(events)
    assert code == 0 and report["ok"] and report["simulatedSeconds"] >= 0.35
    state = report["runtime"]["gameState"]
    assert state["test.text"] == "sample" and state["test.boolean"] is True
    assert state["test.integer"] == -17 and state["test.number"] == 2.5
    assert "test.deleted" not in state
    assert report["stateEvents"] == events

    invalid = [
        ([{"at": 0.1, "key": "x", "value": []}], ()),
        ([{"at": 0.1, "key": "x", "value": 1},
          {"at": 0.1, "key": "x", "value": 2}], ()),
        ([{"at": 0.2, "key": "x", "value": 1},
          {"at": 0.1, "key": "y", "value": 2}], ()),
        ([{"at": 0.5, "key": "x", "value": 1}], ("--simulate", "0.25")),
    ]
    for bad, extra in invalid:
        code, report = run(bad, *extra)
        assert code != 0 and not report["ok"] and report.get("error"), report
    print("In-memory state events and validation checks passed.")


if __name__ == "__main__":
    main()
