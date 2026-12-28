"""Add licenses for the code actually bundled into the mobile provider resource."""
import argparse
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED


def packages(build):
    roots = set()
    for line in (build / "providers.js.inputs").read_text(encoding="utf8").splitlines():
        path = Path(line)
        if "node_modules" not in path.parts:
            continue
        if path.is_absolute() or ".." in path.parts or path.parts[0] not in ("mobile", "service"):
            raise SystemExit("Unexpected provider dependency path")
        index = len(path.parts) - path.parts[::-1].index("node_modules")
        root = Path(*path.parts[:index + (2 if path.parts[index].startswith("@") else 1)])
        if not root.resolve().is_relative_to(Path.cwd().resolve()):
            raise SystemExit("Dependency outside checkout")
        roots.add(root)
    if not roots:
        raise SystemExit("Missing provider dependency list")
    return sorted(roots)


def append(build, destination, openssl):
    with ZipFile(destination, "a", compression=ZIP_DEFLATED) as output:
        output.getinfo("qtbase/LICENSES/MPL-2.0.txt")
        if "providers/packages.json" in output.namelist():
            raise SystemExit("Use a clean Qt notices archive")
        if openssl:
            output.write(openssl, "openssl/LICENSE.txt")
        output.getinfo("openssl/LICENSE.txt")
        output.write(build / "QuickJS-LICENSE.txt", "quickjs-ng/LICENSE")
        output.write(build / "providers.js.ca", "certificates/mozilla-ca.crt")
        output.writestr("certificates/NOTICE.txt",
                        "Mozilla CA certificate list from Node.js tls.rootCertificates.\n"
                        "MPL 2.0 (see qtbase/LICENSES/MPL-2.0.txt).\n"
                        "https://www.mozilla.org/en-US/about/governance/policies/security-group/certs/\n")
        records = []
        for root in packages(build):
            package = json.loads((root / "package.json").read_text(encoding="utf8"))
            records.append({k: package[k] for k in ("name", "version", "license")})
            notices = [f for f in root.iterdir()
                       if f.name.lower().startswith(("licen", "copying", "notice", "third_party")) and f.is_file()]
            notices.extend(f for f in (root / "LICENSES").rglob("*") if f.is_file())
            if not notices:
                raise SystemExit(f"Missing notices for {root}")
            for path in sorted(notices):
                if path.is_symlink() or not path.resolve().is_relative_to(root.resolve()):
                    raise SystemExit("Unexpected license path")
                output.write(path, "providers/" + path.as_posix())
        output.writestr("providers/packages.json", json.dumps(records, indent=2) + "\n")
        print(f"Collected {len(records)} provider packages, native runtime and TLS notices")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("build", type=Path)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--openssl", type=Path)
    args = parser.parse_args()
    append(args.build, args.destination, args.openssl)
