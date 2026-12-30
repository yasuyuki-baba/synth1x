"""Resolve a manual AUv3 build before the workflow uses signing secrets."""

import argparse
import os
import re
import subprocess

from release_auv3 import require, validate_version_and_build


def resolve(destination, tag, version, build):
    require(destination in ("export", "upload"), "Choose export or upload")
    require(destination != "upload" or tag, "Upload requires an existing stable release tag")
    require(not (tag and version), "Leave the test version empty when using a release tag")
    if tag:
        require(re.fullmatch(r"v[0-9]+\.[0-9]+\.[0-9]+", tag), "Use a stable vMAJOR.MINOR.PATCH tag")
        version = tag[1:]
    validate_version_and_build(version, build)

    # The workflow checks out the dispatch SHA on main. Do not use a branch
    # with the same name as the tag, or resolve the tag again in the signing job.
    main_sha = subprocess.check_output(["git", "rev-parse", "HEAD"], text=True).strip()
    sha = main_sha
    if tag:
        target = subprocess.run(
            ["git", "rev-parse", "--verify", "--end-of-options", f"refs/tags/{tag}^{{commit}}"],
            capture_output=True, text=True,
        )
        require(target.returncode == 0, f"Release tag {tag} does not exist or does not point to a commit")
        sha = target.stdout.strip()
        require(subprocess.run(["git", "merge-base", "--is-ancestor", sha, main_sha]).returncode == 0,
                f"Release tag {tag} is not in main history")
    require(subprocess.run(["git", "cat-file", "-e", f"{sha}:tools/release_auv3.py"]).returncode == 0,
            "The selected commit does not have the AUv3 export tool")
    return {"sha": sha, "version": version, "build": build, "tag": tag}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", choices=("export", "upload"))
    parser.add_argument("tag")
    parser.add_argument("version")
    parser.add_argument("build")
    out = resolve(**vars(parser.parse_args()))
    with open(os.environ["GITHUB_OUTPUT"], "a") as stream:
        for key, value in out.items():
            print(f"{key}={value}", file=stream)
