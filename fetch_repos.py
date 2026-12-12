import json
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent


def fetch(repo):
    dest = ROOT / repo["path"]
    tag = repo["branch"]
    if not dest.exists():
        subprocess.run(["git", "clone", "--depth", "1", "--branch", tag,
                        repo["url"], str(dest)], check=True)
    if not (dest / ".git").is_dir():
        raise SystemExit(f"{dest} is not a Git checkout. Check the components directory.")

    def git(*args, **kwargs):
        return subprocess.run(["git", "-C", str(dest), *args], **kwargs)

    head = git("rev-parse", "HEAD", check=True, stdout=subprocess.PIPE).stdout
    expected = git("rev-list", "-1", f"refs/tags/{tag}", check=True, stdout=subprocess.PIPE).stdout
    if head != expected:
        raise SystemExit(f"Expected {dest.name} {tag}. Check the existing checkout.")
    if "patch" in repo:
        patch = str(ROOT / repo["patch"])
        applied = git("apply", "--unidiff-zero", "--reverse", "--check", patch, stderr=subprocess.DEVNULL)
        if applied.returncode:
            git("apply", "--unidiff-zero", patch, check=True)
    print(f"{dest.name} {tag} ready")


if __name__ == "__main__":
    for entry in json.loads((ROOT / "repos.json").read_text(encoding="utf-8")):
        fetch(entry)
