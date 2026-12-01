"""Exercise in-memory render profiling against an existing project.

Usage: python -B tests/RenderSimulationProfileTests.py CLI PROJECT SCENE
The test never creates a project, image, report, or runtime session.
"""

import json
import subprocess
import sys


def run(cli, project, scene, seconds, render):
    args = [
        cli, "render", "--project", project, "--scene", scene,
        "--width", "320", "--height", "180", "--frames", "1",
        "--simulate", str(seconds), "--profile-simulation", "--snapshot",
        "--image-data",
    ]
    if render:
        args.append("--simulate-render")
    process = subprocess.run(args, capture_output=True, check=True)
    report = json.loads(process.stdout)
    assert report["ok"] and report["errorCount"] == 0, report.get("error")
    profile = report["simulationProfile"]
    assert profile["includesRendering"] == render
    assert profile["retainedFrames"] == min(profile["totalFrames"], 240)
    assert 0 <= profile["medianMilliseconds"] <= profile["p95Milliseconds"] <= profile["maxMilliseconds"]
    names = [item["name"] for item in report["runtime"]["profiler"]["samples"]]
    assert "CLI.Update" in names
    assert ("CLI.Render" in names) == render
    assert all("\ufffd" not in name for name in names), names
    scopes = profile["scopes"]
    assert "CLI.Update" in [item["name"] for item in scopes]
    assert ("CLI.Render" in [item["name"] for item in scopes]) == render
    means = [item["meanMillisecondsPerFrame"] for item in scopes]
    assert means == sorted(means, reverse=True)
    assert all(item["calls"] > 0 and item["meanMillisecondsPerFrame"] >= 0 for item in scopes)
    return profile


def main():
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    cli, project, scene = sys.argv[1:]
    for seconds, render in ((0.1, False), (0.1, True), (4.1, False)):
        profile = run(cli, project, scene, seconds, render)
        print(f"seconds={seconds} render={render}: {profile['retainedFrames']} frames")
    print("In-memory render profiling checks passed.")


if __name__ == "__main__":
    main()
