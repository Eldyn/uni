#!/usr/bin/env python3
"""Orchestrator state: one JSON file, one rendered block, no markdown juggling.

Usage:
  scripts/orchestrate/state.py add <section> <text>
  scripts/orchestrate/state.py set <section> <text> [<text> ...]
  scripts/orchestrate/state.py clear <section>
  scripts/orchestrate/state.py main <commit>
  scripts/orchestrate/state.py render
  scripts/orchestrate/state.py write          # render into the handoff
  scripts/orchestrate/state.py queue
  scripts/orchestrate/state.py show

Sections: done, running, in_review, ready, blocked, review_debt.
The handoff keeps the state between <!-- STATE:BEGIN --> and <!-- STATE:END -->.
`write` picks the newest docs/handoffs/*-orchestrator-handoff.md in the main
checkout.
UNI_HANDOFF=<file> picks another handoff.
UNI_SWARM=<dir> keeps state.json in another directory.
"""
import contextlib
import fcntl
import glob
import json
import os
import subprocess
import sys
import tempfile
import datetime

SECTIONS = ["done", "running", "in_review", "ready", "blocked", "review_debt"]
HEADINGS = {
    "done": "DONE (merged)",
    "running": "RUNNING",
    "in_review": "IN REVIEW",
    "ready": "READY",
    "blocked": "BLOCKED",
    "review_debt": "REVIEW DEBT",
}
BEGIN = "<!-- STATE:BEGIN -->"
END = "<!-- STATE:END -->"


def main_checkout() -> str:
    common = subprocess.check_output(
        ["git", "rev-parse", "--path-format=absolute", "--git-common-dir"],
        text=True).strip()
    return os.path.dirname(common)


def newest_handoff(root: str) -> str:
    found = sorted(glob.glob(os.path.join(
        root, "docs", "handoffs", "*-orchestrator-handoff.md")))
    return found[-1] if found else ""


def paths():
    root = main_checkout()
    swarm = os.environ.get(
        "UNI_SWARM", os.path.join(root, ".superpowers", "swarm"))
    handoff = os.environ.get("UNI_HANDOFF") or newest_handoff(root)
    return os.path.join(swarm, "state.json"), handoff


def stamp() -> str:
    return datetime.datetime.now().strftime("%Y-%m-%d %H:%M")


def initial_state() -> dict:
    return {"updated": stamp(), "main": "",
            **{section: [] for section in SECTIONS}}


def load(path: str) -> dict:
    with open(path, encoding="utf-8") as handle:
        return json.load(handle)


def load_or_create(path: str) -> dict:
    if not os.path.exists(path):
        return initial_state()
    return load(path)


def save(path: str, state: dict) -> None:
    directory = os.path.dirname(path) or "."
    os.makedirs(directory, exist_ok=True)
    with tempfile.NamedTemporaryFile(
            "w", encoding="utf-8", dir=directory, delete=False) as handle:
        json.dump(state, handle, indent=2, ensure_ascii=False)
        handle.write("\n")
    os.replace(handle.name, path)


@contextlib.contextmanager
def locked(path: str):
    """Keeps another process out between a load and the matching save."""
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    with open(f"{path}.lock", "w", encoding="utf-8") as handle:
        fcntl.flock(handle, fcntl.LOCK_EX)
        yield


def render(state: dict) -> str:
    lines = [f"Updated: {state.get('updated', '')}."]
    main = state.get("main", "")
    if main:
        lines.append("")
        lines.append(f"`release/v0.7` tip: `{main}`.")
    for section in SECTIONS:
        items = state.get(section, [])
        if not items:
            continue
        lines.append("")
        lines.append(f"**{HEADINGS[section]}**")
        for item in items:
            lines.append(f"- {item}")
    return "\n".join(lines)


def insert_block(handoff: str, text: str) -> None:
    with open(handoff, encoding="utf-8") as handle:
        body = handle.read()
    block = f"{BEGIN}\n{text}\n{END}"
    if BEGIN in body and END in body:
        start = body.index(BEGIN)
        stop = body.index(END) + len(END)
        body = body[:start] + block + body[stop:]
    else:
        marker = "## Live state"
        if marker not in body:
            body = f"{body.rstrip()}\n\n{marker}\n"
        head, _, tail = body.partition(marker)
        body = f"{head}{marker}\n\n{block}\n{tail.lstrip(chr(10))}"
    with open(handoff, "w", encoding="utf-8") as handle:
        handle.write(body)


def agent_processes() -> list:
    lines = []
    for pattern in ("opencode run", "claude -p"):
        try:
            out = subprocess.check_output(
                ["pgrep", "-af", pattern], text=True)
        except (subprocess.CalledProcessError, FileNotFoundError):
            continue
        lines.extend(out.splitlines())
    return lines


def queue(state: dict) -> str:
    lines = []
    running = state.get("running", [])
    lines.append(f"running ({len(running)}):")
    lines += [f"  {item}" for item in running] or ["  none"]
    for section in ("in_review", "ready", "blocked", "review_debt"):
        items = state.get(section, [])
        if not items:
            continue
        label = "ready" if section == "ready" else section.replace("_", " ")
        lines.append(f"{label} ({len(items)}):")
        lines += [f"  {item}" for item in items]
    done = state.get("done", [])
    lines.append(f"done: {len(done)} lines in state")
    lines.append(f"agent processes: {len(agent_processes())}")
    return "\n".join(lines)


def require_section(section: str) -> None:
    if section not in SECTIONS:
        raise SystemExit(f"unknown section: {section}")


def main(argv: list) -> int:
    if not argv:
        print(__doc__.strip())
        return 2
    command = argv[0]
    state_path, handoff = paths()

    if command in ("show", "render", "queue"):
        state = load_or_create(state_path)
        if command == "show":
            print(json.dumps(state, indent=2, ensure_ascii=False))
        elif command == "render":
            print(render(state))
        else:
            print(queue(state))
        return 0

    with locked(state_path):
        return update(command, argv, state_path, handoff)


def update(command: str, argv: list, state_path: str, handoff: str) -> int:
    if command == "write":
        if not os.path.isfile(handoff):
            raise SystemExit(f"no handoff file: {handoff or 'none found'}")
        state = load_or_create(state_path)
        state["updated"] = stamp()
        insert_block(handoff, render(state))
        save(state_path, state)
        print(f"wrote {handoff}")
        return 0

    if command == "main":
        if len(argv) < 2:
            raise SystemExit("usage: state.py main <commit>")
        state = load_or_create(state_path)
        state["main"] = argv[1]
    elif command == "add":
        if len(argv) < 2:
            raise SystemExit("usage: state.py add <section> <text>")
        require_section(argv[1])
        state = load_or_create(state_path)
        text = " ".join(argv[2:])
        if text and text not in state[argv[1]]:
            state[argv[1]].append(text)
    elif command == "set":
        if len(argv) < 2:
            raise SystemExit("usage: state.py set <section> <text> ...")
        require_section(argv[1])
        state = load_or_create(state_path)
        state[argv[1]] = [" ".join(argv[2:])] if len(argv) > 2 else []
    elif command == "clear":
        if len(argv) < 2:
            raise SystemExit("usage: state.py clear <section>")
        require_section(argv[1])
        state = load_or_create(state_path)
        state[argv[1]] = []
    else:
        raise SystemExit(f"unknown command: {command}")

    state["updated"] = stamp()
    save(state_path, state)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
