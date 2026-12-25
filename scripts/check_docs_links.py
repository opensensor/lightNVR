#!/usr/bin/env python3
"""Check that documentation points at things that exist.

Three classes of breakage, all of which have shipped to users before:

  1. Relative markdown links to files that do not exist - usually because a
     document was moved or a feature (and its doc) was removed.
  2. Heading anchors that do not exist - usually after a heading was renamed
     while a table-of-contents entry stayed behind.
  3. Paths the docs tell you to run or edit - scripts/*.sh, config/*.ini -
     that are no longer in the repository.

Nothing builds documentation, so none of these is caught by any other job.

Run locally with no arguments; exits non-zero if anything is broken.
Emits GitHub Actions annotations when GITHUB_ACTIONS is set.
"""

import os
import re
import subprocess
import sys
from pathlib import Path
from urllib.parse import unquote

REPO = Path(__file__).resolve().parent.parent

# Vendored or generated trees we do not own.
SKIP_PREFIXES = (
    "node_modules/",
    "third_party/",
    "go2rtc/",
    "web/node_modules/",
    ".claude/",
    "build/",
)

LINK_RE = re.compile(r"\[[^\]]*\]\(([^)]+)\)")
# Paths a reader is told to execute or edit.
REFERENCED_PATH_RE = re.compile(r"\b(scripts/[\w.-]+\.sh|config/[\w.-]+\.ini)\b")

# Link targets we cannot resolve statically.
EXTERNAL_PREFIXES = ("http://", "https://", "mailto:", "tel:")
PLACEHOLDER_CHARS = ("<", ">", "$", "{")
FENCE_RE = re.compile(r"^ {0,3}(`{3,}|~{3,})(.*)$")
HEADING_RE = re.compile(r"^ {0,3}#{1,6}\s+(.+?)\s*#*\s*$")
INLINE_LINK_RE = re.compile(r"\[([^\]]*)\]\([^)]*\)")
INLINE_IMAGE_RE = re.compile(r"!\[([^\]]*)\]\([^)]*\)")

in_actions = bool(os.environ.get("GITHUB_ACTIONS"))


def report(path: str, line: int, message: str) -> None:
    if in_actions:
        print(f"::error file={path},line={line}::{message}")
    else:
        print(f"{path}:{line}: {message}")


def _git_ls_files(*args: str) -> list[str]:
    out = subprocess.run(
        ["git", "ls-files", "-z", *args], cwd=REPO, capture_output=True, check=True
    ).stdout
    return [os.fsdecode(p) for p in out.split(b"\0") if p]


def markdown_files() -> list[Path]:
    # Tracked files, plus untracked ones that are not gitignored - so a new
    # document with a broken link fails before it lands. Both git queries
    # respect .gitignore, which keeps local build/ and vendor trees out.
    found = set(_git_ls_files("*.md"))
    found |= set(_git_ls_files("--others", "--exclude-standard", "*.md"))

    return sorted(
        REPO / p
        for p in found
        if not p.startswith(SKIP_PREFIXES) and (REPO / p).is_file()
    )


def _slugify(text: str) -> str:
    """Approximate GitHub's heading slugger for markdown anchors."""
    text = INLINE_IMAGE_RE.sub(r"\1", text)
    text = INLINE_LINK_RE.sub(r"\1", text)
    text = text.replace("`", "")
    text = re.sub(r"<[^>]+>", "", text)
    text = text.strip().lower()
    text = re.sub(r"[^\w\- ]", "", text)
    return text.replace(" ", "-")


def markdown_lines(lines: list[str]):
    """Mark fenced examples so shell comments and sample links stay literal."""
    fence = ""
    for number, line in enumerate(lines, 1):
        match = FENCE_RE.match(line)
        if fence:
            if match and match[1].startswith(fence) and not match[2].strip():
                fence = ""
            yield number, line, True
        elif match and not (match[1][0] == "`" and "`" in match[2]):
            fence = match[1]
            yield number, line, True
        else:
            yield number, line, False


def heading_anchors(path: Path) -> set[str]:
    """Return GitHub-style anchors for every heading in a markdown file."""
    try:
        lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
    except OSError:
        return set()

    anchors: set[str] = set()
    counts: dict[str, int] = {}
    for _, line, fenced in markdown_lines(lines):
        if fenced:
            continue
        match = HEADING_RE.match(line)
        if not match:
            continue
        base = _slugify(match.group(1))
        seen = counts.get(base, 0)
        candidate = base if seen == 0 else f"{base}-{seen}"
        while candidate in anchors:
            seen += 1
            candidate = f"{base}-{seen}"
        anchors.add(candidate)
        counts[base] = seen + 1
    return anchors


def check() -> int:
    broken = 0
    anchor_cache: dict[Path, set[str]] = {}

    for path in markdown_files():
        rel = path.relative_to(REPO).as_posix()
        try:
            lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
        except OSError as exc:
            report(rel, 1, f"could not read: {exc}")
            broken += 1
            continue

        for lineno, line, fenced in markdown_lines(lines):
            # Inline links to a file plus optional heading anchor.
            for target in LINK_RE.findall(line) if not fenced else ():
                target = target.strip().split(" ", 1)[0]  # drop optional "title"

                if not target or target.startswith(EXTERNAL_PREFIXES):
                    continue
                if any(c in target for c in PLACEHOLDER_CHARS):
                    continue  # e.g. lightnvr_<version>_<arch>.deb

                file_part, anchor_part = target.split("#", 1) if "#" in target else (target, "")
                file_part = unquote(file_part)
                if file_part:
                    if file_part.startswith("/"):
                        resolved = REPO / file_part.lstrip("/")
                    else:
                        resolved = path.parent / file_part

                    if not resolved.exists():
                        report(rel, lineno, f"broken link -> {target}")
                        broken += 1
                        continue
                    anchor_target = resolved
                else:
                    anchor_target = path

                if not anchor_part or anchor_target.suffix.lower() != ".md":
                    continue

                anchor = unquote(anchor_part)
                anchors = anchor_cache.get(anchor_target)
                if anchors is None:
                    anchors = heading_anchors(anchor_target)
                    anchor_cache[anchor_target] = anchors
                if anchor not in anchors:
                    report(rel, lineno, f"broken heading anchor -> {target}")
                    broken += 1

            for ref in REFERENCED_PATH_RE.findall(line):
                if not (REPO / ref).exists():
                    report(rel, lineno, f"references '{ref}', which is not in the repository")
                    broken += 1

    if broken:
        print(f"\n{broken} broken documentation reference(s).", file=sys.stderr)
        return 1

    print("All documentation links, heading anchors, and referenced paths resolve.")
    return 0


if __name__ == "__main__":
    sys.exit(check())
