"""Prune only SameRoomVoice's known artifacts, never dependency caches or logs."""
import argparse
import json
import os
import subprocess

SIGNED = "SameRoomVoice-DEV-TEST-VM-only"
DIAGNOSTICS = "SameRoomVoice-driverless-diagnostics"
MANAGED = {
    SIGNED,
    DIAGNOSTICS,
    "SameRoomVoice-windows-x64",
    "native-dev-app-input",
    "native-unsigned-driver-build-input-NOT-FOR-INSTALL",
}


def plan(artifacts, runs, workflow_id, current_id, after):
    """Return (keep_id, deletable artifacts); ignore unknown/active runs."""
    eligible = []
    for artifact in artifacts:
        if artifact["name"] not in MANAGED or artifact.get("expired"):
            continue
        run_id = (artifact.get("workflow_run") or {}).get("id")
        run = runs.get(run_id)
        if not run or run["workflow_id"] != workflow_id:
            continue
        if run_id == current_id:
            if not after:
                continue
        elif run["status"] != "completed":
            continue
        eligible.append(artifact)

    def signed_success(artifact):
        run_id = artifact["workflow_run"]["id"]
        run = runs[run_id]
        return (
            artifact["name"] == SIGNED
            and run.get("head_branch") == "main"
            and (run_id == current_id and after or run.get("conclusion") == "success")
        )

    candidates = [a for a in eligible if signed_success(a)]
    if after:
        # Do not remove the fallback installer unless the replacement exists.
        candidates = [a for a in candidates if a["workflow_run"]["id"] == current_id]
        if not candidates:
            raise RuntimeError("Successful packaging did not publish an installer")
    keep = max(candidates, key=lambda a: (a["created_at"], a["id"]), default=None)
    keep_id = keep["id"] if keep else None
    diagnostic_candidates = [
        a for a in eligible if a["name"] == DIAGNOSTICS
        and runs[a["workflow_run"]["id"]].get("head_branch") == "main"
        and (a["workflow_run"]["id"] == current_id and after
             or runs[a["workflow_run"]["id"]].get("conclusion") == "success")
    ]
    latest_diagnostic = max(diagnostic_candidates,
        key=lambda a: (a["created_at"], a["id"]), default=None)
    keep_ids = {keep_id}
    if latest_diagnostic:
        keep_ids.add(latest_diagnostic["id"])
    return keep_id, [a for a in eligible if a["id"] not in keep_ids]


def api(endpoint, *args):
    return subprocess.check_output(["gh", "api", endpoint, *args], text=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("phase", choices=("before", "after"))
    args = parser.parse_args()
    if os.environ["GITHUB_REF"] != "refs/heads/main":
        raise RuntimeError("Artifact cleanup is restricted to trusted main runs")
    repo = os.environ["GITHUB_REPOSITORY"]
    current_id = int(os.environ["GITHUB_RUN_ID"])
    prefix = f"repos/{repo}/actions"
    current = json.loads(api(f"{prefix}/runs/{current_id}"))
    workflow_id = current["workflow_id"]
    pages = json.loads(api(f"{prefix}/artifacts?per_page=100", "--paginate", "--slurp"))
    artifacts = [a for page in pages for a in page["artifacts"]]
    run_ids = {
        (a.get("workflow_run") or {}).get("id")
        for a in artifacts
        if a["name"] in MANAGED and not a.get("expired")
    }
    runs = {current_id: current}
    for run_id in sorted(run_ids - {None, current_id}):
        runs[run_id] = json.loads(api(f"{prefix}/runs/{run_id}"))

    keep, remove = plan(artifacts, runs, workflow_id, current_id, args.phase == "after")
    print(f"Retaining installer artifact: {keep}", flush=True)
    freed = 0
    for artifact in remove:
        artifact_id = artifact["id"]
        run_id = artifact["workflow_run"]["id"]
        # Recheck immediately before deletion, in case a prior run was retried.
        if run_id != current_id:
            run = json.loads(api(f"{prefix}/runs/{run_id}"))
            if run["status"] != "completed" or run["workflow_id"] != workflow_id:
                print(f"Skipping active or unrelated run {run_id}", flush=True)
                continue
        print(f"Deleting {artifact['name']} #{artifact_id}", flush=True)
        api(f"{prefix}/artifacts/{artifact_id}", "--method", "DELETE")
        freed += artifact["size_in_bytes"]
    print(f"Deleted {freed / 1_000_000:.2f} MB of artifact storage", flush=True)


if __name__ == "__main__":
    main()
