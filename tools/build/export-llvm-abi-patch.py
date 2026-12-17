"""Export patch 0004 against the first three patches without touching Git's index."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

PIN = "890b83f6c8259a8899e182a5f7d9cf39c64131cc"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checkout", type=Path)
    args = parser.parse_args()
    patch_dir = Path(__file__).resolve().parents[2] / "patches" / "llvm"
    env = os.environ.copy()

    def git(*arguments):
        return subprocess.run(["git", "-C", str(args.checkout), *arguments],
                              env=env, check=True, stdout=subprocess.PIPE).stdout

    if git("rev-parse", "HEAD").decode().strip() != PIN:
        raise SystemExit("Unexpected LLVM revision; refusing to export.")
    git("diff", "--check")
    # read-tree's temporary index does not inherit sparse-checkout flags.
    # Restrict comparison to actual changes, never absent excluded directories.
    changed = git("diff", "HEAD", "--name-only", "-z").decode().split("\0")
    changed = [path for path in changed if path]
    if not changed:
        raise SystemExit("No tracked changes to export.")
    with tempfile.TemporaryDirectory(prefix="xbox-abi-index-") as temp:
        env["GIT_INDEX_FILE"] = str(Path(temp) / "index")
        git("read-tree", "HEAD")
        for name in ("0001-xdk-relative-branch-addends.patch",
                     "0002-experimental-xdk-i32-stack.patch",
                     "0003-experimental-xdk-lr-frame.patch"):
            git("apply", "--cached", str(patch_dir / name))
        patch = git("diff", "--binary", "--no-ext-diff", "--", *changed)
        if not patch:
            raise SystemExit("No additional tracked changes to export.")
        candidate = Path(temp) / "candidate.patch"
        candidate.write_bytes(patch)
        git("apply", "--cached", "--check", str(candidate))
        git("apply", "--cached", str(candidate))
        # Compare canonical blobs directly: diff --quiet can refresh the entire
        # temporary non-sparse index even with a pathspec on a large checkout.
        for path in changed:
            actual = git("hash-object", f"--path={path}", path).strip()
            expected = git("rev-parse", f":{path}").strip()
            if actual != expected:
                raise SystemExit(f"Patch replay differs from working tree: {path}")
        output = patch_dir / "0004-xdk-scalar-abi.patch"
        output.write_bytes(patch)
        print(f"Verified complete patch series matches working tree: {output}")


if __name__ == "__main__":
    main()
